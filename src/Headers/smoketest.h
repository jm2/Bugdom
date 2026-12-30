// SMOKETEST.H
// Headless startup/render checks driven by environment variables.
// (C) 2026 Bugdom port contributors
// This file is part of Bugdom. https://github.com/jorio/bugdom

#pragma once

#include <stdbool.h>

// Environment variables (all optional; smoke mode is off unless one of
// BUGDOM_SMOKE_LEVEL or BUGDOM_SMOKE_SCREEN is set):
//
//   BUGDOM_SMOKE_LEVEL=<0..9>        Jump straight into a level, skipping intro screens.
//   BUGDOM_SMOKE_SCREEN=<name>       Show a menu screen instead: title, mainmenu, settings,
//                                    levelselect, highscores, fileselect, bonus, paused.
//   BUGDOM_SMOKE_FRAMES=<n>          Frames to render before exiting cleanly (default 90).
//   BUGDOM_SMOKE_DUMP=<path.ppm>     Write one rendered frame as a binary PPM.
//   BUGDOM_SMOKE_DUMP_FRAME=<n>      Which frame to dump (default: the last one).
//   BUGDOM_SMOKE_TOUCH=1             Force the touch-control overlay to be visible.
//   BUGDOM_SMOKE_CURSOR=1            Draw the gamepad menu cursor used where there's no system cursor.
//   BUGDOM_SMOKE_WIDTH / _HEIGHT     Window size (default 960x540).
//
// Smoke mode also pins the frame rate to 30 fps, seeds the RNG with 0, and disables
// fullscreen and vsync so runs are reproducible under SDL's offscreen video driver.

typedef struct
{
	bool	active;
	int		level;				// -1 if not running a level
	char	screen[32];			// empty if not running a screen
	int		frames;
	int		dumpFrame;
	char	dumpPath[1024];
	bool	forceTouchOverlay;
	bool	forceSoftwareCursor;
	int		width;
	int		height;
	int		frameCounter;
} SmokeTestState;

extern SmokeTestState gSmoke;

void Smoke_ReadEnvironment(void);
void Smoke_ApplyPrefsOverrides(void);
void Smoke_OnFrameRendered(void);
bool Smoke_ShouldEndLevel(void);
