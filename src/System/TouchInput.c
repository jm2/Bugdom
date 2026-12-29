//
// TouchInput.c
// Glue between the pure touch state machine (TouchControls.c) and Bugdom:
// SDL touch events, key states, the menu pointer, camera swivel, and the
// overlay's 2D rendering pass.
//
// Gameplay: a movement stick on the left feeds GetMouseDelta exactly like a
// gamepad's left stick; a face-button diamond on the right maps to Jump, Kick,
// Morph and Buddy; Pause and zoom sit under the infobar; dragging on the right
// side of the play area swivels the camera.
//
// Menus are pointer-driven, so a tap simply moves the cursor to the finger and
// clicks. A Back arrow appears on screens that accept "cancel".
//

#include "game.h"
#include "touch_controls.h"
#include "touch_input.h"

/****************************/
/*    CONSTANTS             */
/****************************/

#define TOUCH_ATLAS_PATH				":Images:TouchControls.tga"
#define MAX_OVERLAY_QUADS				(TOUCH_MAX_LAYOUT_BUTTONS + 3)		// + stick ring, stick nub, cursor

// Camera swivel per logical unit of horizontal drag (a drag across half the
// screen height turns the camera around by ~180 degrees).
#define TOUCH_SWIVEL_RADIANS_PER_UNIT	(PI / 300.0f)

// SDL finger IDs can disappear without a FINGER_UP (OS gestures, focus loss).
// ~166 ms at 60 fps grace period before a missing finger is dropped.
#define TOUCH_MAX_GHOST_FRAMES			10

/****************************/
/*    VARIABLES             */
/****************************/

static TouchControllerState	gTouchState;
static TouchLayout			gTouchLayout;
static bool					gTouchLayoutValid = false;
static TouchConfig			gTouchLayoutConfig;
static TouchSafeInsets		gTouchLayoutInsets;
static float				gTouchLayoutW = 0;
static float				gTouchLayoutH = 0;
static TouchContext			gTouchLayoutContext = kTouchContext_Menu;

static uint32_t				gTouchFrameCounter = 0;
static uint32_t				gCancelPolledAtFrame = 0;
static bool					gCancelEverPolled = false;

static GLuint				gTouchAtlasTexture = 0;
static bool					gTouchAtlasLoadFailed = false;
static TQ3TriMeshData*		gOverlayQuads[MAX_OVERLAY_QUADS];
static RenderModifiers		gOverlayMods[MAX_OVERLAY_QUADS];

#pragma mark -

/****************************/
/*    CONTEXT & CONFIG      */
/****************************/

static bool IsTouchSupportedOnPlatform(void)
{
#if defined(SDL_PLATFORM_TVOS)
	return false;		// The Siri Remote is an indirect touch surface; it drives the game as a gamepad
#else
	return true;
#endif
}

static TouchContext GetCurrentTouchContext(void)
{
	return (gIsInGame && !gIsGamePaused) ? kTouchContext_Gameplay : kTouchContext_Menu;
}

static TouchConfig GetCurrentTouchConfig(void)
{
	TouchConfig cfg =
	{
		.overlayMode	= gGamePrefs.touchOverlayMode,
		.stickLayout	= gGamePrefs.touchStickLayout,
		.opacity		= gGamePrefs.touchOpacity,
		.scale			= gGamePrefs.touchScale,
		.menuBack		= gCancelEverPolled && (gTouchFrameCounter - gCancelPolledAtFrame) <= 2,
	};

	if (cfg.overlayMode >= NUM_TOUCH_OVERLAY_MODES)	cfg.overlayMode = kTouchOverlayMode_Auto;
	if (cfg.stickLayout >= NUM_TOUCH_STICK_LAYOUTS)	cfg.stickLayout = kTouchStickLayout_Fixed;
	if (cfg.opacity >= NUM_TOUCH_OPACITY_LEVELS)	cfg.opacity = kTouchOpacity_Medium;
	if (cfg.scale >= NUM_TOUCH_SCALE_LEVELS)		cfg.scale = kTouchScale_Medium;

	if (gSmoke.active && gSmoke.forceTouchOverlay)
	{
		cfg.overlayMode = kTouchOverlayMode_Auto;
	}

	return cfg;
}

