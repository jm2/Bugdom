// SMOKETEST.C
// Headless startup/render checks driven by environment variables. See smoketest.h.
// (C) 2026 Bugdom port contributors
// This file is part of Bugdom. https://github.com/jorio/bugdom

#include "game.h"
#include "smoketest.h"

SmokeTestState gSmoke =
{
	.active = false,
	.level = -1,
	.screen = "",
	.frames = 90,
	.dumpFrame = -1,
	.dumpPath = "",
	.forceTouchOverlay = false,
	.forceSoftwareCursor = false,
	.width = 960,
	.height = 540,
	.frameCounter = 0,
};

static int ReadIntEnv(const char* name, int fallback, int minValue, int maxValue)
{
	const char* text = SDL_getenv(name);
	if (!text || !text[0])
		return fallback;

	char* end = NULL;
	long value = SDL_strtol(text, &end, 10);
	if (!end || *end != '\0' || value < minValue || value > maxValue)
	{
		SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SMOKE: invalid %s=%s (expected %d..%d)",
					 name, text, minValue, maxValue);
		ExitToShell();
	}
	return (int) value;
}

void Smoke_ReadEnvironment(void)
{
	gSmoke.level = ReadIntEnv("BUGDOM_SMOKE_LEVEL", -1, 0, NUM_LEVELS - 1);

	const char* screen = SDL_getenv("BUGDOM_SMOKE_SCREEN");
	if (screen && screen[0])
		SDL_strlcpy(gSmoke.screen, screen, sizeof(gSmoke.screen));

	gSmoke.active = gSmoke.level >= 0 || gSmoke.screen[0];
	if (!gSmoke.active)
		return;

	gSmoke.frames		= ReadIntEnv("BUGDOM_SMOKE_FRAMES", 90, 1, 100000);
	gSmoke.dumpFrame	= ReadIntEnv("BUGDOM_SMOKE_DUMP_FRAME", gSmoke.frames - 1, 0, 100000);
	gSmoke.width		= ReadIntEnv("BUGDOM_SMOKE_WIDTH", 960, 64, 8192);
	gSmoke.height		= ReadIntEnv("BUGDOM_SMOKE_HEIGHT", 540, 64, 8192);
	gSmoke.forceTouchOverlay = ReadIntEnv("BUGDOM_SMOKE_TOUCH", 0, 0, 1) != 0;
	gSmoke.forceSoftwareCursor = ReadIntEnv("BUGDOM_SMOKE_CURSOR", 0, 0, 1) != 0;

	const char* dump = SDL_getenv("BUGDOM_SMOKE_DUMP");
	if (dump && dump[0])
		SDL_strlcpy(gSmoke.dumpPath, dump, sizeof(gSmoke.dumpPath));

	SDL_Log("SMOKE: level=%d screen=\"%s\" frames=%d", gSmoke.level, gSmoke.screen, gSmoke.frames);
}

void Smoke_ApplyPrefsOverrides(void)
{
	if (!gSmoke.active)
		return;

	gGamePrefs.fullscreen = false;
	gGamePrefs.vsync = false;
	gGamePrefs.antialiasingLevel = 0;
	gGamePrefs.displayNumMinus1 = 0;
}

static void DumpFrame(void)
{
	int w = 0;
	int h = 0;
	SDL_GetWindowSizeInPixels(gSDLWindow, &w, &h);
	if (w <= 0 || h <= 0)
	{
		SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SMOKE: can't dump a %dx%d framebuffer", w, h);
		return;
	}

	size_t rowBytes = (size_t) w * 4;
	uint8_t* pixels = SDL_malloc(rowBytes * (size_t) h);
	if (!pixels)
	{
		SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SMOKE: out of memory for frame dump");
		return;
	}

	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);

	SDL_IOStream* out = SDL_IOFromFile(gSmoke.dumpPath, "wb");
	if (!out)
	{
		SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SMOKE: couldn't open %s: %s", gSmoke.dumpPath, SDL_GetError());
		SDL_free(pixels);
		return;
	}

	bool ok = SDL_IOprintf(out, "P6\n%d %d\n255\n", w, h) > 0;
	for (int y = h - 1; ok && y >= 0; y--)				// GL rows are bottom-up
	{
		const uint8_t* row = pixels + (size_t) y * rowBytes;
		for (int x = 0; ok && x < w; x++)
			ok = SDL_WriteIO(out, row + x * 4, 3) == 3;
	}
	ok = SDL_CloseIO(out) && ok;
	SDL_free(pixels);

	if (ok)
		SDL_Log("SMOKE: wrote %dx%d frame #%d to %s", w, h, gSmoke.frameCounter, gSmoke.dumpPath);
	else
		SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "SMOKE: failed writing %s", gSmoke.dumpPath);
}

// Called by QD3D_DrawScene once the frame is complete, before the buffer swap.
void Smoke_OnFrameRendered(void)
{
	if (!gSmoke.active)
		return;

	if (gSmoke.dumpPath[0] && gSmoke.frameCounter == gSmoke.dumpFrame)
		DumpFrame();

	gSmoke.frameCounter++;

	// Menu screens have no exit hook of their own: unwind the whole game cleanly.
	if (gSmoke.level < 0 && gSmoke.frameCounter >= gSmoke.frames)
	{
		SDL_Log("SMOKE: screen \"%s\" rendered %d frames", gSmoke.screen, gSmoke.frameCounter);
		ExitToShell();
	}
}

bool Smoke_ShouldEndLevel(void)
{
	return gSmoke.active && gSmoke.level >= 0 && gSmoke.frameCounter >= gSmoke.frames;
}
