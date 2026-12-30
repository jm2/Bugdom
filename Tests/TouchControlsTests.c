//
// TouchControlsTests.c
// Unit tests for TouchControls.c: direct-touch device filtering, reveal/hide
// rules, menu pointer taps and the Back button, gameplay stick (fixed and
// floating), action buttons, camera swivel drags, context switches, ghost
// finger pruning, and visual-to-hitbox alignment across aspect ratios.
//

#include "touch_controls.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(cond)																\
	do {																		\
		if (!(cond)) {															\
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);	\
			exit(1);															\
		}																		\
	} while (0)

#define CHECK_NEAR(a, b, eps) CHECK(fabsf((float)(a) - (float)(b)) <= (eps))

static const SDL_TouchID kScreen = 77;
static const char* kScreenName = "Goodix Capacitive TouchScreen";

static const TouchButtonSpec* FindButton(const TouchLayout* layout, TouchControlId ctrl)
{
	for (int i = 0; i < layout->numButtons; i++)
	{
		if (layout->buttons[i].control == ctrl)
			return &layout->buttons[i];
	}
	return NULL;
}

static float ToNormX(const TouchLayout* layout, float lx) { return lx / layout->logicalWidth + 0.5f; }
static float ToNormY(const TouchLayout* layout, float ly) { return ly / layout->logicalHeight + 0.5f; }

static TouchConfig DefaultConfig(void)
{
	TouchConfig cfg = {
		.overlayMode = kTouchOverlayMode_Auto,
		.stickLayout = kTouchStickLayout_Fixed,
		.opacity = kTouchOpacity_Medium,
		.scale = kTouchScale_Medium,
		.menuBack = false,
	};
	return cfg;
}

static bool Down(TouchControllerState* st, const TouchConfig* cfg, const TouchLayout* layout,
				 SDL_FingerID id, float lx, float ly)
{
	return TouchControls_HandleFingerDown(st, cfg, layout, kScreen, SDL_TOUCH_DEVICE_DIRECT, kScreenName,
										  id, ToNormX(layout, lx), ToNormY(layout, ly));
}

static void Move(TouchControllerState* st, const TouchLayout* layout, SDL_FingerID id, float lx, float ly)
{
	TouchControls_HandleFingerMotion(st, layout, kScreen, SDL_TOUCH_DEVICE_DIRECT, kScreenName,
									 id, ToNormX(layout, lx), ToNormY(layout, ly));
}

static void Up(TouchControllerState* st, SDL_FingerID id)
{
	TouchControls_HandleFingerUp(st, kScreen, id);
}

