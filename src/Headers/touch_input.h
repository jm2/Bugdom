//
// touch_input.h
// Glue between the pure touch state machine (touch_controls.h) and the game:
// SDL events, key states, menu pointer, camera swivel, and overlay rendering.
//

#pragma once

#include <SDL3/SDL.h>
#include <stdbool.h>

// Called once per session before any input is read.
void TouchInput_Reset(void);

// Start of DoSDLMaintenance: drops menu taps nobody consumed during the last frame, and
// syncs the overlay to the current menu/gameplay context before the frame's events.
void TouchInput_BeginEventPump(void);

// Feeds one SDL event (finger, mouse, keyboard, gamepad, window) to the touch layer.
void TouchInput_HandleEvent(const SDL_Event* event);

// Called from UpdateInput: refreshes the layout and evaluates fingers for this frame.
void TouchInput_Update(void);

// True while a touch control maps onto the given kKey_* need this frame.
bool TouchInput_IsKeyDown(int key);

// Stick deflection for this frame (after dead zone/curve). Returns false if idle.
bool TouchInput_GetMoveVector(float* outX, float* outY);

// Camera swivel requested by a horizontal drag this frame, in gCameraControlDelta units.
float TouchInput_GetCameraSwivel(void);

// Menu pointer: last touched position, in drawable pixels. False if touch isn't the active pointer.
bool TouchInput_GetPointerPosition(float* outX, float* outY);

// Menu pointer: consume a pending tap (acts like a left click).
bool TouchInput_ConsumeTap(void);

// Forget pending taps (e.g. when the game eats mouse events across screen transitions).
void TouchInput_ClearTaps(void);

// The current screen polled a "cancel" input, so the touch overlay offers a Back button.
void TouchInput_NoteCancelPolled(void);

// Overlay visibility, for the analog cursor and the renderer.
bool TouchInput_IsPointerActive(void);
bool TouchInput_IsOverlayVisible(void);

// Lifecycle: drop fingers when the app loses focus or goes to the background.
void TouchInput_ClearFingers(void);

// Draws the overlay in its own 2D pass. Call once per frame, after the scene and HUD.
void TouchInput_DrawOverlay(void);