static void GetWindowLogicalSize(float* outW, float* outH)
{
	float aspect = (gWindowWidth > 0 && gWindowHeight > 0) ? (float) gWindowWidth / (float) gWindowHeight : (4.0f / 3.0f);
	*outH = TOUCH_LOGICAL_HEIGHT;
	*outW = TOUCH_LOGICAL_HEIGHT * aspect;
}

static TouchSafeInsets GetTouchSafeInsets(void)
{
	TouchSafeInsets insets = {0};

	if (!gSDLWindow)
		return insets;

	// OS safe area (notches, rounded corners, home indicator)
	int winW = 0;
	int winH = 0;
	SDL_Rect safe = {0};
	if (SDL_GetWindowSize(gSDLWindow, &winW, &winH) && winW > 0 && winH > 0
		&& SDL_GetWindowSafeArea(gSDLWindow, &safe) && safe.w > 0 && safe.h > 0)
	{
		float fw = (float) winW;
		float fh = (float) winH;
		insets.left = (float) safe.x / fw;
		insets.top = (float) safe.y / fh;
		insets.right = (float) (winW - (safe.x + safe.w)) / fw;
		insets.bottom = (float) (winH - (safe.y + safe.h)) / fh;
	}

	// Keep controls clear of the infobar and the bottom bar (also while paused)
	if (gIsInGame && gGameViewInfoPtr && gWindowHeight > 0)
	{
		TQ3Area pane = Render_GetAdjustedViewportRect(gGameViewInfoPtr->paneClip, GAME_VIEW_WIDTH, GAME_VIEW_HEIGHT);
		float hudTop = pane.min.y / (float) gWindowHeight;
		float hudBottom = (gWindowHeight - pane.max.y) / (float) gWindowHeight;
		insets.top = SDL_max(insets.top, hudTop);
		insets.bottom = SDL_max(insets.bottom, hudBottom);
	}

	return insets;
}

static void RefreshTouchLayout(void)
{
	float lw, lh;
	GetWindowLogicalSize(&lw, &lh);

	TouchContext context = GetCurrentTouchContext();
	TouchSafeInsets insets = GetTouchSafeInsets();
	TouchConfig cfg = GetCurrentTouchConfig();

	if (gTouchLayoutValid
		&& lw == gTouchLayoutW
		&& lh == gTouchLayoutH
		&& context == gTouchLayoutContext
		&& 0 == SDL_memcmp(&insets, &gTouchLayoutInsets, sizeof(insets))
		&& cfg.overlayMode == gTouchLayoutConfig.overlayMode
		&& cfg.stickLayout == gTouchLayoutConfig.stickLayout
		&& cfg.opacity == gTouchLayoutConfig.opacity
		&& cfg.scale == gTouchLayoutConfig.scale
		&& cfg.menuBack == gTouchLayoutConfig.menuBack)
	{
		return;
	}

	TouchControls_ComputeLayout(lw, lh, &insets, context, &cfg, &gTouchLayout);
	gTouchLayoutW = lw;
	gTouchLayoutH = lh;
	gTouchLayoutContext = context;
	gTouchLayoutInsets = insets;
	gTouchLayoutConfig = cfg;
	gTouchLayoutValid = true;
}

#pragma mark -

/****************************/
/*    PUBLIC: STATE         */
/****************************/

void TouchInput_Reset(void)
{
	TouchControls_Reset(&gTouchState);
	gTouchLayoutValid = false;
	gCancelEverPolled = false;
	gTouchFrameCounter = 0;
	gCancelPolledAtFrame = 0;
}

void TouchInput_BeginEventPump(void)
{
	gTouchState.pointerTapPending = false;

	// Hit-test this frame's events against the current context (e.g. the pause menu that
	// opened last frame), and clear fingers held over from the previous one now rather
	// than in TouchInput_Update, which would also drop a tap made during this frame.
	if (IsTouchSupportedOnPlatform())
	{
		RefreshTouchLayout();
		TouchControls_SyncContext(&gTouchState, &gTouchLayout);
	}
}

void TouchInput_ClearTaps(void)
{
	gTouchState.pointerTapPending = false;
	SDL_memset(gTouchState.latchedControlPressed, 0, sizeof(gTouchState.latchedControlPressed));
}