static void TestDeviceFiltering(void)
{
	CHECK(TouchControls_IsDirectTouchDeviceAllowed(1, SDL_TOUCH_DEVICE_DIRECT, ""));
	CHECK(TouchControls_IsDirectTouchDeviceAllowed(2, SDL_TOUCH_DEVICE_DIRECT, NULL));
	CHECK(TouchControls_IsDirectTouchDeviceAllowed(3, SDL_TOUCH_DEVICE_DIRECT, "ELAN Touchscreen"));
	CHECK(TouchControls_IsDirectTouchDeviceAllowed(4, SDL_TOUCH_DEVICE_DIRECT, "Virtual core touch (seat0)"));
	CHECK(TouchControls_IsDirectTouchDeviceAllowed(5, SDL_TOUCH_DEVICE_DIRECT, "Wacom HID 5266 Finger"));
	CHECK(TouchControls_IsDirectTouchDeviceAllowed(6, SDL_TOUCH_DEVICE_DIRECT, "Wacom Pen and multitouch sensor Finger"));

	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(0, SDL_TOUCH_DEVICE_DIRECT, ""));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(SDL_MOUSE_TOUCHID, SDL_TOUCH_DEVICE_DIRECT, ""));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(SDL_PEN_TOUCHID, SDL_TOUCH_DEVICE_DIRECT, ""));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(7, SDL_TOUCH_DEVICE_INDIRECT_RELATIVE, "Apple Internal Trackpad"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(8, SDL_TOUCH_DEVICE_INDIRECT_ABSOLUTE, "Siri Remote"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(9, SDL_TOUCH_DEVICE_DIRECT, "Synaptics TouchPad"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(10, SDL_TOUCH_DEVICE_DIRECT, "Sony DualSense Wireless Controller"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(11, SDL_TOUCH_DEVICE_DIRECT, "Steam Deck Controller"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(12, SDL_TOUCH_DEVICE_DIRECT, "Wacom HID 5266 Pen"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(13, SDL_TOUCH_DEVICE_DIRECT, "pen"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(14, SDL_TOUCH_DEVICE_DIRECT, "Wacom Intuos S"));
}

static void TestAppearance(void)
{
	for (int o = 0; o < NUM_TOUCH_OPACITY_LEVELS; o++)
	{
		float idle = TouchControls_GetOpacityAlpha((uint8_t) o, false);
		float pressed = TouchControls_GetOpacityAlpha((uint8_t) o, true);
		CHECK(idle > 0.0f && idle <= 1.0f);
		CHECK(pressed > idle && pressed <= 1.0f);
	}
	CHECK(TouchControls_GetScaleMultiplier(kTouchScale_Small) < TouchControls_GetScaleMultiplier(kTouchScale_Medium));
	CHECK(TouchControls_GetScaleMultiplier(kTouchScale_Medium) < TouchControls_GetScaleMultiplier(kTouchScale_Large));
	CHECK(TouchControls_ResolveDefaultScale(true, false) == kTouchScale_Large);
	CHECK(TouchControls_ResolveDefaultScale(true, true) == kTouchScale_Medium);
	CHECK(TouchControls_ResolveDefaultScale(false, true) == kTouchScale_Medium);
}

static void TestStickCurve(void)
{
	float x, y;

	TouchControls_ApplyStickCurve(0.05f, 0.05f, &x, &y);
	CHECK(x == 0.0f && y == 0.0f);

	TouchControls_ApplyStickCurve(1.0f, 0.0f, &x, &y);
	CHECK_NEAR(x, 1.0f, 1e-5f);
	CHECK_NEAR(y, 0.0f, 1e-5f);

	TouchControls_ApplyStickCurve(0.0f, -1.0f, &x, &y);
	CHECK_NEAR(y, -1.0f, 1e-5f);

	// Monotonic and direction-preserving
	float prev = 0.0f;
	for (int i = 1; i <= 20; i++)
	{
		float r = i / 20.0f;
		TouchControls_ApplyStickCurve(r * 0.6f, r * 0.8f, &x, &y);
		float mag = sqrtf(x * x + y * y);
		CHECK(mag >= prev);
		if (mag > 0)
			CHECK_NEAR(x / mag, 0.6f, 1e-4f);
		prev = mag;
	}

	// Gentle near the center
	TouchControls_ApplyStickCurve(0.4f, 0.0f, &x, &y);
	CHECK(x < 0.4f);
}

static void TestLayoutsFitSafeArea(void)
{
	const float aspects[] = { 4.0f / 3.0f, 16.0f / 10.0f, 16.0f / 9.0f, 19.5f / 9.0f, 21.0f / 9.0f };
	const TouchSafeInsets insetsList[] = {
		{ 0, 0, 0, 0 },
		{ 0.05f, 0.05f, 0.0f, 0.04f },					// notched phone in landscape
		{ 0, 0, 62.0f / 480.0f, 60.0f / 480.0f },		// infobar + bottom bar
	};

	for (int scale = 0; scale < NUM_TOUCH_SCALE_LEVELS; scale++)
	for (size_t a = 0; a < sizeof(aspects) / sizeof(aspects[0]); a++)
	for (size_t n = 0; n < sizeof(insetsList) / sizeof(insetsList[0]); n++)
	{
		TouchConfig cfg = DefaultConfig();
		cfg.scale = (uint8_t) scale;
		TouchLayout layout;
		float lh = TOUCH_LOGICAL_HEIGHT;
		float lw = lh * aspects[a];
		TouchControls_ComputeLayout(lw, lh, &insetsList[n], kTouchContext_Gameplay, &cfg, &layout);

		CHECK(layout.context == kTouchContext_Gameplay);
		CHECK(layout.stick.enabled);
		CHECK(layout.numButtons == 7);

		// Every control lies inside the safe rect, and no two buttons overlap visually
		for (int i = 0; i < layout.numButtons; i++)
		{
			const TouchButtonSpec* b = &layout.buttons[i];
			float r = b->diameter * 0.5f;
			CHECK(b->cx - r >= layout.safeLeft - 0.5f);
			CHECK(b->cx + r <= layout.safeRight + 0.5f);
			CHECK(b->cy - r >= layout.safeTop - 0.5f);
			CHECK(b->cy + r <= layout.safeBottom + 0.5f);
			CHECK(b->hitRadius >= r);

			for (int j = i + 1; j < layout.numButtons; j++)
			{
				const TouchButtonSpec* c = &layout.buttons[j];
				float d = hypotf(b->cx - c->cx, b->cy - c->cy);
				CHECK(d >= (b->diameter + c->diameter) * 0.5f - 0.5f);
			}

			// Buttons stay clear of the stick ring
			float ds = hypotf(b->cx - layout.stick.restX, b->cy - layout.stick.restY);
			CHECK(ds >= r + layout.stick.ringDiameter * 0.5f);
		}

		float sr = layout.stick.ringDiameter * 0.5f;
		CHECK(layout.stick.restX - sr >= layout.safeLeft - 0.5f);
		CHECK(layout.stick.restY + sr <= layout.safeBottom + 0.5f);
		CHECK(layout.stick.inputTravel >= layout.stick.maxTravel);

		// The camera zone starts to the right of the stick
		CHECK(layout.camera.enabled);
		CHECK(layout.camera.minX > layout.stick.restX + sr);
	}
}

static void TestMenuLayout(void)
{
	TouchConfig cfg = DefaultConfig();
	TouchLayout layout;

	TouchControls_ComputeLayout(640, 480, NULL, kTouchContext_Menu, &cfg, &layout);
	CHECK(layout.numButtons == 0);
	CHECK(!layout.stick.enabled);
	CHECK(!layout.camera.enabled);

	cfg.menuBack = true;
	TouchControls_ComputeLayout(640, 480, NULL, kTouchContext_Menu, &cfg, &layout);
	CHECK(layout.numButtons == 1);
	CHECK(layout.buttons[0].control == kTouchControl_MenuBack);
	CHECK(layout.buttons[0].sprite == kTouchSprite_Back);
	CHECK(layout.buttons[0].cx < 0 && layout.buttons[0].cy < 0);	// top-left
}

static void TestRevealAndHide(void)
{
	TouchConfig cfg = DefaultConfig();
	TouchLayout layout;
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Gameplay, &cfg, &layout);

	TouchControllerState st;
	TouchControls_Reset(&st);
	CHECK(!st.visible);

	// Rejected devices never reveal the overlay
	CHECK(!TouchControls_HandleFingerDown(&st, &cfg, &layout, 5, SDL_TOUCH_DEVICE_INDIRECT_RELATIVE, "Trackpad", 1, 0.9f, 0.9f));
	CHECK(!st.visible);

	// Motion never reveals
	Move(&st, &layout, 1, 0, 0);
	CHECK(!st.visible);

	// First touch on a hidden button reveals without pressing
	const TouchButtonSpec* jump = FindButton(&layout, kTouchControl_Jump);
	CHECK(jump);
	CHECK(Down(&st, &cfg, &layout, 1, jump->cx, jump->cy));
	CHECK(st.visible);
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK(!st.output.jump);
	Up(&st, 1);

	// Now that it's visible, a tap presses (latched even if released in the same frame)
	CHECK(Down(&st, &cfg, &layout, 2, jump->cx, jump->cy));
	Up(&st, 2);
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK(st.output.jump);
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK(!st.output.jump);

	// Other input hides immediately
	TouchControls_HandleOtherDeviceInput(&st);
	CHECK(!st.visible);

	// Small mouse jitter doesn't hide, deliberate motion does
	CHECK(Down(&st, &cfg, &layout, 3, 0, 0));
	Up(&st, 3);
	TouchControls_HandleMouseMotion(&st, 2, 1);
	CHECK(st.visible);
	TouchControls_HandleMouseMotion(&st, 6, 4);
	CHECK(!st.visible);
}

static void TestOffMode(void)
{
	TouchConfig cfg = DefaultConfig();
	cfg.overlayMode = kTouchOverlayMode_Off;

	TouchLayout game, menu;
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Gameplay, &cfg, &game);
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Menu, &cfg, &menu);

	TouchControllerState st;
	TouchControls_Reset(&st);

	// Gameplay touches are ignored...
	CHECK(!Down(&st, &cfg, &game, 1, 0, 0));
	CHECK(!st.visible);

	// ...but menu taps still work so a touch-only device can reach Settings
	CHECK(Down(&st, &cfg, &menu, 2, 10, 20));
	float nx, ny;
	CHECK(TouchControls_ConsumePointerTap(&st, &nx, &ny));
	CHECK_NEAR(nx, ToNormX(&menu, 10), 1e-5f);
	CHECK_NEAR(ny, ToNormY(&menu, 20), 1e-5f);
	Up(&st, 2);

	// Entering gameplay in Off mode hides everything
	TouchControls_Evaluate(&st, &cfg, &game);
	CHECK(!st.visible);
}

static void TestMenuPointerAndBack(void)
{
	TouchConfig cfg = DefaultConfig();
	cfg.menuBack = true;
	TouchLayout layout;
	TouchControls_ComputeLayout(640, 480, NULL, kTouchContext_Menu, &cfg, &layout);
	const TouchButtonSpec* back = FindButton(&layout, kTouchControl_MenuBack);
	CHECK(back);

	TouchControllerState st;
	TouchControls_Reset(&st);

	// The very first tap is a pointer tap, even on top of the (still hidden) Back button
	CHECK(Down(&st, &cfg, &layout, 1, back->cx, back->cy));
	CHECK(st.pointerTapPending);
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK(!st.output.menuBack);
	CHECK(st.output.pointerActive);
	CHECK(TouchControls_ConsumePointerTap(&st, NULL, NULL));
	CHECK(!TouchControls_ConsumePointerTap(&st, NULL, NULL));		// once per tap

	// Dragging updates the pointer position
	Move(&st, &layout, 1, 100, 50);
	CHECK(st.pointerKnown);
	CHECK_NEAR(st.pointerNormX, ToNormX(&layout, 100), 1e-5f);
	Up(&st, 1);
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK(!st.output.pointerActive);
	CHECK(st.pointerKnown);		// cursor stays where the finger lifted

	// Once visible, the Back button works and is not a pointer tap
	CHECK(Down(&st, &cfg, &layout, 2, back->cx, back->cy));
	CHECK(!st.pointerTapPending);
	Up(&st, 2);
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK(st.output.menuBack);
}

static void TestFixedStick(void)
{
	TouchConfig cfg = DefaultConfig();
	TouchLayout layout;
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Gameplay, &cfg, &layout);
	const TouchStickSpec* stick = &layout.stick;

	TouchControllerState st;
	TouchControls_Reset(&st);

	// Steering works immediately, even on the touch that reveals the overlay
	CHECK(Down(&st, &cfg, &layout, 1, stick->restX, stick->restY));
	CHECK(st.stickFingerActive);
	Move(&st, &layout, 1, stick->restX + stick->inputTravel * 2, stick->restY);
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK_NEAR(st.stickX, 1.0f, 1e-4f);
	CHECK_NEAR(st.output.moveX, 1.0f, 1e-4f);
	CHECK_NEAR(st.output.moveY, 0.0f, 1e-4f);

	// Pull back
	Move(&st, &layout, 1, stick->restX, stick->restY + stick->inputTravel);
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK_NEAR(st.output.moveY, 1.0f, 1e-4f);

	// A second finger can press buttons while steering
	const TouchButtonSpec* kick = FindButton(&layout, kTouchControl_Kick);
	CHECK(Down(&st, &cfg, &layout, 2, kick->cx, kick->cy));
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK(st.output.kick);
	CHECK(st.output.moveY > 0.9f);

	Up(&st, 1);
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK(!st.stickFingerActive);
	CHECK(st.output.moveX == 0.0f && st.output.moveY == 0.0f);
	CHECK(st.output.kick);
	Up(&st, 2);

	// A thumb that lands just outside the claim radius can slide into the stick
	float missX = stick->restX + stick->claimRadius + 20;
	if (missX < layout.camera.minX)
	{
		CHECK(Down(&st, &cfg, &layout, 3, missX, stick->restY));
		CHECK(!st.stickFingerActive);
		Move(&st, &layout, 3, stick->restX + 5, stick->restY);
		CHECK(st.stickFingerActive);
		Up(&st, 3);
	}
}

static void TestFloatingStick(void)
{
	TouchConfig cfg = DefaultConfig();
	cfg.stickLayout = kTouchStickLayout_Floating;
	TouchLayout layout;
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Gameplay, &cfg, &layout);
	const TouchStickSpec* stick = &layout.stick;
	CHECK(stick->floating);

	TouchControllerState st;
	TouchControls_Reset(&st);

	float ax = (stick->zoneMinX + stick->zoneMaxX) * 0.5f;
	float ay = (stick->zoneMinY + stick->zoneMaxY) * 0.5f;
	CHECK(Down(&st, &cfg, &layout, 1, ax, ay));
	CHECK(st.stickFingerActive);
	CHECK_NEAR(st.stickAnchorX, ax, 1e-3f);
	CHECK_NEAR(st.stickAnchorY, ay, 1e-3f);

	Move(&st, &layout, 1, ax - stick->inputTravel, ay);
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK_NEAR(st.output.moveX, -1.0f, 1e-4f);

	// Touches on the right half never grab the floating stick
	TouchControllerState st2;
	TouchControls_Reset(&st2);
	CHECK(Down(&st2, &cfg, &layout, 1, layout.logicalWidth * 0.3f, 0));
	CHECK(!st2.stickFingerActive);
}

