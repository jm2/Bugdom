//
// TouchControls.c
// Pure layout, direct-touch filtering and finger state machine for Bugdom's
// context-aware touch overlay (see touch_controls.h).
//

#include "touch_controls.h"
#include <ctype.h>
#include <math.h>
#include <string.h>

static float ClampFloat(float v, float lo, float hi)
{
	if (v < lo)
		return lo;
	if (v > hi)
		return hi;
	return v;
}

static bool ContainsCaseInsensitive(const char* haystack, const char* needle)
{
	if (!haystack || !needle || !needle[0])
		return false;

	for (const char* h = haystack; *h; h++)
	{
		const char* p = h;
		const char* q = needle;
		while (*p && *q && tolower((unsigned char)*p) == tolower((unsigned char)*q))
		{
			p++;
			q++;
		}
		if (*q == '\0')
			return true;
	}
	return false;
}

static bool EqualsCaseInsensitive(const char* a, const char* b)
{
	if (!a || !b)
		return false;

	while (*a && *b)
	{
		if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
			return false;
		a++;
		b++;
	}
	return *a == '\0' && *b == '\0';
}

static bool ContainsWordCaseInsensitive(const char* haystack, const char* word)
{
	if (!haystack || !word || !word[0])
		return false;

	size_t wlen = strlen(word);
	for (const char* h = haystack; *h; h++)
	{
		bool startBoundary = (h == haystack) || !isalnum((unsigned char)h[-1]);
		if (!startBoundary)
			continue;

		size_t i = 0;
		while (i < wlen && h[i] && tolower((unsigned char)h[i]) == tolower((unsigned char)word[i]))
			i++;

		if (i == wlen && (!h[i] || !isalnum((unsigned char)h[i])))
			return true;
	}
	return false;
}

#pragma mark - State

void TouchControls_Reset(TouchControllerState* state)
{
	if (!state)
		return;
	memset(state, 0, sizeof(*state));
}

void TouchControls_ClearFingers(TouchControllerState* state)
{
	if (!state)
		return;
	state->stickFingerActive = false;
	state->stickTouchId = 0;
	state->stickFingerId = 0;
	state->stickX = 0.0f;
	state->stickY = 0.0f;
	state->pointerTapPending = false;
	state->pendingCameraNormDX = 0.0f;
	memset(state->fingers, 0, sizeof(state->fingers));
	memset(state->controlPressed, 0, sizeof(state->controlPressed));
	memset(state->latchedControlPressed, 0, sizeof(state->latchedControlPressed));
	memset(&state->output, 0, sizeof(state->output));
}

void TouchControls_Hide(TouchControllerState* state)
{
	if (!state)
		return;
	state->visible = false;
	state->mouseMotionAccum = 0.0f;
	state->pointerKnown = false;
	TouchControls_ClearFingers(state);
}

#pragma mark - Device filtering

bool TouchControls_IsDirectTouchDeviceAllowed(SDL_TouchID touchID,
											  SDL_TouchDeviceType deviceType,
											  const char* deviceName)
{
	if (touchID == 0 || touchID == SDL_MOUSE_TOUCHID || touchID == SDL_PEN_TOUCHID)
		return false;

	// Reject trackpads (MacBooks, laptops, Chromebooks, iPad keyboards) and indirect
	// controller surfaces (Steam Controller, DualSense touchpads).
	if (deviceType != SDL_TOUCH_DEVICE_DIRECT)
		return false;

	// Guard against external controllers / trackpads / pens whose driver misreports
	// them as direct touch. Do NOT block "virtual" (Wayland names wl_touch "Virtual
	// core touch (seat0)") or "wacom" (2-in-1 laptops use Wacom finger digitizers).
	if (deviceName && deviceName[0] != '\0')
	{
		if (EqualsCaseInsensitive(deviceName, "pen") || EqualsCaseInsensitive(deviceName, "pen_input"))
			return false;

		static const char* const kBlockedSubstrings[] =
		{
			"touchpad",			"trackpad",			"clickpad",
			"steam",			"valve",			"dualsense",
			"dualshock",		"playstation",		"wireless controller",
			"game controller",	"pro controller",	"xbox",
			"gamepad",			"joystick",			"stylus",
			"eraser",			"mouse",			"intuos",
			"bamboo",
		};

		for (size_t i = 0; i < sizeof(kBlockedSubstrings) / sizeof(kBlockedSubstrings[0]); i++)
		{
			if (ContainsCaseInsensitive(deviceName, kBlockedSubstrings[i]))
				return false;
		}

		// Reject standalone pen nodes ("Wacom HID 5266 Pen") while allowing combo
		// touchscreens whose finger node is "... Pen and multitouch sensor Finger".
		if (ContainsWordCaseInsensitive(deviceName, "pen") && !ContainsWordCaseInsensitive(deviceName, "finger"))
			return false;
	}

	return true;
}

