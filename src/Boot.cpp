// BUGDOM ENTRY POINT
// (C) 2025 Iliyas Jorio
// This file is part of Bugdom. https://github.com/jorio/bugdom

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "Pomme.h"
#include "PommeInit.h"
#include "PommeFiles.h"

#if defined(__ANDROID__)
#include "asset_extract.h"
#endif

#if defined(SDL_PLATFORM_TVOS)
#include "tvos_storage.h"
#endif

extern "C"
{
	#include "game.h"

	SDL_Window* gSDLWindow = nullptr;
	FSSpec gDataSpec;
	int gCurrentAntialiasingLevel;

#if 0 //_WIN32
	// Tell Windows graphics driver that we prefer running on a dedicated GPU if available
	__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
	__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
#endif
}

static fs::path FindGameData(const char* executablePath)
{
	fs::path dataPath;

	int attemptNum = 0;

#if defined(__ANDROID__)
	// Assets were extracted from the APK into internal storage (see ExtractAndroidAssets)
	{
		char* prefPath = SDL_GetPrefPath("Pangea Software", GAME_NAME);
		if (!prefPath)
			throw std::runtime_error("Couldn't locate Android internal storage.");
		dataPath = AndroidAssetExtractionRoot(fs::path(prefPath)) / "Data";
		SDL_free(prefPath);
		attemptNum = 99;		// no fallbacks
		goto verify;
	}
#endif

#if !(__APPLE__)
	attemptNum++;		// skip macOS special case #0
#endif

	if (!executablePath)
		attemptNum = 2;

tryAgain:
	switch (attemptNum)
	{
		case 0:			// special case for Apple app bundles
			dataPath = executablePath;
#if defined(SDL_PLATFORM_IOS)	// iOS and tvOS bundles are flat
			dataPath = dataPath.parent_path() / "Data";
#else
			dataPath = dataPath.parent_path().parent_path() / "Resources";
#endif
			break;

		case 1:
			dataPath = executablePath;
			dataPath = dataPath.parent_path() / "Data";
			break;

		case 2:
			dataPath = "Data";
			break;

		default:
			throw std::runtime_error("Couldn't find the Data folder.");
	}

#if defined(__ANDROID__)
verify:
#endif
	attemptNum++;

	dataPath = dataPath.lexically_normal();

	// Set data spec -- Lets the game know where to find its asset files
	gDataSpec = Pomme::Files::HostPathToFSSpec(dataPath / "System");

	FSSpec someDataFileSpec;
	OSErr iErr = FSMakeFSSpec(gDataSpec.vRefNum, gDataSpec.parID, ":System:gamecontrollerdb.txt", &someDataFileSpec);
	if (iErr)
	{
		goto tryAgain;
	}

	return dataPath;
}

static void Boot(int argc, char** argv)
{
	const char* executablePath = argc > 0 ? argv[0] : NULL;

	SDL_SetAppMetadata(GAME_FULL_NAME, GAME_VERSION, GAME_IDENTIFIER);
#if _DEBUG
	SDL_SetLogPriorities(SDL_LOG_PRIORITY_VERBOSE);
#else
	SDL_SetLogPriorities(SDL_LOG_PRIORITY_INFO);
#endif

	// Start our "machine"
	Pomme::Init();

	// Headless smoke-test configuration (see smoketest.h)
	Smoke_ReadEnvironment();

#if defined(__ANDROID__)
	// Copy the game's assets out of the APK (only when they changed since the last launch)
	{
		char* prefPath = SDL_GetPrefPath("Pangea Software", GAME_NAME);
		if (!prefPath)
			throw std::runtime_error("Couldn't locate Android internal storage.");
		const fs::path assetRoot = AndroidAssetExtractionRoot(fs::path(prefPath));
		SDL_free(prefPath);
		ExtractAndroidAssets(assetRoot);
	}
#endif

#if defined(SDL_PLATFORM_TVOS)
	// tvOS apps can't write to Library/Preferences. Keep prefs, saves and scores in the
	// Caches folder (which the system may purge), mirrored into NSUserDefaults.
	{
		char* cachePath = SDL_GetPrefPath("Pangea Software", GAME_NAME);
		if (!cachePath)
			throw std::runtime_error("Couldn't locate tvOS storage.");
		fs::path root(cachePath);
		SDL_free(cachePath);

		fs::path userFiles = root / PREFS_FOLDER_NAME;
		auto userFiles8 = userFiles.u8string();
		TVOSStorage_RestoreFiles((const char*) userFiles8.c_str());

		FSSpec spec = Pomme::Files::HostPathToFSSpec(userFiles);	// parID = the folder containing PREFS_FOLDER_NAME
		SetPrefsFolderLocation(spec.vRefNum, spec.parID, (const char*) userFiles8.c_str());
	}
#endif

	// Load game prefs before starting
	InitPrefs();

	// Touch is handled by the game's own overlay (TouchInput.c): don't let SDL turn
	// touches into mouse clicks (which would also kick in-game), nor the mouse or
	// pens into touches. Pens still drive the menus as a mouse.
	SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
	SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
	SDL_SetHint(SDL_HINT_PEN_TOUCH_EVENTS, "0");

#if BUGDOM_MOBILE
	// Landscape only; the game is drawn for a 4:3 to 21:9 wide screen
	SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
#if defined(SDL_PLATFORM_TVOS)
	// Let the Siri Remote's Menu button reach the game (it's our "back"/pause button)
	SDL_SetHint(SDL_HINT_TV_REMOTE_AS_JOYSTICK, "1");
#endif

#if !defined(BUGDOM_IOS_ANGLE)
retryVideo:
#endif
	// Initialize SDL video subsystem
	if (!SDL_Init(SDL_INIT_VIDEO))
	{
		throw std::runtime_error("Couldn't initialize SDL video subsystem.");
	}

	// Create window
	// The renderer is shader-based: OpenGL ES 3.0 on mobile (and in BUGDOM_USE_GLES3
	// test builds), 4.1 core on macOS (the highest Apple ships), 3.3 core elsewhere.
	// On iOS, ES 3.0 runs over ANGLE's Metal backend (see GLContextANGLE.m), which
	// creates its own EGL context on a Metal-backed window.
#if defined(BUGDOM_IOS_ANGLE)
	// (no GL attributes: ANGLE picks its own config)
#elif BUGDOM_GLES3
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
	SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
#elif defined(__APPLE__)
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#else
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
#endif
#if !defined(BUGDOM_IOS_ANGLE)
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
#endif

	gCurrentAntialiasingLevel = gGamePrefs.antialiasingLevel;
#if !defined(BUGDOM_IOS_ANGLE)
	if (gCurrentAntialiasingLevel != 0)
	{
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 1 << gCurrentAntialiasingLevel);
	}