static void TestCameraSwivel(void)
{
	TouchConfig cfg = DefaultConfig();
	TouchLayout layout;
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Gameplay, &cfg, &layout);

	TouchControllerState st;
	TouchControls_Reset(&st);

	float x0 = layout.camera.minX + 40;
	float y0 = layout.safeTop + 120;
	CHECK(Down(&st, &cfg, &layout, 1, x0, y0));
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK_NEAR(st.output.cameraSwipeX, 0.0f, 1e-4f);

	Move(&st, &layout, 1, x0 + 30, y0 + 10);
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK_NEAR(st.output.cameraSwipeX, 30.0f, 1e-2f);

	// Delta is per evaluation, not cumulative
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK_NEAR(st.output.cameraSwipeX, 0.0f, 1e-4f);

	// A camera finger sliding across buttons doesn't press them
	const TouchButtonSpec* jump = FindButton(&layout, kTouchControl_Jump);
	Move(&st, &layout, 1, jump->cx, jump->cy);
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK(!st.output.jump);
	CHECK(st.output.cameraSwipeX != 0.0f);
	Up(&st, 1);

	// Buttons take priority over the camera zone
	CHECK(Down(&st, &cfg, &layout, 2, jump->cx, jump->cy));
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK(st.output.jump);
	CHECK(st.output.cameraSwipeX == 0.0f);
}