#pragma mark - Appearance

float TouchControls_GetOpacityAlpha(uint8_t opacityLevel, bool pressed)
{
	switch (opacityLevel)
	{
		case kTouchOpacity_Low:
			return pressed ? 0.85f : 0.40f;
		case kTouchOpacity_High:
			return pressed ? 1.00f : 0.85f;
		case kTouchOpacity_Medium:
		default:
			return pressed ? 0.95f : 0.62f;
	}
}

float TouchControls_GetScaleMultiplier(uint8_t scaleLevel)
{
	switch (scaleLevel)
	{
		case kTouchScale_Small:
			return 0.85f;
		case kTouchScale_Large:
			return 1.15f;
		case kTouchScale_Medium:
		default:
			return 1.00f;
	}
}

uint8_t TouchControls_ResolveDefaultScale(bool isMobilePlatform, bool isTabletOrDesktopFormFactor)
{
	if (isMobilePlatform && !isTabletOrDesktopFormFactor)
		return kTouchScale_Large;
	return kTouchScale_Medium;
}

uint8_t TouchControls_GetDefaultScale(void)
{
#if defined(__ANDROID__)
	bool largeScreen = SDL_IsTablet() || SDL_IsChromebook() || SDL_IsDeXMode();
	return TouchControls_ResolveDefaultScale(true, largeScreen);
#elif defined(SDL_PLATFORM_IOS)
	return TouchControls_ResolveDefaultScale(true, SDL_IsTablet());
#else
	return TouchControls_ResolveDefaultScale(false, true);
#endif
}

void TouchControls_ApplyStickCurve(float rawX, float rawY, float* outX, float* outY)
{
	const float kDeadZone = 0.12f;

	float mag = sqrtf(rawX * rawX + rawY * rawY);
	if (mag <= kDeadZone)
	{
		*outX = 0.0f;
		*outY = 0.0f;
		return;
	}

	float scaled = (mag - kDeadZone) / (1.0f - kDeadZone);
	if (scaled > 1.0f)
		scaled = 1.0f;

	// Progressive response: calm near the center for precise footwork around
	// ledges, ramping smoothly to a full run at the rim.
	float curved = scaled * (0.45f + 0.55f * scaled);

	*outX = rawX / mag * curved;
	*outY = rawY / mag * curved;
}

#pragma mark - Layout

static void AddButton(TouchLayout* layout, TouchControlId control, TouchSpriteId sprite,
					  float cx, float cy, float diameter, float hitScale)
{
	if (layout->numButtons >= TOUCH_MAX_LAYOUT_BUTTONS)
		return;

	TouchButtonSpec* b = &layout->buttons[layout->numButtons++];
	b->control = control;
	b->sprite = sprite;
	b->cx = cx;
	b->cy = cy;
	b->diameter = diameter;
	b->hitRadius = diameter * 0.5f * hitScale;
}