void TouchInput_ClearFingers(void)
{
	TouchControls_ClearFingers(&gTouchState);
}

void TouchInput_NoteCancelPolled(void)
{
	gCancelEverPolled = true;
	gCancelPolledAtFrame = gTouchFrameCounter;
}

bool TouchInput_IsOverlayVisible(void)
{
	if (!IsTouchSupportedOnPlatform())
		return false;

	if (gSmoke.active && gSmoke.forceTouchOverlay)
		return true;

	TouchConfig cfg = GetCurrentTouchConfig();
	if (cfg.overlayMode == kTouchOverlayMode_Off && GetCurrentTouchContext() != kTouchContext_Menu)
		return false;

	return gTouchState.visible;
}

bool TouchInput_IsPointerActive(void)
{
	return gTouchState.visible && gTouchState.pointerKnown;
}

#pragma mark -

/****************************/
/*    PUBLIC: EVENTS        */
/****************************/

static void HideForOtherDevice(void)
{
	if (gTouchState.visible)
		TouchControls_HandleOtherDeviceInput(&gTouchState);
}

void TouchInput_HandleEvent(const SDL_Event* event)
{
	if (!IsTouchSupportedOnPlatform())
		return;

	switch (event->type)
	{
		// Direct touchscreen input, strictly gated on direct touchscreens: never
		// activated by motion, trackpads, mouse/pen-emulated touch, or gamepad touchpads.
		case SDL_EVENT_FINGER_DOWN:
		{
			RefreshTouchLayout();
			SDL_TouchID tid = event->tfinger.touchID;
			SDL_TouchDeviceType dtype = SDL_GetTouchDeviceType(tid);
			const char* dname = SDL_GetTouchDeviceName(tid);
			TouchConfig cfg = GetCurrentTouchConfig();
			bool wasVisible = gTouchState.visible;

			if (TouchControls_HandleFingerDown(&gTouchState, &cfg, &gTouchLayout, tid, dtype, dname,
					event->tfinger.fingerID, event->tfinger.x, event->tfinger.y))
			{
				if (!wasVisible)
				{
					SDL_Log("Touch overlay activated: touchID=%llu type=%d name='%s'",
							(unsigned long long) tid, (int) dtype, dname ? dname : "");
				}
			}
			break;
		}

		case SDL_EVENT_FINGER_MOTION:
		{
			SDL_TouchID tid = event->tfinger.touchID;
			TouchControls_HandleFingerMotion(&gTouchState, gTouchLayoutValid ? &gTouchLayout : NULL,
					tid, SDL_GetTouchDeviceType(tid), SDL_GetTouchDeviceName(tid),
					event->tfinger.fingerID, event->tfinger.x, event->tfinger.y);
			break;
		}

		case SDL_EVENT_FINGER_UP:
		case SDL_EVENT_FINGER_CANCELED:
			TouchControls_HandleFingerUp(&gTouchState, event->tfinger.touchID, event->tfinger.fingerID);
			break;

		case SDL_EVENT_WINDOW_RESIZED:
		case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
		case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
			gTouchLayoutValid = false;
			break;

		case SDL_EVENT_WINDOW_FOCUS_LOST:
		case SDL_EVENT_WINDOW_MINIMIZED:
			// Prevent stuck controls across focus loss
			TouchControls_ClearFingers(&gTouchState);
			break;

		case SDL_EVENT_MOUSE_BUTTON_DOWN:
			if (event->button.which != SDL_TOUCH_MOUSEID && event->button.which != SDL_PEN_MOUSEID)
				HideForOtherDevice();
			break;

		case SDL_EVENT_MOUSE_MOTION:
			if (event->motion.which != SDL_TOUCH_MOUSEID && event->motion.which != SDL_PEN_MOUSEID)
				TouchControls_HandleMouseMotion(&gTouchState, event->motion.xrel, event->motion.yrel);
			break;

		case SDL_EVENT_MOUSE_WHEEL:
			if (event->wheel.which != SDL_TOUCH_MOUSEID)
				HideForOtherDevice();
			break;

		case SDL_EVENT_KEY_DOWN:
			// Ignore OS key auto-repeat, and keys typed on the on-screen keyboard
			// (e.g. while entering a high score name on a phone).
			if (!event->key.repeat && !SDL_TextInputActive(gSDLWindow))
				HideForOtherDevice();
			break;

		case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
		case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
			HideForOtherDevice();
			break;

		case SDL_EVENT_GAMEPAD_AXIS_MOTION:
			if (SDL_abs(event->gaxis.value) > 8000)
				HideForOtherDevice();
			break;

		default:
			break;
	}
}