static void TestCameraSwipeSurvivesRelease(void)
{
	TouchConfig cfg = DefaultConfig();
	TouchLayout layout;
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Gameplay, &cfg, &layout);

	TouchControllerState st;
	TouchControls_Reset(&st);

	float x0 = layout.camera.minX + 40;
	float y0 = layout.safeTop + 120;
	CHECK(Down(&st, &cfg, &layout, 1, x0, y0));
	TouchControls_Evaluate(&st, &cfg, &layout);

	// Drag and lift within one event pump: the drag still turns the camera
	Move(&st, &layout, 1, x0 + 25, y0);
	Up(&st, 1);
	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK_NEAR(st.output.cameraSwipeX, 25.0f, 1e-2f);

	TouchControls_Evaluate(&st, &cfg, &layout);
	CHECK_NEAR(st.output.cameraSwipeX, 0.0f, 1e-4f);
}

static void TestCameraSwipeIgnoresResize(void)
{
	TouchConfig cfg = DefaultConfig();
	TouchLayout layout;
	TouchControls_ComputeLayout(800, 480, NULL, kTouchContext_Gameplay, &cfg, &layout);

	TouchControllerState st;
	TouchControls_Reset(&st);

	// Off center (normalized X = 0.75), where old and new logical X differ
	float x0 = layout.logicalWidth * 0.25f;
	float y0 = layout.safeTop + 120;
	CHECK(Down(&st, &cfg, &layout, 1, x0, y0));
	CHECK(st.fingers[0].active && st.fingers[0].role == kTouchFingerRole_Camera);
	TouchControls_Evaluate(&st, &cfg, &layout);

	// The window grows under a finger that holds still: no camera motion
	TouchLayout wider;
	TouchControls_ComputeLayout(1200, 480, NULL, kTouchContext_Gameplay, &cfg, &wider);
	CHECK(wider.logicalWidth != layout.logicalWidth);
	TouchControls_Evaluate(&st, &cfg, &wider);
	CHECK_NEAR(st.output.cameraSwipeX, 0.0f, 1e-4f);

	// Motion after the resize is measured in the new layout's units
	float lx = 0.0f;
	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
		if (st.fingers[i].active)
			lx = (st.fingers[i].normX - 0.5f) * wider.logicalWidth;
	Move(&st, &wider, 1, lx + 30, y0);
	TouchControls_Evaluate(&st, &cfg, &wider);
	CHECK_NEAR(st.output.cameraSwipeX, 30.0f, 1e-2f);
}