void TouchControls_ComputeLayout(float logicalWidth,
								 float logicalHeight,
								 const TouchSafeInsets* insets,
								 TouchContext context,
								 const TouchConfig* config,
								 TouchLayout* outLayout)
{
	if (!outLayout)
		return;
	memset(outLayout, 0, sizeof(*outLayout));

	float lw = logicalWidth > 1.0f ? logicalWidth : 640.0f;
	float lh = logicalHeight > 1.0f ? logicalHeight : TOUCH_LOGICAL_HEIGHT;

	float inLeft	= insets ? ClampFloat(insets->left,		0.0f, 0.45f) : 0.0f;
	float inRight	= insets ? ClampFloat(insets->right,	0.0f, 0.45f) : 0.0f;
	float inTop		= insets ? ClampFloat(insets->top,		0.0f, 0.45f) : 0.0f;
	float inBottom	= insets ? ClampFloat(insets->bottom,	0.0f, 0.45f) : 0.0f;

	// Safe rectangle in centered logical coordinates ([-lw/2, +lw/2] x [-lh/2, +lh/2], +Y down).
	const float padX = 10.0f;
	const float padTop = 8.0f;
	const float padBottom = 10.0f;
	float safeLeft		= -lw * 0.5f + lw * inLeft + padX;
	float safeRight		=  lw * 0.5f - lw * inRight - padX;
	float safeTop		= -lh * 0.5f + lh * inTop + padTop;
	float safeBottom	=  lh * 0.5f - lh * inBottom - padBottom;

	if (safeRight <= safeLeft + 160.0f)
	{
		safeLeft = -lw * 0.5f + padX;
		safeRight = lw * 0.5f - padX;
	}
	if (safeBottom <= safeTop + 160.0f)
	{
		safeTop = -lh * 0.5f + padTop;
		safeBottom = lh * 0.5f - padBottom;
	}

	float s = TouchControls_GetScaleMultiplier(config ? config->scale : kTouchScale_Medium);

	// Keep the stick and the action cluster from colliding on narrow screens,
	// and from swallowing the whole play area on short ones.
	float usableW = safeRight - safeLeft;
	float usableH = safeBottom - safeTop;
	float maxScale = SDL_min(usableW / 440.0f, usableH / 250.0f);
	if (maxScale < s)
		s = ClampFloat(maxScale, 0.60f, s);

	outLayout->context		= context;
	outLayout->logicalWidth	= lw;
	outLayout->logicalHeight= lh;
	outLayout->safeLeft		= safeLeft;
	outLayout->safeRight	= safeRight;
	outLayout->safeTop		= safeTop;
	outLayout->safeBottom	= safeBottom;

	if (context == kTouchContext_Menu)
	{
		// Menus are pointer-driven: taps land directly on menu items.
		// The only on-screen control is a leafy Back arrow tucked into the top-left corner.
		if (config && config->menuBack)
		{
			AddButton(outLayout, kTouchControl_MenuBack, kTouchSprite_Back,
					  safeLeft + 32.0f * s, safeTop + 32.0f * s, 60.0f * s, 1.15f);
		}
		return;
	}

	//-----------------------------------------------------------------
	// GAMEPLAY

	// Left: movement stick
	{
		TouchStickSpec* st = &outLayout->stick;
		st->enabled			= true;
		st->floating		= config && config->stickLayout == kTouchStickLayout_Floating;
		st->ringDiameter	= 124.0f * s;
		st->nubDiameter		= 62.0f * s;
		st->maxTravel		= 40.0f * s;
		st->inputTravel		= 56.0f * s;
		st->restX			= safeLeft + st->ringDiameter * 0.5f + 16.0f * s;
		st->restY			= safeBottom - st->ringDiameter * 0.5f - 14.0f * s;
		st->claimRadius		= 100.0f * s;
		st->zoneMinX		= safeLeft + st->ringDiameter * 0.5f;
		st->zoneMaxX		= -lw * 0.08f;
		if (st->zoneMaxX < st->zoneMinX + 40.0f)
			st->zoneMaxX = st->zoneMinX + 40.0f;
		st->zoneMinY		= safeTop + 90.0f * s;
		st->zoneMaxY		= safeBottom - st->ringDiameter * 0.5f;
		if (st->zoneMaxY < st->zoneMinY + 20.0f)
			st->zoneMinY = st->zoneMaxY - 20.0f;
	}

	// Right: action diamond laid out like a gamepad's face buttons
	// (South = Jump, West = Kick, East = Morph into ball, North = Buddy attack).
	{
		float cx = safeRight - 96.0f * s;
		float cy = safeBottom - 96.0f * s;
		float off = 56.0f * s;
		AddButton(outLayout, kTouchControl_Jump,  kTouchSprite_Jump,  cx,       cy + off, 74.0f * s, 1.12f);
		AddButton(outLayout, kTouchControl_Kick,  kTouchSprite_Kick,  cx - off, cy,       70.0f * s, 1.12f);
		AddButton(outLayout, kTouchControl_Morph, kTouchSprite_Morph, cx + off, cy,       62.0f * s, 1.12f);
		AddButton(outLayout, kTouchControl_Buddy, kTouchSprite_Buddy, cx,       cy - off, 58.0f * s, 1.12f);
	}

	// Top-right utility row, just under the infobar
	{
		float y = safeTop + 26.0f * s;
		AddButton(outLayout, kTouchControl_Pause,   kTouchSprite_Pause,   safeRight -  26.0f * s, y, 48.0f * s, 1.15f);
		AddButton(outLayout, kTouchControl_ZoomOut, kTouchSprite_ZoomOut, safeRight -  82.0f * s, y, 44.0f * s, 1.12f);
		AddButton(outLayout, kTouchControl_ZoomIn,  kTouchSprite_ZoomIn,  safeRight - 134.0f * s, y, 44.0f * s, 1.12f);
	}

	// Camera swivel: drag anywhere on the right side of the play area
	outLayout->camera.enabled	= true;
	outLayout->camera.minX		= -lw * 0.05f;
	outLayout->camera.maxX		= lw * 0.5f;
	outLayout->camera.minY		= safeTop;
	outLayout->camera.maxY		= lh * 0.5f;
}