#endif

	// Determine display
	SDL_DisplayID display = gGamePrefs.displayNumMinus1 + 1;
	if ((int) display > GetNumDisplays())
	{
		gGamePrefs.displayNumMinus1 = 0;
		display = 1;
	}

	// Determine initial window size
	int initialWidth = 640;
	int initialHeight = 480;
	GetDefaultWindowSize(display, &initialWidth, &initialHeight);
	if (gSmoke.active)
	{
		initialWidth = gSmoke.width;
		initialHeight = gSmoke.height;
	}

#if defined(BUGDOM_IOS_ANGLE)
	const SDL_WindowFlags windowFlags = SDL_WINDOW_METAL | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#elif BUGDOM_MOBILE
	const SDL_WindowFlags windowFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#else
	const SDL_WindowFlags windowFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#endif

	gSDLWindow = SDL_CreateWindow(
		GAME_FULL_NAME " " GAME_VERSION,
		initialWidth,
		initialHeight,
		windowFlags);

#if defined(BUGDOM_IOS_ANGLE)
	if (!gSDLWindow)
	{
		throw std::runtime_error("Couldn't create SDL window.");
	}
#else
	MoveToPreferredDisplay();

	if (!gSDLWindow)
	{
		if (gCurrentAntialiasingLevel != 0)
		{
			SDL_Log("Couldn't create SDL window with the requested MSAA level. Retrying without MSAA...");

			// retry without MSAA
			gGamePrefs.antialiasingLevel = 0;
			SDL_QuitSubSystem(SDL_INIT_VIDEO);
			goto retryVideo;
		}
		else
		{
			throw std::runtime_error("Couldn't create SDL window.");
		}
	}
#endif

	// Find path to game data folder
	fs::path dataPath = FindGameData(executablePath);

	// Init joystick subsystem
	{
		SDL_Init(SDL_INIT_GAMEPAD);
		auto gamecontrollerdbPath8 = (dataPath / "System" / "gamecontrollerdb.txt").u8string();
		if (-1 == SDL_AddGamepadMappingsFromFile((const char*)gamecontrollerdbPath8.c_str()))
		{
			SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, GAME_FULL_NAME, "Couldn't load gamecontrollerdb.txt!", gSDLWindow);
		}
	}
}

static void Shutdown()
{
	// Always restore the user's mouse acceleration before exiting.
	SetMacLinearMouse(false);

	Pomme::Shutdown();

	if (gSDLWindow)
	{
		SDL_DestroyWindow(gSDLWindow);
		gSDLWindow = NULL;
	}

	SDL_Quit();
}

int main(int argc, char** argv)
{
	bool success = true;
	std::string uncaught = "";

	try
	{
		Boot(argc, argv);
		GameMain();
	}
	catch (Pomme::QuitRequest&)
	{
		// no-op, the game may throw this exception to shut us down cleanly
	}
#if !(_DEBUG)
	// In release builds, catch anything that might be thrown by GameMain
	// so we can show an error dialog to the user.
	catch (std::exception& ex)		// Last-resort catch
	{
		success = false;
		uncaught = ex.what();
	}
	catch (...)						// Last-resort catch
	{
		success = false;
		uncaught = "unknown";
	}
#endif

	Shutdown();

	if (!success)
	{
		SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Uncaught exception: %s", uncaught.c_str());
		SDL_ShowSimpleMessageBox(0, GAME_FULL_NAME ": Uncaught exception", uncaught.c_str(), nullptr);
	}

	return success ? 0 : 1;
}