static void PruneGhostTouchFingers(void)
{
	if (!gTouchState.visible)
		return;

	bool anyActive = false;
	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
	{
		if (gTouchState.fingers[i].active)
		{
			anyActive = true;
			break;
		}
	}
	if (!anyActive)
		return;

	TouchLiveFinger liveFingers[TOUCH_MAX_FINGERS * 2];
	int numLiveFingers = 0;

	int numDevices = 0;
	SDL_TouchID* devices = SDL_GetTouchDevices(&numDevices);
	if (devices)
	{
		for (int d = 0; d < numDevices; d++)
		{
			SDL_TouchID tid = devices[d];
			if (!TouchControls_IsDirectTouchDeviceAllowed(tid, SDL_GetTouchDeviceType(tid), SDL_GetTouchDeviceName(tid)))
				continue;

			int numFingers = 0;
			SDL_Finger** fingers = SDL_GetTouchFingers(tid, &numFingers);
			if (!fingers)
				continue;

			for (int f = 0; f < numFingers && numLiveFingers < (int) SDL_arraysize(liveFingers); f++)
			{
				liveFingers[numLiveFingers].touchId = tid;
				liveFingers[numLiveFingers].fingerId = fingers[f]->id;
				numLiveFingers++;
			}
			SDL_free(fingers);
		}
		SDL_free(devices);
	}

	TouchControls_PruneMissingFingers(&gTouchState, liveFingers, numLiveFingers, TOUCH_MAX_GHOST_FRAMES);
}

void TouchInput_Update(void)
{
	gTouchFrameCounter++;

	if (!IsTouchSupportedOnPlatform())
		return;

	if (gSmoke.active && gSmoke.forceTouchOverlay)
		gTouchState.visible = true;

	RefreshTouchLayout();
	PruneGhostTouchFingers();

	TouchConfig cfg = GetCurrentTouchConfig();
	TouchControls_Evaluate(&gTouchState, &cfg, &gTouchLayout);
}

#pragma mark -

/****************************/
/*    PUBLIC: OUTPUTS       */
/****************************/

bool TouchInput_IsKeyDown(int key)
{
	if (!gTouchState.visible)
		return false;

	const TouchOutputState* out = &gTouchState.output;

	switch (key)
	{
		case kKey_Jump:			return out->jump;
		case kKey_Kick:			return out->kick;
		case kKey_MorphPlayer:	return out->morph;
		case kKey_BuddyAttack:	return out->buddy;
		case kKey_Pause:		return out->pause;
		case kKey_ZoomIn:		return out->zoomIn;
		case kKey_ZoomOut:		return out->zoomOut;
		case kKey_UI_Cancel:	return out->menuBack;
		default:				return false;
	}
}

bool TouchInput_GetMoveVector(float* outX, float* outY)
{
	if (!gTouchState.visible || gTouchLayout.context != kTouchContext_Gameplay)
		return false;

	float x = gTouchState.output.moveX;
	float y = gTouchState.output.moveY;
	if (x == 0 && y == 0)
		return false;

	*outX = x;
	*outY = y;
	return true;
}

float TouchInput_GetCameraSwivel(void)
{
	if (!gTouchState.visible || gTouchLayout.context != kTouchContext_Gameplay)
		return 0;

	float swipe = gTouchState.output.cameraSwipeX;
	if (swipe == 0 || gFramesPerSecondFrac <= 0)
		return 0;

	// The camera multiplies gCameraControlDelta by the frame time, so divide it out:
	// the camera then follows the finger exactly regardless of frame rate.
	// Like the right thumbstick: drag right to look right.
	return -swipe * TOUCH_SWIVEL_RADIANS_PER_UNIT / gFramesPerSecondFrac;
}