#pragma mark - Hit testing

static void NormToLogical(const TouchLayout* layout, float normX, float normY, float* outLx, float* outLy)
{
	*outLx = (normX - 0.5f) * layout->logicalWidth;
	*outLy = (normY - 0.5f) * layout->logicalHeight;
}

static TouchControlId HitTestButton(const TouchLayout* layout, float lx, float ly)
{
	int bestBtn = -1;
	float bestDistSq = 1e30f;

	for (int b = 0; b < layout->numButtons; b++)
	{
		const TouchButtonSpec* btn = &layout->buttons[b];
		float dx = lx - btn->cx;
		float dy = ly - btn->cy;
		float distSq = dx * dx + dy * dy;
		if (distSq <= btn->hitRadius * btn->hitRadius && distSq < bestDistSq)
		{
			bestDistSq = distSq;
			bestBtn = b;
		}
	}

	if (bestBtn >= 0)
	{
		TouchControlId ctrl = layout->buttons[bestBtn].control;
		if (ctrl > kTouchControl_None && ctrl < NUM_TOUCH_CONTROLS)
			return ctrl;
	}
	return kTouchControl_None;
}

static bool IsInCameraZone(const TouchLayout* layout, float lx, float ly)
{
	const TouchCameraZoneSpec* cz = &layout->camera;
	return cz->enabled && lx >= cz->minX && lx <= cz->maxX && ly >= cz->minY && ly <= cz->maxY;
}

static bool TryClaimStick(TouchControllerState* state, const TouchLayout* layout,
						  SDL_TouchID touchID, SDL_FingerID fingerID, float lx, float ly)
{
	if (!layout || !layout->stick.enabled || state->stickFingerActive)
		return false;

	const TouchStickSpec* st = &layout->stick;
	if (st->floating)
	{
		if (lx <= st->zoneMaxX && ly >= st->zoneMinY - 40.0f)
		{
			state->stickFingerActive = true;
			state->stickTouchId = touchID;
			state->stickFingerId = fingerID;
			state->stickAnchorX = ClampFloat(lx, st->zoneMinX, st->zoneMaxX);
			state->stickAnchorY = ClampFloat(ly, st->zoneMinY, st->zoneMaxY);
			return true;
		}
		return false;
	}

	float dx = lx - st->restX;
	float dy = ly - st->restY;
	if (dx * dx + dy * dy <= st->claimRadius * st->claimRadius)
	{
		state->stickFingerActive = true;
		state->stickTouchId = touchID;
		state->stickFingerId = fingerID;
		state->stickAnchorX = st->restX;
		state->stickAnchorY = st->restY;
		return true;
	}
	return false;
}

static TouchFingerSlot* FindFinger(TouchControllerState* state, SDL_TouchID touchID, SDL_FingerID fingerID)
{
	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
	{
		TouchFingerSlot* f = &state->fingers[i];
		if (f->active && f->touchId == touchID && f->id == fingerID)
			return f;
	}
	return NULL;
}