static void TestContextSwitchClearsFingers(void)
{
	TouchConfig cfg = DefaultConfig();
	TouchLayout game, menu;
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Gameplay, &cfg, &game);
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Menu, &cfg, &menu);

	TouchControllerState st;
	TouchControls_Reset(&st);
	const TouchButtonSpec* pause = FindButton(&game, kTouchControl_Pause);

	CHECK(Down(&st, &cfg, &game, 9, 0, 0));		// reveal
	Up(&st, 9);
	CHECK(Down(&st, &cfg, &game, 1, pause->cx, pause->cy));
	TouchControls_Evaluate(&st, &cfg, &game);
	CHECK(st.output.pause);

	// The pause menu opens while the finger is still down: it must not click anything
	TouchControls_Evaluate(&st, &cfg, &menu);
	CHECK(!st.output.pointerActive);
	CHECK(!st.output.menuBack);
	CHECK(!TouchControls_ConsumePointerTap(&st, NULL, NULL));
	Up(&st, 1);
}

static void TestTapInFirstMenuFrameSurvives(void)
{
	TouchConfig cfg = DefaultConfig();
	TouchLayout game, menu;
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Gameplay, &cfg, &game);
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Menu, &cfg, &menu);

	TouchControllerState st;
	TouchControls_Reset(&st);
	const TouchButtonSpec* pause = FindButton(&game, kTouchControl_Pause);

	CHECK(Down(&st, &cfg, &game, 9, 0, 0));		// reveal
	Up(&st, 9);
	TouchControls_SyncContext(&st, &game);
	CHECK(Down(&st, &cfg, &game, 1, pause->cx, pause->cy));
	TouchControls_Evaluate(&st, &cfg, &game);
	CHECK(st.output.pause);

	// Next frame, the pause menu is up: the frame starts by syncing to it, which
	// drops the held Pause finger...
	TouchControls_SyncContext(&st, &menu);
	CHECK(!st.output.pause);
	Up(&st, 1);

	// ...so a tap made during that same frame's events is a menu tap that survives
	// evaluation, instead of being cleared with the old context's fingers.
	CHECK(Down(&st, &cfg, &menu, 2, 0, 0));
	CHECK(st.pointerTapPending);
	TouchControls_Evaluate(&st, &cfg, &menu);
	CHECK(st.output.pointerActive);
	CHECK(TouchControls_ConsumePointerTap(&st, NULL, NULL));
	Up(&st, 2);
}