bool TouchInput_GetPointerPosition(float* outX, float* outY)
{
	if (!TouchInput_IsPointerActive())
		return false;

	*outX = gTouchState.pointerNormX * gWindowWidth;
	*outY = gTouchState.pointerNormY * gWindowHeight;
	return true;
}

bool TouchInput_ConsumeTap(void)
{
	return TouchControls_ConsumePointerTap(&gTouchState, NULL, NULL);
}

#pragma mark -

/****************************/
/*    OVERLAY RENDERING     */
/****************************/

static bool LoadTouchAtlas(void)
{
	if (gTouchAtlasTexture)
		return true;

	if (gTouchAtlasLoadFailed)
		return false;

	FSSpec spec;
	uint8_t* pixels = NULL;
	TGAHeader header;

	OSErr err = FSMakeFSSpec(gDataSpec.vRefNum, gDataSpec.parID, TOUCH_ATLAS_PATH, &spec);
	if (err == noErr)
		err = ReadTGA(&spec, &pixels, &header, true);

	if (err != noErr || !pixels)
	{
		SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Couldn't load touch control sprites (%s): %d", TOUCH_ATLAS_PATH, (int) err);
		gTouchAtlasLoadFailed = true;
		return false;
	}

	gTouchAtlasTexture = Render_LoadTexture(
			GL_RGBA,
			header.width,
			header.height,
			GL_RGBA,
			GL_UNSIGNED_BYTE,
			pixels,
			kRendererTextureFlags_ClampBoth);

	DisposePtr((Ptr) pixels);

	for (int i = 0; i < MAX_OVERLAY_QUADS; i++)
	{
		gOverlayQuads[i] = MakeQuadMesh_UI(0, 0, 1, 1, 0, 0, 1, 1);
		gOverlayQuads[i]->texturingMode = kQ3TexturingModeAlphaBlend;
		gOverlayQuads[i]->glTextureName = gTouchAtlasTexture;
		Render_SetDefaultModifiers(&gOverlayMods[i]);
	}

	return true;
}

static void SubmitSprite(int* quadCount, TouchSpriteId sprite, float cx, float cy, float diameter,
						 float alpha, float tint, int drawOrder)
{
	if (*quadCount >= MAX_OVERLAY_QUADS || alpha <= 0.0f)
		return;

	int i = (*quadCount)++;
	TQ3TriMeshData* quad = gOverlayQuads[i];
	RenderModifiers* mods = &gOverlayMods[i];

	float half = 0.5f * diameter / TOUCH_SPRITE_FILL;
	float x0 = cx - half;
	float x1 = cx + half;
	float y0 = cy - half;		// top (logical +Y is down)
	float y1 = cy + half;

	int col = sprite % TOUCH_ATLAS_COLUMNS;
	int row = sprite / TOUCH_ATLAS_COLUMNS;
	float u0 = (float) col / TOUCH_ATLAS_COLUMNS;
	float u1 = (float) (col + 1) / TOUCH_ATLAS_COLUMNS;
	float v0 = (float) row / TOUCH_ATLAS_ROWS;
	float v1 = (float) (row + 1) / TOUCH_ATLAS_ROWS;

	quad->points[0] = (TQ3Point3D) { x0, y1, 0 };
	quad->points[1] = (TQ3Point3D) { x1, y1, 0 };
	quad->points[2] = (TQ3Point3D) { x1, y0, 0 };
	quad->points[3] = (TQ3Point3D) { x0, y0, 0 };
	quad->vertexUVs[0] = (TQ3Param2D) { u0, v1 };
	quad->vertexUVs[1] = (TQ3Param2D) { u1, v1 };
	quad->vertexUVs[2] = (TQ3Param2D) { u1, v0 };
	quad->vertexUVs[3] = (TQ3Param2D) { u0, v0 };
	quad->bBox.min = (TQ3Point3D) { x0, y0, 0 };
	quad->bBox.max = (TQ3Point3D) { x1, y1, 0 };

	mods->statusBits = STATUS_BIT_NULLSHADER | STATUS_BIT_NOFOG | STATUS_BIT_NOZWRITE | STATUS_BIT_KEEPBACKFACES;
	mods->diffuseColor = (TQ3ColorRGBA) { tint, tint, tint, alpha };
	mods->autoFadeFactor = 1.0f;
	mods->drawOrder = drawOrder;

	Render_SubmitMesh(quad, NULL, mods, &kQ3Point3D_Zero);
}

