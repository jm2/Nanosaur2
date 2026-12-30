// NANOSAUR 2 ENTRY POINT
// (C) 2025 Iliyas Jorio
// This file is part of Nanosaur 2. https://github.com/jorio/nanosaur2

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "Pomme.h"
#include "PommeInit.h"
#include "PommeFiles.h"

#if defined(__ANDROID__)
#include "assetextract.h"
#endif

#include <charconv>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

extern "C"
{
	#include "game.h"

	SDL_Window* gSDLWindow = nullptr;
	FSSpec gDataSpec;
	int gCurrentAntialiasingLevel;
	CommandLineOptions gCommandLine;
}

static fs::path FindGameData(const char* executablePath)
{
	fs::path dataPath;

	int attemptNum = 0;

#if defined(__ANDROID__)
	// Android assets are extracted from the APK into the app's private storage at boot
	char* prefPath = SDL_GetPrefPath("Pangea Software", "Nanosaur2");
	if (prefPath)
	{
		dataPath = AndroidAssetExtractionRoot(prefPath) / "Data";
		SDL_free(prefPath);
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
#if defined(__IOS__) || defined(__TVOS__)
			dataPath = dataPath.parent_path() / "Data";						// iOS/tvOS bundles are flat
#else
			dataPath = dataPath.parent_path().parent_path() / "Resources";	// macOS: Contents/MacOS/../Resources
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

static int ParseIntegerArgument(const char* option, int argc, char** argv, int* argumentIndex, int minimum, int maximum)
{
	if (*argumentIndex + 1 >= argc)
		throw std::invalid_argument(std::string(option) + " requires a value");

	const char* text = argv[++*argumentIndex];
	const char* textEnd = text + SDL_strlen(text);
	int value = 0;
	auto [parseEnd, error] = std::from_chars(text, textEnd, value);
	if (error != std::errc() || parseEnd != textEnd || value < minimum || value > maximum)
	{
		std::ostringstream message;
		message << "Invalid " << option << " value '" << text << "' (expected " << minimum << ".." << maximum << ")";
		throw std::invalid_argument(message.str());
	}

	return value;
}

// Parse a whole field as an integer in [minimum, maximum].
static bool ParseIntField(const std::string& field, int minimum, int maximum, int* out)
{
	int value = 0;
	auto [parseEnd, error] = std::from_chars(field.data(), field.data() + field.size(), value);
	if (field.empty() || error != std::errc() || parseEnd != field.data() + field.size() || value < minimum || value > maximum)
		return false;
	*out = value;
	return true;
}

// Parse a whole field as a number in [0, 1].
static bool ParseUnitField(const std::string& field, float* out)
{
	if (field.empty() || SDL_isspace((unsigned char) field[0]))
		return false;
	char* end = nullptr;
	double value = SDL_strtod(field.c_str(), &end);
	if (end != field.c_str() + field.size() || !(value >= 0.0 && value <= 1.0))
		return false;
	*out = (float) value;
	return true;
}

// FRAME:X:Y[:HOLD] or FRAME:CONTROL[:HOLD] (see --smoke-touch-tap below)
static bool ParseSmokeTouchTap(const char* value, SmokeTouchTap* tap)
{
	static const char* const kControls[] = {"back", "fire", "jetpack", "drop", "next", "camera", "pause", "stick"};
	constexpr int kMaxFrame = 100000;		// as --smoke-test-frames; FRAME + HOLD can't overflow

	std::vector<std::string> fields;
	std::string text(value);
	for (size_t start = 0; ; )
	{
		size_t colon = text.find(':', start);
		fields.push_back(text.substr(start, colon == std::string::npos ? std::string::npos : colon - start));
		if (colon == std::string::npos)
			break;
		start = colon + 1;
	}

	*tap = {};
	tap->holdFrames = 2;
	if (fields.size() < 2 || !ParseIntField(fields[0], 1, kMaxFrame, &tap->frame))
		return false;

	bool isControl = false;
	for (const char* control : kControls)
		isControl |= fields[1] == control;

	size_t holdField;
	if (isControl)
	{
		SDL_strlcpy(tap->target, fields[1].c_str(), sizeof(tap->target));
		holdField = 2;
	}
	else
	{
		if (fields.size() < 3 || !ParseUnitField(fields[1], &tap->x) || !ParseUnitField(fields[2], &tap->y))
			return false;
		holdField = 3;
	}

	if (fields.size() > holdField + 1)
		return false;
	if (fields.size() == holdField + 1 && !ParseIntField(fields[holdField], 1, kMaxFrame, &tap->holdFrames))
		return false;
	return true;
}

static void ParseCommandLine(int argc, char** argv)
{
	SDL_memset(&gCommandLine, 0, sizeof(gCommandLine));
	gCommandLine.vsyncOverride = -2;

	for (int i = 1; i < argc; i++)
	{
		std::string argument = argv[i];

		if (argument == "--level")
			gCommandLine.bootToLevel = ParseIntegerArgument("--level", argc, argv, &i, 1, LEVEL_NUM_ADVENTURE3 + 1);
		else if (argument == "--smoke-test-frames")
			gCommandLine.smokeTestFrames = ParseIntegerArgument("--smoke-test-frames", argc, argv, &i, 1, 100000);
		else if (argument == "--smoke-screenshot")
		{
			if (i + 1 >= argc)
				throw std::invalid_argument("--smoke-screenshot requires a path");
			SDL_strlcpy(gCommandLine.smokeScreenshotPath, argv[++i], sizeof(gCommandLine.smokeScreenshotPath));
		}
		else if (argument == "--smoke-touch-preview")
		{
			if (i + 1 >= argc)
				throw std::invalid_argument("--smoke-touch-preview requires fixed, floating or menu");
			std::string mode = argv[++i];
			if (mode != "fixed" && mode != "floating" && mode != "menu")
				throw std::invalid_argument("--smoke-touch-preview requires fixed, floating or menu");
			SDL_strlcpy(gCommandLine.smokeTouchPreview, mode.c_str(), sizeof(gCommandLine.smokeTouchPreview));
		}
		else if (argument == "--smoke-touch-tap")
		{
			// FRAME:X:Y[:HOLD], with X and Y in 0..1 (fractions of the window size),
			// or FRAME:CONTROL[:HOLD] to tap the center of an on-screen control as laid
			// out at that moment (back, fire, jetpack, drop, next, camera, pause, or
			// stick: a full push right on the fixed stick). HOLD is the number of frames
			// the finger stays down (default 2). With --level, FRAME counts from the
			// first frame of flight.
			if (i + 1 >= argc)
				throw std::invalid_argument("--smoke-touch-tap requires FRAME:X:Y[:HOLD] or FRAME:CONTROL[:HOLD]");
			if (gCommandLine.numSmokeTouchTaps >= MAX_SMOKE_TOUCH_TAPS)
				throw std::invalid_argument("too many --smoke-touch-tap options");

			SmokeTouchTap tap;
			const char* value = argv[++i];
			if (!ParseSmokeTouchTap(value, &tap))
			{
				throw std::invalid_argument(std::string("Invalid --smoke-touch-tap value '") + value + "' (expected FRAME:X:Y[:HOLD] or FRAME:CONTROL[:HOLD])");
			}
			gCommandLine.smokeTouchTaps[gCommandLine.numSmokeTouchTaps++] = tap;
		}
		else if (argument == "--no-vsync")
			gCommandLine.vsyncOverride = 0;
		else if (argument == "--vsync")
			gCommandLine.vsyncOverride = 1;
		else if (argument == "--stats")
			gDebugMode = 1;
	}

	if (gCommandLine.smokeScreenshotPath[0] && !gCommandLine.smokeTestFrames)
		throw std::invalid_argument("--smoke-screenshot requires --smoke-test-frames");

	if ((gCommandLine.smokeTouchPreview[0] || gCommandLine.numSmokeTouchTaps) && !gCommandLine.smokeTestFrames)
		throw std::invalid_argument("--smoke-touch-preview and --smoke-touch-tap require --smoke-test-frames");
}

static void SetGLAttributes(void)
{
#if defined(__ANDROID__) || defined(__IOS__) || defined(__TVOS__) || defined(N2_USE_GLES3)
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
	SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);		// mobile GPUs default to 16 bits: too little for the game's long view distance
#elif defined(__APPLE__)
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
#else
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
#endif

	if (gCurrentAntialiasingLevel != 0)
	{
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 1 << gCurrentAntialiasingLevel);
	}
	else
	{
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);
	}
}