static void ReleaseFinger(TouchControllerState* state, TouchFingerSlot* f)
{
	if (state->stickFingerActive && state->stickTouchId == f->touchId && state->stickFingerId == f->id)
	{
		state->stickFingerActive = false;
		state->stickTouchId = 0;
		state->stickFingerId = 0;
	}
	memset(f, 0, sizeof(*f));
}

#pragma mark - Events

bool TouchControls_HandleFingerDown(TouchControllerState* state,
									const TouchConfig* config,
									const TouchLayout* layout,
									SDL_TouchID touchID,
									SDL_TouchDeviceType deviceType,
									const char* deviceName,
									SDL_FingerID fingerID,
									float normX,
									float normY)
{
	if (!state)
		return false;

	TouchContext context = layout ? layout->context : kTouchContext_Menu;

	// In Off mode, suppress the gameplay overlay while keeping menu taps enabled so
	// touch-only phones and tablets can never be stranded in a menu.
	if (config && config->overlayMode == kTouchOverlayMode_Off && context != kTouchContext_Menu)
		return false;

	if (!TouchControls_IsDirectTouchDeviceAllowed(touchID, deviceType, deviceName))
		return false;

	bool wasVisible = state->visible;
	state->visible = true;
	state->mouseMotionAccum = 0.0f;
	if (!wasVisible)
		state->lastContext = context;

	// Update an existing slot or allocate a free one
	TouchFingerSlot* f = FindFinger(state, touchID, fingerID);
	if (!f)
	{
		for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
		{
			if (!state->fingers[i].active)
			{
				f = &state->fingers[i];
				break;
			}
		}
	}
	if (!f)
		return true;	// out of slots; still a direct touch

	memset(f, 0, sizeof(*f));
	f->touchId = touchID;
	f->id = fingerID;
	f->normX = normX;
	f->normY = normY;
	f->active = true;

	if (!layout)
	{
		f->showOnly = true;
		return true;
	}

	float lx = 0.0f, ly = 0.0f;
	NormToLogical(layout, normX, normY, &lx, &ly);

	if (context == kTouchContext_Menu)
	{
		// The Back button only exists once the overlay is visible; before that, every
		// tap is a plain pointer tap so the first touch on a menu is never wasted.
		TouchControlId ctrl = wasVisible ? HitTestButton(layout, lx, ly) : kTouchControl_None;
		if (ctrl != kTouchControl_None)
		{
			f->role = kTouchFingerRole_Button;
			state->latchedControlPressed[ctrl] = true;
		}
		else
		{
			f->role = kTouchFingerRole_Pointer;
			state->pointerTapPending = true;
			state->pointerTapNormX = normX;
			state->pointerTapNormY = normY;
			state->pointerKnown = true;
			state->pointerNormX = normX;
			state->pointerNormY = normY;
		}
		return true;
	}

	// Gameplay: steering and swiveling immediately on the revealing touch is desirable;
	// pressing a button that wasn't visible yet is not.
	if (TryClaimStick(state, layout, touchID, fingerID, lx, ly))
	{
		f->role = kTouchFingerRole_Stick;
		return true;
	}

	TouchControlId ctrl = HitTestButton(layout, lx, ly);
	if (ctrl != kTouchControl_None)
	{
		if (wasVisible)
		{
			f->role = kTouchFingerRole_Button;
			// Latch so that FINGER_DOWN + FINGER_UP within the same frame still registers
			state->latchedControlPressed[ctrl] = true;
		}
		else
		{
			f->showOnly = true;
		}
		return true;
	}

	if (IsInCameraZone(layout, lx, ly))
	{
		f->role = kTouchFingerRole_Camera;
		return true;
	}

	// Elsewhere: may slide onto a button or into the fixed stick
	f->role = kTouchFingerRole_Button;
	f->showOnly = !wasVisible;
	return true;
}