void TouchInput_DrawOverlay(void)
{
	float cursorX = 0;
	float cursorY = 0;
	bool drawCursor = GetSoftwareCursorPosition(&cursorX, &cursorY);
	bool drawControls = TouchInput_IsOverlayVisible();

	if (drawControls)
	{
		if (!gTouchLayoutValid)
			RefreshTouchLayout();

		// Nothing to draw on menus that don't offer a Back button
		if (gTouchLayout.numButtons == 0 && !gTouchLayout.stick.enabled)
			drawControls = false;
	}

	if (!drawControls && !drawCursor)
		return;

	if (!LoadTouchAtlas())
		return;

	const uint8_t opacity = GetCurrentTouchConfig().opacity;
	const float fade = SDL_clamp(gGammaFadeFactor, 0.0f, 1.0f);
	const float kIdleTint = 0.92f;
	const float kPressedTint = 1.0f;
	int quadCount = 0;

	float lw = 0;
	float lh = 0;
	GetWindowLogicalSize(&lw, &lh);
	if (drawControls)
	{
		lw = gTouchLayout.logicalWidth;
		lh = gTouchLayout.logicalHeight;
	}

	Render_SetViewport(0, 0, gWindowWidth, gWindowHeight);
	Render_Enter2D_Custom(-lw * 0.5f, lw * 0.5f, lh * 0.5f, -lh * 0.5f);

	// Movement stick
	if (drawControls && gTouchLayout.stick.enabled)
	{
		const TouchStickSpec* st = &gTouchLayout.stick;
		const bool active = gTouchState.stickFingerActive;
		float baseX = (st->floating && active) ? gTouchState.stickAnchorX : st->restX;
		float baseY = (st->floating && active) ? gTouchState.stickAnchorY : st->restY;

		float alpha = TouchControls_GetOpacityAlpha(opacity, active) * fade;
		if (st->floating && !active)
			alpha *= 0.55f;

		float tint = active ? kPressedTint : kIdleTint;
		SubmitSprite(&quadCount, kTouchSprite_StickBase, baseX, baseY, st->ringDiameter, alpha, tint, kDrawOrder_UI);
		SubmitSprite(&quadCount, kTouchSprite_StickNub,
				baseX + gTouchState.stickX * st->maxTravel,
				baseY + gTouchState.stickY * st->maxTravel,
				st->nubDiameter * (active ? 0.94f : 1.0f),
				alpha, tint, kDrawOrder_FadeOverlay);
	}

	// Buttons
	for (int i = 0; drawControls && i < gTouchLayout.numButtons; i++)
	{
		const TouchButtonSpec* btn = &gTouchLayout.buttons[i];
		bool pressed = gTouchState.controlPressed[btn->control];

		float alpha = TouchControls_GetOpacityAlpha(opacity, pressed) * fade;
		float tint = pressed ? kPressedTint : kIdleTint;
		float diameter = btn->diameter * (pressed ? 0.92f : 1.0f);

		// The buddy can only be launched while one is following the player
		if (btn->control == kTouchControl_Buddy && !gMyBuddy)
		{
			alpha *= 0.45f;
			tint *= 0.6f;
		}

		SubmitSprite(&quadCount, btn->sprite, btn->cx, btn->cy, diameter, alpha, tint, kDrawOrder_UI);
	}

	// Gamepad menu pointer (the sprite's center is the arrow's tip)
	if (drawCursor && gWindowWidth > 0 && gWindowHeight > 0)
	{
		float lx = (cursorX / gWindowWidth - 0.5f) * lw;
		float ly = (cursorY / gWindowHeight - 0.5f) * lh;
		SubmitSprite(&quadCount, kTouchSprite_Cursor, lx, ly, 52.0f, fade, 1.0f, kDrawOrder_DebugUI);
	}

	Render_FlushQueue();
	Render_Exit2D();
}