static void TestGhostFingerPruning(void)
{
	TouchConfig cfg = DefaultConfig();
	TouchLayout layout;
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Gameplay, &cfg, &layout);

	TouchControllerState st;
	TouchControls_Reset(&st);
	CHECK(Down(&st, &cfg, &layout, 1, layout.stick.restX, layout.stick.restY));
	CHECK(st.stickFingerActive);

	TouchLiveFinger live = { kScreen, 1 };
	for (int i = 0; i < 20; i++)
		TouchControls_PruneMissingFingers(&st, &live, 1, 3);
	CHECK(st.stickFingerActive);

	for (int i = 0; i < 3; i++)
		TouchControls_PruneMissingFingers(&st, NULL, 0, 3);
	CHECK(st.stickFingerActive);
	TouchControls_PruneMissingFingers(&st, NULL, 0, 3);
	CHECK(!st.stickFingerActive);
}

static void TestHitboxesMatchVisuals(void)
{
	TouchConfig cfg = DefaultConfig();
	TouchLayout layout;
	TouchControls_ComputeLayout(1040, 480, NULL, kTouchContext_Gameplay, &cfg, &layout);

	TouchControllerState st;
	TouchControls_Reset(&st);
	CHECK(Down(&st, &cfg, &layout, 99, 0, -200));		// reveal
	Up(&st, 99);

	// Tapping the visual center of each button presses exactly that button
	for (int i = 0; i < layout.numButtons; i++)
	{
		const TouchButtonSpec* b = &layout.buttons[i];
		SDL_FingerID id = 100 + i;
		CHECK(Down(&st, &cfg, &layout, id, b->cx, b->cy));
		TouchControls_Evaluate(&st, &cfg, &layout);
		for (int c = kTouchControl_None + 1; c < NUM_TOUCH_CONTROLS; c++)
			CHECK(st.controlPressed[c] == (c == (int) b->control));
		Up(&st, id);
		TouchControls_Evaluate(&st, &cfg, &layout);
	}
}

int main(void)
{
	TestDeviceFiltering();
	TestAppearance();
	TestStickCurve();
	TestLayoutsFitSafeArea();
	TestMenuLayout();
	TestRevealAndHide();
	TestOffMode();
	TestMenuPointerAndBack();
	TestFixedStick();
	TestFloatingStick();
	TestCameraSwivel();
	TestCameraSwipeSurvivesRelease();
	TestCameraSwipeIgnoresResize();
	TestContextSwitchClearsFingers();
	TestTapInFirstMenuFrameSurvives();
	TestGhostFingerPruning();
	TestHitboxesMatchVisuals();
	printf("TouchControlsTests: all passed\n");
	return 0;
}