void TouchControls_HandleFingerMotion(TouchControllerState* state,
									  const TouchLayout* layout,
									  SDL_TouchID touchID,
									  SDL_TouchDeviceType deviceType,
									  const char* deviceName,
									  SDL_FingerID fingerID,
									  float normX,
									  float normY)
{
	// Motion NEVER reveals a hidden overlay.
	if (!state || !state->visible)
		return;

	if (!TouchControls_IsDirectTouchDeviceAllowed(touchID, deviceType, deviceName))
		return;

	TouchFingerSlot* f = FindFinger(state, touchID, fingerID);
	if (!f)
		return;

	if (f->role == kTouchFingerRole_Camera && !f->showOnly)
		state->pendingCameraNormDX += normX - f->normX;

	f->normX = normX;
	f->normY = normY;
	f->ghostFrames = 0;

	if (f->role == kTouchFingerRole_Pointer)
	{
		state->pointerKnown = true;
		state->pointerNormX = normX;
		state->pointerNormY = normY;
		return;
	}

	// A thumb that missed the fixed stick may slide into it
	if (f->role == kTouchFingerRole_Button && !f->showOnly && layout
		&& layout->stick.enabled && !layout->stick.floating && !state->stickFingerActive)
	{
		float lx = 0.0f, ly = 0.0f;
		NormToLogical(layout, normX, normY, &lx, &ly);
		if (TryClaimStick(state, layout, touchID, fingerID, lx, ly))
			f->role = kTouchFingerRole_Stick;
	}
}

void TouchControls_HandleFingerUp(TouchControllerState* state, SDL_TouchID touchID, SDL_FingerID fingerID)
{
	if (!state)
		return;

	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
	{
		TouchFingerSlot* f = &state->fingers[i];
		if (f->active && f->touchId == touchID && f->id == fingerID)
			ReleaseFinger(state, f);
	}

	if (state->stickFingerActive && state->stickTouchId == touchID && state->stickFingerId == fingerID)
	{
		state->stickFingerActive = false;
		state->stickTouchId = 0;
		state->stickFingerId = 0;
	}
}

void TouchControls_HandleOtherDeviceInput(TouchControllerState* state)
{
	TouchControls_Hide(state);
}

void TouchControls_HandleMouseMotion(TouchControllerState* state, float dx, float dy)
{
	if (!state || !state->visible)
		return;

	state->mouseMotionAccum += fabsf(dx) + fabsf(dy);
	if (state->mouseMotionAccum >= 10.0f)
		TouchControls_Hide(state);
}

void TouchControls_PruneMissingFingers(TouchControllerState* state,
									   const TouchLiveFinger* liveFingers,
									   int numLiveFingers,
									   int maxGhostFrames)
{
	if (!state)
		return;

	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
	{
		TouchFingerSlot* f = &state->fingers[i];
		if (!f->active)
			continue;

		bool found = false;
		for (int j = 0; j < numLiveFingers; j++)
		{
			if (liveFingers[j].touchId == f->touchId && liveFingers[j].fingerId == f->id)
			{
				found = true;
				break;
			}
		}

		if (found)
		{
			f->ghostFrames = 0;
		}
		else if (++f->ghostFrames > maxGhostFrames)
		{
			ReleaseFinger(state, f);
		}
	}
}

#pragma mark - Evaluation

void TouchControls_SyncContext(TouchControllerState* state, const TouchLayout* layout)
{
	if (!state || !layout)
		return;

	// Switching between menu and gameplay clears held fingers, so a gameplay press
	// can't confirm something in a freshly opened pause menu (and vice versa).
	if (state->lastContext != layout->context)
	{
		if (state->visible)
			TouchControls_ClearFingers(state);
		state->lastContext = layout->context;
	}
}