static void Boot(int argc, char** argv)
{
	SDL_SetAppMetadata(GAME_FULL_NAME, GAME_VERSION, GAME_IDENTIFIER);
#if _DEBUG
	SDL_SetLogPriorities(SDL_LOG_PRIORITY_VERBOSE);
#else
	SDL_SetLogPriorities(SDL_LOG_PRIORITY_INFO);
#endif

	ParseCommandLine(argc, argv);

	// Start our "machine"
	Pomme::Init();

#if defined(__ANDROID__)
	// Unpack the APK's assets into private storage (only when they changed)
	{
		char* prefPath = SDL_GetPrefPath("Pangea Software", "Nanosaur2");
		if (!prefPath)
			throw std::runtime_error("Couldn't locate Android asset storage.");
		fs::path assetRoot = AndroidAssetExtractionRoot(prefPath);
		SDL_free(prefPath);
		ExtractAndroidAssets(assetRoot);
	}
#endif

	// Find path to game data folder
	const char* executablePath = argc > 0 ? argv[0] : NULL;
	fs::path dataPath = FindGameData(executablePath);

	// Load game prefs before starting
	LoadPrefs();

	// Keep touch and mouse/pen input streams strictly separated so desktop
	// mice, pens and trackpads never spuriously show or hide the touch overlay,
	// and touches don't move the mouse-driven menu cursor.
	SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
	SDL_SetHint(SDL_HINT_PEN_TOUCH_EVENTS, "0");
	SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");

#if defined(__ANDROID__) || defined(__IOS__) || defined(__TVOS__)
	SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
#if defined(__TVOS__)
	SDL_SetHint(SDL_HINT_TV_REMOTE_AS_JOYSTICK, "1");
#endif

#if !defined(N2_IOS_ANGLE)
retryVideo:
#endif
	// Initialize SDL video subsystem
	if (!SDL_Init(SDL_INIT_VIDEO))
	{
		throw std::runtime_error("Couldn't initialize SDL video subsystem.");
	}

	gCurrentAntialiasingLevel = gGamePrefs.antialiasingLevel;

	// Create window
#if defined(N2_IOS_ANGLE)
	// ANGLE renders OpenGL ES 3.0 through Metal into the window's CAMetalLayer
	gSDLWindow = SDL_CreateWindow(
		GAME_FULL_NAME, 640, 480,
		SDL_WINDOW_METAL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_FULLSCREEN);

	if (!gSDLWindow)
		throw std::runtime_error("Couldn't create SDL window.");
#else
	SetGLAttributes();

	SDL_WindowFlags windowFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#if defined(__ANDROID__) || defined(__IOS__) || defined(__TVOS__)
	windowFlags |= SDL_WINDOW_FULLSCREEN;
#endif

	gSDLWindow = SDL_CreateWindow(GAME_FULL_NAME " (" GAME_VERSION ")", 640, 480, windowFlags);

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
			throw std::runtime_error(std::string("Couldn't create SDL window: ") + SDL_GetError());
		}
	}
#endif

	// Init gamepad subsystem
	SDL_Init(SDL_INIT_GAMEPAD);
	auto gamecontrollerdbPath8 = (dataPath / "System" / "gamecontrollerdb.txt").u8string();
	if (-1 == SDL_AddGamepadMappingsFromFile((const char*)gamecontrollerdbPath8.c_str()))
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, GAME_FULL_NAME, "Couldn't load gamecontrollerdb.txt!", gSDLWindow);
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
	catch (std::invalid_argument& ex)	// bad command line
	{
		success = false;
		uncaught = ex.what();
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
		if (!gCommandLine.smokeTestFrames)
			SDL_ShowSimpleMessageBox(0, GAME_FULL_NAME, uncaught.c_str(), nullptr);
	}

	return success ? 0 : 1;
}
