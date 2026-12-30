// SDL 3 MAINTENANCE.C
// (C) 2025 Iliyas Jorio
// This file is part of Bugdom. https://github.com/jorio/bugdom

#include "game.h"

char					gTypedAsciiKey = '\0';

// Printable ASCII typed but not handed out yet. One text event can carry several
// characters (an on-screen keyboard commit, an IME), and the game takes one per frame.
static char				gTypedTextQueue[64];
static int				gTypedTextHead = 0;
static int				gTypedTextCount = 0;

static const uint32_t	kDebugTextUpdateInterval = 0;//50;
static uint32_t			gDebugTextFrameAccumulator = 0;
static uint32_t			gDebugTextLastUpdatedAt = 0;
static char				gDebugTextBuffer[1024];

void FlushTypedText(void)
{
	gTypedTextHead = 0;
	gTypedTextCount = 0;
	gTypedAsciiKey = '\0';
}

static void QueueTypedText(const char* utf8)
{
	// Keep each printable ASCII byte, in order. UTF-8 continuation and lead bytes are
	// all >= 0x80, so this skips non-ASCII characters without losing the ones after them.
	for (const char* c = utf8; *c; c++)
	{
		if (*c < ' ' || *c > '~')
			continue;
		if (gTypedTextCount == (int) sizeof(gTypedTextQueue))
			break;
		gTypedTextQueue[(gTypedTextHead + gTypedTextCount) % sizeof(gTypedTextQueue)] = *c;
		gTypedTextCount++;
	}
}

static void UpdateDebugStats(void)
{
	uint32_t ticksNow = SDL_GetTicks();
	uint32_t ticksElapsed = ticksNow - gDebugTextLastUpdatedAt;
	if (ticksElapsed >= kDebugTextUpdateInterval)
	{
		float fps;
		if (kDebugTextUpdateInterval == 0)
			fps = gFramesPerSecond;
		else
			fps = 1000.0f * gDebugTextFrameAccumulator / (float)ticksElapsed;

		const char* debugModeName = "???";
		switch (gDebugMode)
		{
			case 1: debugModeName = ""; break;
			case 2: debugModeName = "show collisions"; break;
			case 3: debugModeName = "show splines"; break;
		}

		SDL_snprintf(
				gDebugTextBuffer, sizeof(gDebugTextBuffer),
				"fps: %d\ntris: %d\nmeshes: %d+%d\ntiles: %ld/%ld%s\nnodes: %d\nheap: %dK, %dp\n\nx: %d\nz: %d\ny: %.3f %s%s\n%s\n%s\n\n\n\n\n\n\n\n\n"
				"Bugdom %s - SDL %s\nOpenGL %s, %s @ %dx%d",
				(int)roundf(fps),
				gRenderStats.triangles,
				gRenderStats.meshesPass1,
				gRenderStats.meshesPass2,
				gSupertileBudget - gNumFreeSupertiles,
				gSupertileBudget,
				gSuperTileMemoryListExists ? "" : " (no terrain)",
				gNumObjNodes,
				(int)(Pomme_GetHeapSize() / 1024),
				(int)Pomme_GetNumAllocs(),
				(int)(gPlayerObj? gPlayerObj->Coord.x: 0),
				(int)(gPlayerObj? gPlayerObj->Coord.z: 0),
				gPlayerObj? gPlayerObj->Coord.y: 0,
				(gPlayerObj && gPlayerObj->StatusBits & STATUS_BIT_ONGROUND)? "G" : "",
				(gPlayerObj && gPlayerObj->MPlatform)? "M" : "",
				debugModeName,
				gLiquidCheat ? "Liquid cheat ON" : "",
				GAME_VERSION,
				SDL_GetRevision(),
				glGetString(GL_VERSION),
				glGetString(GL_RENDERER),
				gWindowWidth,
				gWindowHeight
		);
		QD3D_UpdateDebugTextMesh(gDebugTextBuffer);
		gDebugTextFrameAccumulator = 0;
		gDebugTextLastUpdatedAt = ticksNow;
	}
	gDebugTextFrameAccumulator++;
}

void DoSDLMaintenance(void)
{
	switch (gDebugMode)
	{
		case DEBUG_MODE_OFF:
		case DEBUG_MODE_NOTEXTURES:
		case DEBUG_MODE_WIREFRAME:
			break;
		default:
			UpdateDebugStats();
			break;
	}

	// Reset these on every new frame
	gTypedAsciiKey = '\0';
	TouchInput_BeginEventPump();

	SDL_Event event;
	while (SDL_PollEvent(&event))
	{
		TouchInput_HandleEvent(&event);

		switch (event.type)
		{
			case SDL_EVENT_QUIT:
			case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
				CleanQuit();
				return;

			case SDL_EVENT_WINDOW_FOCUS_LOST:
				// On Mac, always restore system mouse accel if cmd-tabbing away from the game
				SetMacLinearMouse(0);
				break;

			case SDL_EVENT_WINDOW_FOCUS_GAINED:
				// On Mac, kill mouse accel when focus is regained only if the game has captured the mouse
				if (SDL_GetWindowRelativeMouseMode(gSDLWindow))
					SetMacLinearMouse(1);
				break;

			case SDL_EVENT_TEXT_INPUT:
				// The text event gives us UTF-8. Keep only printable ASCII characters.
				QueueTypedText(event.text.text);
				break;

			case SDL_EVENT_MOUSE_MOTION:
				if (!gEatMouse)
					MouseSmoothing_OnMouseMotion(&event.motion);
				break;

			case SDL_EVENT_GAMEPAD_ADDED:
				TryOpenGamepad(false);
				break;

			case SDL_EVENT_GAMEPAD_REMOVED:
				OnJoystickRemoved(event.gdevice.which);
				break;
		}
	}

	// Hand out one typed character per frame
	if (gTypedTextCount > 0)
	{
		gTypedAsciiKey = gTypedTextQueue[gTypedTextHead];
		gTypedTextHead = (gTypedTextHead + 1) % (int) sizeof(gTypedTextQueue);
		gTypedTextCount--;
	}

	// Ensure the clipping pane gets resized properly after switching in or out of fullscreen mode
	int width, height;
	SDL_GetWindowSizeInPixels(gSDLWindow, &width, &height);
	QD3D_OnWindowResized(width, height);

	if (GetNewKeyState_SDL(SDL_SCANCODE_F8))
	{
		gDebugMode++;
		gDebugMode %= NUM_DEBUG_MODES;
		gDebugTextLastUpdatedAt = 0;
		QD3D_UpdateDebugTextMesh(NULL);

		Render_SetWireframe(gDebugMode == DEBUG_MODE_WIREFRAME);
	}
}