void TouchControls_Evaluate(TouchControllerState* state, const TouchConfig* config, const TouchLayout* layout)
{
	if (!state || !layout)
		return;

	if (config && config->overlayMode == kTouchOverlayMode_Off && layout->context != kTouchContext_Menu)
	{
		TouchControls_Hide(state);
		state->lastContext = layout->context;
		return;
	}

	// Normally a no-op: TouchInput syncs the context before each frame's events.
	// This catches a switch that happens mid-frame.
	TouchControls_SyncContext(state, layout);

	memset(state->controlPressed, 0, sizeof(state->controlPressed));
	memset(&state->output, 0, sizeof(state->output));

	if (!state->visible)
	{
		memset(state->latchedControlPressed, 0, sizeof(state->latchedControlPressed));
		state->stickX = 0.0f;
		state->stickY = 0.0f;
		state->pendingCameraNormDX = 0.0f;
		return;
	}

	// Verify the stick finger is still around
	if (state->stickFingerActive)
	{
		bool found = false;
		for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
		{
			const TouchFingerSlot* f = &state->fingers[i];
			if (f->active && f->touchId == state->stickTouchId && f->id == state->stickFingerId)
			{
				found = true;
				break;
			}
		}
		if (!found || !layout->stick.enabled)
		{
			state->stickFingerActive = false;
			state->stickTouchId = 0;
			state->stickFingerId = 0;
		}
	}

	// Camera drag (normalized -> logical, same scale as NormToLogical)
	state->output.cameraSwipeX = state->pendingCameraNormDX * layout->logicalWidth;
	state->pendingCameraNormDX = 0.0f;

	float rawStickX = 0.0f;
	float rawStickY = 0.0f;

	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
	{
		TouchFingerSlot* f = &state->fingers[i];
		if (!f->active || f->showOnly)
			continue;

		float lx = 0.0f, ly = 0.0f;
		NormToLogical(layout, f->normX, f->normY, &lx, &ly);

		if (state->stickFingerActive && f->touchId == state->stickTouchId && f->id == state->stickFingerId)
		{
			const TouchStickSpec* st = &layout->stick;
			float travel = st->inputTravel > 1.0f ? st->inputTravel : (st->maxTravel > 1.0f ? st->maxTravel : 40.0f);
			float anchorX = st->floating ? ClampFloat(state->stickAnchorX, st->zoneMinX, st->zoneMaxX) : st->restX;
			float anchorY = st->floating ? ClampFloat(state->stickAnchorY, st->zoneMinY, st->zoneMaxY) : st->restY;
			state->stickAnchorX = anchorX;
			state->stickAnchorY = anchorY;

			float dx = (lx - anchorX) / travel;
			float dy = (ly - anchorY) / travel;
			float len = sqrtf(dx * dx + dy * dy);
			if (len > 1.0f)
			{
				dx /= len;
				dy /= len;
			}
			rawStickX = dx;
			rawStickY = dy;
			continue;
		}

		switch (f->role)
		{
			case kTouchFingerRole_Camera:
				break;			// already counted from pendingCameraNormDX, above

			case kTouchFingerRole_Pointer:
				state->output.pointerActive = true;
				state->output.pointerNormX = f->normX;
				state->output.pointerNormY = f->normY;
				break;

			case kTouchFingerRole_Button:
			{
				// Closest hit, so a thumb can slide across neighboring buttons
				TouchControlId ctrl = HitTestButton(layout, lx, ly);
				if (ctrl != kTouchControl_None)
					state->controlPressed[ctrl] = true;
				break;
			}

			default:
				break;
		}
	}

	// Consume same-frame FINGER_DOWN + FINGER_UP taps latched since the last evaluation
	for (int c = 0; c < NUM_TOUCH_CONTROLS; c++)
	{
		if (state->latchedControlPressed[c])
		{
			state->controlPressed[c] = true;
			state->latchedControlPressed[c] = false;
		}
	}

	if (state->stickFingerActive)
	{
		state->stickX = rawStickX;
		state->stickY = rawStickY;
	}
	else
	{
		state->stickX = 0.0f;
		state->stickY = 0.0f;
	}

	if (layout->context == kTouchContext_Menu)
	{
		state->output.menuBack = state->controlPressed[kTouchControl_MenuBack];
		return;
	}

	TouchControls_ApplyStickCurve(state->stickX, state->stickY, &state->output.moveX, &state->output.moveY);
	state->output.jump		= state->controlPressed[kTouchControl_Jump];
	state->output.kick		= state->controlPressed[kTouchControl_Kick];
	state->output.morph		= state->controlPressed[kTouchControl_Morph];
	state->output.buddy		= state->controlPressed[kTouchControl_Buddy];
	state->output.pause		= state->controlPressed[kTouchControl_Pause];
	state->output.zoomIn	= state->controlPressed[kTouchControl_ZoomIn];
	state->output.zoomOut	= state->controlPressed[kTouchControl_ZoomOut];
}

bool TouchControls_ConsumePointerTap(TouchControllerState* state, float* outNormX, float* outNormY)
{
	if (!state || !state->pointerTapPending)
		return false;

	state->pointerTapPending = false;
	if (outNormX)
		*outNormX = state->pointerTapNormX;
	if (outNormY)
		*outNormY = state->pointerTapNormY;
	return true;
}
