// SDL INPUT
// (C) 2022 Iliyas Jorio
// This file is part of Nanosaur 2. https://github.com/jorio/Nanosaur2

#include "game.h"

/***************/
/* CONSTANTS   */
/***************/

#define MAX_LOCAL_PLAYERS MAX_PLAYERS
#define gNumLocalPlayers gNumPlayers
#define REQUIRE_LOCK_MAPPING 0
#define MOUSE_SMOOTHING 0	// WARNING: Mouse smoothing untested in Nanosaur 2.

#define kJoystickDeadZone				(33 * 32767 / 100)
#define kJoystickDeadZone_UI			(66 * 32767 / 100)
#define kJoystickDeadZoneFrac			(kJoystickDeadZone / 32767.0f)
#define kJoystickDeadZoneFracSquared	(kJoystickDeadZoneFrac * kJoystickDeadZoneFrac)

#if MOUSE_SMOOTHING
static const int kMouseSmoothingAccumulatorWindowNanoseconds = 10 * 1e6;	// 10 ms
#define DELTA_MOUSE_MAX_SNAPSHOTS 64
#endif

/**********************/
/*     PROTOTYPES     */
/**********************/

typedef uint8_t KeyState;

typedef struct Gamepad
{
	bool			open;
	bool			fallbackToKeyboard;
	bool			hasRumble;
	SDL_Gamepad*	sdlGamepad;
	KeyState		needStates[NUM_CONTROL_NEEDS];
	float			needAnalog[NUM_CONTROL_NEEDS];
	OGLVector2D		analogSteering;
} Gamepad;

Boolean				gUserPrefersGamepad = false;

static Boolean		gGamepadPlayerMappingLocked = false;
Gamepad				gGamepads[MAX_LOCAL_PLAYERS];

static KeyState		gKeyboardStates[SDL_SCANCODE_COUNT];
static KeyState		gMouseButtonStates[NUM_SUPPORTED_MOUSE_BUTTONS];
static KeyState		gNeedStates[NUM_CONTROL_NEEDS];
static int			gLastGamepadForNeedAnyP[NUM_CONTROL_NEEDS];

Boolean				gMouseMotionNow = false;
char				gTextInput[64];

#if MOUSE_SMOOTHING
static struct MouseSmoothingState
{
	bool initialized;
	struct
	{
		uint64_t timestamp;
		float dx;
		float dy;
	} snapshots[DELTA_MOUSE_MAX_SNAPSHOTS];
	int ringStart;
	int ringLength;
	float dxAccu;
	float dyAccu;
} gMouseSmoothing = {0};

static void MouseSmoothing_ResetState(void);
static void MouseSmoothing_StartFrame(void);
static void MouseSmoothing_OnMouseMotion(const SDL_MouseMotionEvent* motion);
#endif

static void OnJoystickRemoved(SDL_JoystickID which);
static SDL_Gamepad* TryOpenGamepadFromJoystick(SDL_JoystickID joystickID);
static SDL_Gamepad* TryOpenAnyUnusedGamepad(bool showMessage);
static void TryFillUpVacantGamepadSlots(void);
static int GetGamepadSlotFromJoystick(SDL_JoystickID joystickID);
static inline void UpdateKeyState(KeyState* state, bool downNow);

// On-screen touch controls (direct touchscreens only). Hidden at boot on every
// platform, shown by a touch, and dismissed by any other input device.
static TouchControllerState	gTouchState;
static TouchLayout			gTouchLayout;
static bool					gTouchLayoutValid = false;
static float				gTouchLayoutLastW = 0;
static float				gTouchLayoutLastH = 0;
static TouchSafeInsets		gTouchLayoutLastInsets = {0};
static TouchContext			gTouchLayoutLastContext = kTouchContext_Menu;
static TouchConfig			gTouchLayoutLastConfig = {0};
static bool					gTouchLayoutLastShowBack = false;
static float				gTouchLayoutLastTopReserve = 0;
static KeyState				gTouchNeedStates[NUM_CONTROL_NEEDS];
static float				gTouchNeedAnalog[NUM_CONTROL_NEEDS];
static bool					gBackgroundPausePending = false;
static int					gIgnoreMouseMotionFrames = 0;	// pointer warps after a grab change aren't the player switching to the mouse

#pragma mark - Touch controls

static const char* GetSmokeTouchPreviewMode(void)
{
	return gCommandLine.smokeTouchPreview[0] ? gCommandLine.smokeTouchPreview : NULL;
}

static TouchConfig GetCurrentTouchConfig(void)
{
	TouchConfig cfg =
	{
		.overlayMode	= gGamePrefs.touchOverlayMode,
		.stickLayout	= gGamePrefs.touchStickLayout,
		.opacity		= gGamePrefs.touchOpacity,
		.scale			= gGamePrefs.touchScale,
	};

	// Screenshot previews never touch the saved prefs
	const char* preview = GetSmokeTouchPreviewMode();
	if (preview)
	{
		cfg.overlayMode = kTouchOverlayMode_Auto;
		cfg.stickLayout = SDL_strcmp(preview, "floating") == 0 ? kTouchStick_Floating : kTouchStick_Fixed;
	}

	return cfg;
}

static TouchContext GetCurrentTouchContext(void)
{
	const char* preview = GetSmokeTouchPreviewMode();
	if (preview && SDL_strcmp(preview, "menu") == 0)
		return kTouchContext_Menu;

	if (gIsInGame && !gGamePaused && GetCurrentMenu() == 0 && gNumPlayers == 1)
		return kTouchContext_Flight;

	return kTouchContext_Menu;
}

static TouchSafeInsets GetTouchSafeInsets(void)
{
	TouchSafeInsets insets = {0};
	if (!gSDLWindow)
		return insets;

	int winW = 0, winH = 0;
	SDL_Rect safe = {0};
	if (SDL_GetWindowSize(gSDLWindow, &winW, &winH) && winW > 0 && winH > 0
		&& SDL_GetWindowSafeArea(gSDLWindow, &safe) && safe.w > 0 && safe.h > 0)
	{
		insets.left		= (float) safe.x / winW;
		insets.top		= (float) safe.y / winH;
		insets.right	= (float) (winW - (safe.x + safe.w)) / winW;
		insets.bottom	= (float) (winH - (safe.y + safe.h)) / winH;
	}
	return insets;
}

// Same logical space as the HUD (see Get2DLogicalRect): 640x480, widened or
// heightened to the window's aspect ratio.
static void GetTouchLogicalSize(float* outW, float* outH)
{
	int w = 640, h = 480;
	if (gSDLWindow)
		SDL_GetWindowSizeInPixels(gSDLWindow, &w, &h);
	if (w <= 0 || h <= 0)
	{
		w = 640;
		h = 480;
	}

	float aspect = (float) w / (float) h;
	if (aspect >= 640.0f / 480.0f)
	{
		*outW = 480.0f * aspect;
		*outH = 480.0f;
	}
	else
	{
		*outW = 640.0f;
		*outH = 640.0f / aspect;
	}
}

static void RefreshTouchLayout(void)
{
	float lw, lh;
	GetTouchLogicalSize(&lw, &lh);

	TouchSafeInsets insets = GetTouchSafeInsets();
	TouchContext context = GetCurrentTouchContext();
	TouchConfig cfg = GetCurrentTouchConfig();
	bool showBack = context == kTouchContext_Menu && IsMenuBackAvailable();

	// The pause menu keeps the HUD's health gauges on screen: put Back under them
	float menuTopReserve = gIsInGame ? 50.0f : 0.0f;

	if (gTouchLayoutValid
		&& lw == gTouchLayoutLastW
		&& lh == gTouchLayoutLastH
		&& 0 == SDL_memcmp(&insets, &gTouchLayoutLastInsets, sizeof(insets))
		&& context == gTouchLayoutLastContext
		&& 0 == SDL_memcmp(&cfg, &gTouchLayoutLastConfig, sizeof(cfg))
		&& showBack == gTouchLayoutLastShowBack
		&& menuTopReserve == gTouchLayoutLastTopReserve)
	{
		return;
	}

	TouchControls_ComputeLayout(lw, lh, &insets, context, &cfg, showBack, menuTopReserve, &gTouchLayout);
	gTouchLayoutLastW = lw;
	gTouchLayoutLastH = lh;
	gTouchLayoutLastInsets = insets;
	gTouchLayoutLastContext = context;
	gTouchLayoutLastConfig = cfg;
	gTouchLayoutLastShowBack = showBack;
	gTouchLayoutLastTopReserve = menuTopReserve;
	gTouchLayoutValid = true;
}

static void ApplySmokeTouchPreviewIfRequested(void)
{
	if (GetSmokeTouchPreviewMode())
	{
		gTouchState.visible = true;
		gUserPrefersGamepad = false;
	}
}

Boolean IsTouchControlsVisible(void)
{
#if defined(__TVOS__)
	return false;
#else
	if (gGamePrefs.touchOverlayMode == kTouchOverlayMode_Off
		&& GetCurrentTouchContext() != kTouchContext_Menu
		&& !GetSmokeTouchPreviewMode())
	{
		return false;
	}
	return gTouchState.visible && !gUserPrefersGamepad;
#endif
}

Boolean HasDirectTouchscreen(void)
{
#if defined(__TVOS__)
	return false;
#elif defined(__ANDROID__) || defined(__IOS__)
	return true;
#else
	if (gTouchState.visible)
		return true;

	bool found = false;
	int numDevices = 0;
	SDL_TouchID* devices = SDL_GetTouchDevices(&numDevices);
	if (devices)
	{
		for (int i = 0; i < numDevices && !found; i++)
		{
			found = TouchControls_IsDirectTouchDeviceAllowed(devices[i], SDL_GetTouchDeviceType(devices[i]),
															SDL_GetTouchDeviceName(devices[i]));
		}
		SDL_free(devices);
	}
	return found;
#endif
}

Boolean IsTouchFlightHUD(void)
{
	return gNumPlayers == 1
		&& IsTouchControlsVisible()
		&& GetCurrentTouchContext() == kTouchContext_Flight;
}

static bool IsTouchPointerActive(void)
{
	return IsTouchControlsVisible()
		&& gTouchLayoutValid
		&& gTouchLayout.context == kTouchContext_Menu
		&& gTouchState.output.pointerActive;
}

void HideTouchControls(void)
{
	TouchControls_Hide(&gTouchState);
	SDL_memset(gTouchNeedAnalog, 0, sizeof(gTouchNeedAnalog));
}

static void DeactivateTouchControls(bool prefersGamepad)
{
	if (gTouchState.visible)
		HideTouchControls();
	gUserPrefersGamepad = prefersGamepad;
}

Boolean ConsumePendingBackgroundPause(void)
{
	if (!gBackgroundPausePending)
		return false;
	gBackgroundPausePending = false;
	return true;
}

static bool SDLCALL HandleAppLifecycleEvent(void* userdata, SDL_Event* event)
{
	(void) userdata;

	switch (event->type)
	{
		case SDL_EVENT_TERMINATING:
			// Mobile OSes may kill a backgrounded app without warning, so this is only a fallback
			SavePrefs();
			break;

		case SDL_EVENT_WILL_ENTER_BACKGROUND:
			OGL_OnAppWillEnterBackground();
			SavePrefs();
			TouchControls_ClearFingers(&gTouchState);
			if (gIsInGame && !gGamePaused)
			{
				// Come back to the pause menu instead of mid-dogfight. This also gives
				// players with the flight controls turned off a way to reach it.
				gBackgroundPausePending = true;
			}
			break;

		case SDL_EVENT_DID_ENTER_BACKGROUND:
			OGL_OnAppWillEnterBackground();
			TouchControls_ClearFingers(&gTouchState);
			break;

		case SDL_EVENT_DID_ENTER_FOREGROUND:
			OGL_OnAppDidEnterForeground();
			break;

		default:
			break;
	}

	return true;
}

void InstallInputEventWatch(void)
{
	// Remove-then-add is idempotent and survives an SDL_Quit/SDL_Init cycle
	// (Android can reuse the process and run main() again).
	SDL_RemoveEventWatch(HandleAppLifecycleEvent, NULL);
	if (!SDL_AddEventWatch(HandleAppLifecycleEvent, NULL))
		SDL_Log("Could not install the app lifecycle event watch: %s", SDL_GetError());
}

// Smoke tests can't create a touchscreen, so scripted taps go straight to the
// touch state machine, as if from a direct touchscreen.
static const SDL_TouchID kSmokeTouchID = 0x5A0E;
static int gSmokeInputFrame = 0;

static bool IsSmokeTouchTapHeld(const SmokeTouchTap* tap)
{
	return gSmokeInputFrame >= tap->frame && gSmokeInputFrame < tap->frame + tap->holdFrames;
}

// Where a named control sits in the current layout, in normalized window coordinates
// (the layout is centered on the screen: see NormToLogical in TouchControls.c).
static bool ResolveSmokeTouchTarget(const char* name, float* x, float* y)
{
	if (!gTouchLayoutValid || gTouchLayout.logicalWidth <= 0 || gTouchLayout.logicalHeight <= 0)
		return false;

	if (SDL_strcmp(name, "stick") == 0)
	{
		if (!gTouchLayout.stick.enabled)
			return false;
		*x = 0.5f + (gTouchLayout.stick.restX + gTouchLayout.stick.inputTravel) / gTouchLayout.logicalWidth;
		*y = 0.5f + gTouchLayout.stick.restY / gTouchLayout.logicalHeight;
		return true;
	}

	static const struct { const char* name; TouchControlId control; } kControls[] =
	{
		{"back", kTouchControl_Back},
		{"fire", kTouchControl_Fire},
		{"jetpack", kTouchControl_Jetpack},
		{"drop", kTouchControl_Drop},
		{"next", kTouchControl_NextWeapon},
		{"camera", kTouchControl_Camera},
		{"pause", kTouchControl_Pause},
	};

	for (size_t i = 0; i < SDL_arraysize(kControls); i++)
	{
		if (SDL_strcmp(name, kControls[i].name) != 0)
			continue;
		for (int b = 0; b < gTouchLayout.numButtons; b++)
		{
			if (gTouchLayout.buttons[b].control == kControls[i].control)
			{
				*x = 0.5f + gTouchLayout.buttons[b].cx / gTouchLayout.logicalWidth;
				*y = 0.5f + gTouchLayout.buttons[b].cy / gTouchLayout.logicalHeight;
				return true;
			}
		}
	}
	return false;
}

static void InjectSmokeTouchTaps(void)
{
	if (gCommandLine.numSmokeTouchTaps == 0)
		return;

	// With --level, count from the first frame of flight: how long the level
	// intro takes in frames depends on the machine.
	if (gCommandLine.bootToLevel && !gIsInGame)
		return;

	int inputFrame = ++gSmokeInputFrame;
	TouchConfig cfg = GetCurrentTouchConfig();

	for (int i = 0; i < gCommandLine.numSmokeTouchTaps; i++)
	{
		const SmokeTouchTap* tap = &gCommandLine.smokeTouchTaps[i];
		SDL_FingerID fingerID = (SDL_FingerID) (i + 1);

		if (tap->frame == inputFrame)
		{
			float x = tap->x;
			float y = tap->y;
			if (tap->target[0] && !ResolveSmokeTouchTarget(tap->target, &x, &y))
			{
				// Fail loudly: a scripted tap that silently misses would make the test meaningless.
				DoFatalAlert("Smoke touch tap at input frame %d: no '%s' control on screen", inputFrame, tap->target);
			}

			SDL_Log("Smoke touch tap at input frame %d: %s%s%.3f, %.3f (%s context, overlay %s)", inputFrame,
				   tap->target, tap->target[0] ? " at " : "", x, y,
				   gTouchLayoutValid && gTouchLayout.context == kTouchContext_Flight ? "flight" : "menu",
				   gTouchState.visible ? "visible" : "hidden");
			TouchControls_HandleFingerDown(&gTouchState, &cfg, gTouchLayoutValid ? &gTouchLayout : NULL,
										   kSmokeTouchID, SDL_TOUCH_DEVICE_DIRECT, "smoke test",
										   fingerID, x, y);
			gUserPrefersGamepad = false;
		}
		else if (tap->frame + tap->holdFrames == inputFrame)
		{
			TouchControls_HandleFingerUp(&gTouchState, kSmokeTouchID, fingerID);
		}
	}
}

static void PruneGhostTouchFingers(void)
{
#if !defined(__TVOS__)
	if (!gTouchState.visible)
		return;

	bool anyActive = false;
	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
		anyActive |= gTouchState.fingers[i].active;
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

	// Scripted smoke-test fingers aren't known to SDL
	for (int i = 0; i < gCommandLine.numSmokeTouchTaps && numLiveFingers < (int) SDL_arraysize(liveFingers); i++)
	{
		if (IsSmokeTouchTapHeld(&gCommandLine.smokeTouchTaps[i]))
		{
			liveFingers[numLiveFingers].touchId = kSmokeTouchID;
			liveFingers[numLiveFingers].fingerId = (SDL_FingerID) (i + 1);
			numLiveFingers++;
		}
	}

	// ~10 frames of grace for OS gestures and dropped events
	TouchControls_PruneMissingFingers(&gTouchState, liveFingers, numLiveFingers, 10);
#endif
}

static void SetTouchNeed(bool* active, float* analog, int need, float value)
{
	if (value <= 0.0f)
		return;
	if (value > 1.0f)
		value = 1.0f;
	active[need] = true;
	analog[need] = value;
}

static void UpdateTouchInputNeeds(void)
{
	const TouchOutputState* out = &gTouchState.output;

	bool active[NUM_CONTROL_NEEDS] = {0};
	float analog[NUM_CONTROL_NEEDS] = {0};

	if (IsTouchControlsVisible() && gTouchLayoutValid)
	{
		if (gTouchLayout.context == kTouchContext_Flight)
		{
			SetTouchNeed(active, analog, kNeed_YawLeft,		-out->yaw);
			SetTouchNeed(active, analog, kNeed_YawRight,	out->yaw);
			SetTouchNeed(active, analog, kNeed_PitchUp,		-out->pitch);
			SetTouchNeed(active, analog, kNeed_PitchDown,	out->pitch);
			SetTouchNeed(active, analog, kNeed_Fire,		out->fire);
			SetTouchNeed(active, analog, kNeed_Jetpack,		out->jetpack);
			SetTouchNeed(active, analog, kNeed_Drop,		out->drop);
			SetTouchNeed(active, analog, kNeed_NextWeapon,	out->nextWeapon);
			SetTouchNeed(active, analog, kNeed_CameraMode,	out->camera);
			SetTouchNeed(active, analog, kNeed_UIPause,		out->pause);
		}
		else
		{
			SetTouchNeed(active, analog, kNeed_UIBack,		out->uiBack);
		}
	}

	for (int i = 0; i < NUM_CONTROL_NEEDS; i++)
	{
		UpdateKeyState(&gTouchNeedStates[i], active[i]);
		// After InvalidateAllInputs, a need stays ignored until its finger lifts:
		// its analog value too, or a held stick would keep steering
		gTouchNeedAnalog[i] = (gTouchNeedStates[i] & KEYSTATE_ACTIVE_BIT) ? analog[i] : 0.0f;
	}
}

// Combine two key states for the same need (e.g. keyboard and touch).
static int MergeKeyStates(int a, int b)
{
	bool aOn = a & KEYSTATE_ACTIVE_BIT;
	bool bOn = b & KEYSTATE_ACTIVE_BIT;

	if (aOn && bOn)
		return (a == KEYSTATE_HELD || b == KEYSTATE_HELD) ? KEYSTATE_HELD : KEYSTATE_DOWN;
	if (aOn)
		return a;
	if (bOn)
		return b;
	return a != KEYSTATE_OFF ? a : b;
}

static void HandleTouchEvent(const SDL_Event* event)
{
#if defined(__TVOS__)
	(void) event;
#else
	const SDL_TouchFingerEvent* tf = &event->tfinger;
	SDL_TouchID tid = tf->touchID;

	switch (event->type)
	{
		case SDL_EVENT_FINGER_DOWN:
		{
			SDL_TouchDeviceType dtype = SDL_GetTouchDeviceType(tid);
			const char* dname = SDL_GetTouchDeviceName(tid);
			TouchConfig cfg = GetCurrentTouchConfig();
			bool wasVisible = gTouchState.visible;

			if (TouchControls_HandleFingerDown(&gTouchState, &cfg, gTouchLayoutValid ? &gTouchLayout : NULL,
											   tid, dtype, dname, tf->fingerID, tf->x, tf->y))
			{
				gUserPrefersGamepad = false;
				if (!wasVisible)
					SDL_Log("Touch controls shown: touchID=%llu type=%d name='%s'", (unsigned long long) tid, (int) dtype, dname ? dname : "");
			}
			else
			{
				static SDL_TouchID sLastRejectedTouchID = 0;
				if (tid != sLastRejectedTouchID)
				{
					sLastRejectedTouchID = tid;
					SDL_Log("Touch ignored: touchID=%llu type=%d name='%s' mode=%u", (unsigned long long) tid, (int) dtype, dname ? dname : "", (unsigned) cfg.overlayMode);
				}
			}
			break;
		}

		case SDL_EVENT_FINGER_MOTION:
			TouchControls_HandleFingerMotion(&gTouchState, gTouchLayoutValid ? &gTouchLayout : NULL,
											 tid, SDL_GetTouchDeviceType(tid), SDL_GetTouchDeviceName(tid),
											 tf->fingerID, tf->x, tf->y);
			break;

		case SDL_EVENT_FINGER_UP:
		case SDL_EVENT_FINGER_CANCELED:
			TouchControls_HandleFingerUp(&gTouchState, tid, tf->fingerID);
			break;
	}
#endif
}

static void DrawTouchQuad(int group, int type, float cx, float cy, float size)
{
	MOMaterialObject* mo = gSpriteGroupList[group][type].materialObject;
	MO_DrawMaterial(mo);

	float h = size * 0.5f;
	glBegin(GL_QUADS);
	glTexCoord2f(0,0);	glVertex2f(cx - h, cy - h);
	glTexCoord2f(1,0);	glVertex2f(cx + h, cy - h);
	glTexCoord2f(1,1);	glVertex2f(cx + h, cy + h);
	glTexCoord2f(0,1);	glVertex2f(cx - h, cy + h);
	glEnd();
}

static void DrawTouchButton(const TouchButtonSpec* btn, bool pressed, float alpha)
{
	float size = btn->diameter * (pressed ? 0.92f : 1.0f);

	int orbGroup = SPRITE_GROUP_TOUCH;
	int orbType;

	switch (btn->control)
	{
		case kTouchControl_Fire:
		{
			// The fire button shows the selected weapon, like the HUD's weapon frame
			int weapon = gPlayerInfo[0].currentWeapon;
			if (weapon != WEAPON_TYPE_NONE)
			{
				orbGroup = SPRITE_GROUP_INFOBAR;
				orbType = INFOBAR_SObjType_Blaster + weapon;
			}
			else
			{
				orbType = TOUCH_SObjType_Fire;
			}
			break;
		}
		case kTouchControl_Jetpack:		orbType = TOUCH_SObjType_Jetpack;		break;
		case kTouchControl_Drop:		orbType = TOUCH_SObjType_Drop;			break;
		case kTouchControl_NextWeapon:	orbType = TOUCH_SObjType_NextWeapon;	break;
		case kTouchControl_Camera:		orbType = TOUCH_SObjType_Camera;		break;
		case kTouchControl_Pause:		orbType = TOUCH_SObjType_Pause;			break;
		case kTouchControl_Back:		orbType = TOUCH_SObjType_Back;			break;
		default:
			return;
	}

	gGlobalTransparency = alpha;
	gGlobalColorFilter = pressed ? (OGLColorRGB){1.15f, 1.15f, 1.15f} : (OGLColorRGB){0.95f, 0.95f, 0.95f};

	DrawTouchQuad(SPRITE_GROUP_TOUCH, TOUCH_SObjType_Ring, btn->cx, btn->cy, size);
	DrawTouchQuad(orbGroup, orbType, btn->cx, btn->cy, size * 0.74f);
}

void DrawTouchControls(void)
{
	// Shutter glasses would need both eye buffers (that mode isn't offered anyway)
	if (!IsTouchControlsVisible() || IsStereoShutter())
		return;

	if (gSpriteGroupList[SPRITE_GROUP_TOUCH] == NULL)
		return;

	RefreshTouchLayout();

	if (gTouchLayout.numButtons == 0 && !gTouchLayout.stick.enabled)
		return;

	OGL_PushState();

	glViewport(0, 0, gGameWindowWidth, gGameWindowHeight);

	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	glOrtho(-gTouchLayout.logicalWidth * 0.5f, gTouchLayout.logicalWidth * 0.5f,
			gTouchLayout.logicalHeight * 0.5f, -gTouchLayout.logicalHeight * 0.5f, 0, 1);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();

	OGL_DisableLighting();
	OGL_DisableCullFace();
	glDisable(GL_DEPTH_TEST);
	gGlobalMaterialFlags = BG3D_MATERIALFLAG_CLAMP_U | BG3D_MATERIALFLAG_CLAMP_V | BG3D_MATERIALFLAG_ALWAYSBLEND;

	const uint8_t opacity = gGamePrefs.touchOpacity;

			/* FLIGHT STICK */

	if (gTouchLayout.stick.enabled)
	{
		const TouchStickSpec* st = &gTouchLayout.stick;
		bool active = gTouchState.stickFingerActive;
		float baseX = (st->floating && active) ? gTouchState.stickAnchorX : st->restX;
		float baseY = (st->floating && active) ? gTouchState.stickAnchorY : st->restY;

		float alpha = TouchControls_GetOpacityAlpha(opacity, active);
		if (st->floating && !active)
			alpha *= 0.55f;											// a floating stick at rest is only a hint

		gGlobalTransparency = alpha;
		gGlobalColorFilter = (OGLColorRGB){1, 1, 1};
		DrawTouchQuad(SPRITE_GROUP_TOUCH, TOUCH_SObjType_StickBase, baseX, baseY, st->ringDiameter);
		DrawTouchQuad(SPRITE_GROUP_TOUCH, TOUCH_SObjType_StickNub,
					  baseX + gTouchState.stickX * st->maxTravel,
					  baseY + gTouchState.stickY * st->maxTravel,
					  st->nubDiameter * (active ? 0.94f : 1.0f));
	}

			/* BUTTONS */

	for (int i = 0; i < gTouchLayout.numButtons; i++)
	{
		const TouchButtonSpec* btn = &gTouchLayout.buttons[i];
		bool pressed = btn->control > kTouchControl_None && btn->control < NUM_TOUCH_CONTROLS
					   && gTouchState.controlPressed[btn->control];
		DrawTouchButton(btn, pressed, TouchControls_GetOpacityAlpha(opacity, pressed));
	}

	gGlobalColorFilter = (OGLColorRGB){1, 1, 1};
	gGlobalTransparency = 1.0f;
	gGlobalMaterialFlags = 0;
	OGL_PopState();
}

#pragma mark -
/**********************/

void InitInput(void)
{
	for (int i = 0; i < NUM_CONTROL_NEEDS; i++)
		gLastGamepadForNeedAnyP[i] = -1;

	// Android may run main() again in the same process: start from a clean slate
	TouchControls_Reset(&gTouchState);
	gTouchLayoutValid = false;
	gBackgroundPausePending = false;
	SDL_memset(gTouchNeedAnalog, 0, sizeof(gTouchNeedAnalog));
	SDL_memset(gTouchNeedStates, KEYSTATE_OFF, sizeof(gTouchNeedStates));

	InstallInputEventWatch();

	TryFillUpVacantGamepadSlots();
}

static inline void UpdateKeyState(KeyState* state, bool downNow)
{
	switch (*state)	// look at prev state
	{
		case KEYSTATE_HELD:
		case KEYSTATE_DOWN:
			*state = downNow ? KEYSTATE_HELD : KEYSTATE_UP;
			break;

		case KEYSTATE_OFF:
		case KEYSTATE_UP:
		default:
			*state = downNow ? KEYSTATE_DOWN : KEYSTATE_OFF;
			break;

		case KEYSTATE_IGNOREHELD:
			*state = downNow ? KEYSTATE_IGNOREHELD : KEYSTATE_OFF;
			break;
	}
}

void InvalidateNeedState(int need)
{
	gNeedStates[need] = KEYSTATE_IGNOREHELD;
	gTouchNeedStates[need] = KEYSTATE_IGNOREHELD;
}

void InvalidateAllInputs(void)
{
	_Static_assert(1 == sizeof(KeyState), "sizeof(KeyState) has changed -- Rewrite this function without SDL_memset()!");

	SDL_memset(gNeedStates, KEYSTATE_IGNOREHELD, NUM_CONTROL_NEEDS);
	SDL_memset(gTouchNeedStates, KEYSTATE_IGNOREHELD, NUM_CONTROL_NEEDS);
	SDL_memset(gTouchNeedAnalog, 0, sizeof(gTouchNeedAnalog));
	SDL_memset(gKeyboardStates, KEYSTATE_IGNOREHELD, SDL_SCANCODE_COUNT);
	SDL_memset(gMouseButtonStates, KEYSTATE_IGNOREHELD, NUM_SUPPORTED_MOUSE_BUTTONS);

	for (int i = 0; i < MAX_LOCAL_PLAYERS; i++)
	{
		SDL_memset(gGamepads[i].needStates, KEYSTATE_IGNOREHELD, NUM_CONTROL_NEEDS);
	}

}

static void UpdateRawKeyboardStates(void)
{
	int numkeys = 0;
	const bool* keystate = SDL_GetKeyboardState(&numkeys);

	int minNumKeys = GAME_MIN(numkeys, SDL_SCANCODE_COUNT);

	for (int i = 0; i < minNumKeys; i++)
		UpdateKeyState(&gKeyboardStates[i], keystate[i]);

	// fill out the rest
	for (int i = minNumKeys; i < SDL_SCANCODE_COUNT; i++)
		UpdateKeyState(&gKeyboardStates[i], false);
}

static void ProcessSystemKeyChords(void)
{
	if ((gGamePaused || !gPlayNow) && IsCmdQDown())
	{
		CleanQuit();
	}

	if (IsKeyDown(SDL_SCANCODE_RETURN)
		&& (IsKeyHeld(SDL_SCANCODE_LALT) || IsKeyHeld(SDL_SCANCODE_RALT)))
	{
		gGamePrefs.fullscreen = !gGamePrefs.fullscreen;
		SetFullscreenMode(false);

		InvalidateAllInputs();
	}

}

static void UpdateMouseButtonStates(int mouseWheelDeltaX, int mouseWheelDeltaY)
{
	uint32_t mouseButtons = SDL_GetMouseState(NULL, NULL);

	for (int i = 1; i < NUM_SUPPORTED_MOUSE_BUTTONS_PURESDL; i++)	// SDL buttons start at 1!
	{
		bool buttonBit = 0 != (mouseButtons & SDL_BUTTON_MASK(i));
		if (i == SDL_BUTTON_LEFT && IsTouchPointerActive() && gTouchState.output.pointerPressed)
			buttonBit = true;											// a tap on a menu clicks it
		UpdateKeyState(&gMouseButtonStates[i], buttonBit);
	}

	// Fake buttons for mouse wheel up/down
	UpdateKeyState(&gMouseButtonStates[SDL_BUTTON_WHEELUP], mouseWheelDeltaX > 0);
	UpdateKeyState(&gMouseButtonStates[SDL_BUTTON_WHEELDOWN], mouseWheelDeltaX < 0);
	UpdateKeyState(&gMouseButtonStates[SDL_BUTTON_WHEELLEFT], mouseWheelDeltaY < 0);
	UpdateKeyState(&gMouseButtonStates[SDL_BUTTON_WHEELRIGHT], mouseWheelDeltaY > 0);
}

static void UpdateInputNeeds(void)
{
	for (int need = 0; need < NUM_CONTROL_NEEDS; need++)
	{
		const InputBinding* kb = &gGamePrefs.bindings[need];

		bool pressed = false;

		for (int j = 0; j < MAX_BINDINGS_PER_NEED; j++)
		{
			int16_t scancode = kb->key[j];
			if (scancode && scancode < SDL_SCANCODE_COUNT)
			{
				pressed |= gKeyboardStates[scancode] & KEYSTATE_ACTIVE_BIT;
			}
		}

		pressed |= gMouseButtonStates[kb->mouseButton] & KEYSTATE_ACTIVE_BIT;

		// The Android back button/gesture goes back in menus and pauses in flight
		if (need == kNeed_UIBack || need == kNeed_UIPause)
			pressed |= gKeyboardStates[SDL_SCANCODE_AC_BACK] & KEYSTATE_ACTIVE_BIT;

		UpdateKeyState(&gNeedStates[need], pressed);
	}
}

static void UpdateControllerSpecificInputNeeds(int controllerNum)
{
	Gamepad* controller = &gGamepads[controllerNum];

	if (!controller->open)
	{
		return;
	}

	SDL_Gamepad* controllerInstance = controller->sdlGamepad;

	for (int needNum = 0; needNum < NUM_CONTROL_NEEDS; needNum++)
	{
		const InputBinding* kb = &gGamePrefs.bindings[needNum];

		int16_t deadZone = needNum >= NUM_REMAPPABLE_NEEDS
						   ? kJoystickDeadZone_UI
						   : kJoystickDeadZone;

		bool pressed = false;
		float analogPressed = 0;

		for (int buttonNum = 0; buttonNum < MAX_BINDINGS_PER_NEED; buttonNum++)
		{
			const PadBinding* pb = &kb->pad[buttonNum];

			switch (pb->type)
			{
				case kInputTypeButton:
					if (0 != SDL_GetGamepadButton(controllerInstance, pb->id))
					{
						pressed = true;
						analogPressed = 1;
					}
					break;

				case kInputTypeAxisPlus:
				{
					int16_t axis = SDL_GetGamepadAxis(controllerInstance, pb->id);
					if (axis > deadZone)
					{
						pressed = true;
						float absAxisFrac = (axis - deadZone) / (32767.0f - deadZone);
						analogPressed = GAME_MAX(analogPressed, absAxisFrac);
					}
					break;
				}

				case kInputTypeAxisMinus:
				{
					int16_t axis = SDL_GetGamepadAxis(controllerInstance, pb->id);
					if (axis < -deadZone)
					{
						pressed = true;
						float absAxisFrac = (-axis - deadZone) / (32767.0f - deadZone);
						analogPressed = GAME_MAX(analogPressed, absAxisFrac);
					}
					break;
				}

				default:
					break;
			}
		}

		controller->needAnalog[needNum] = analogPressed;

		UpdateKeyState(&controller->needStates[needNum], pressed);
	}
}

#pragma mark -

/**********************/
/* PUBLIC FUNCTIONS   */
/**********************/

void DoSDLMaintenance(void)
{
	gTextInput[0] = '\0';
	gMouseMotionNow = false;
	int mouseWheelDeltaX = 0;
	int mouseWheelDeltaY = 0;

			/**********************/
			/* DO SDL MAINTENANCE */
			/**********************/

#if MOUSE_SMOOTHING
	MouseSmoothing_StartFrame();
#endif

	// Keep the layout current for this frame's hit-testing, and drop fingers held
	// over from before a menu opened or closed (before this frame's touches arrive)
	RefreshTouchLayout();
	if (gTouchLayoutValid)
		TouchControls_SyncContext(&gTouchState, &gTouchLayout);

	SDL_PumpEvents();
	SDL_Event event;
	while (SDL_PollEvent(&event))
	{
		switch (event.type)
		{
			case SDL_EVENT_QUIT:
			case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
				CleanQuit();			// throws Pomme::QuitRequest
				return;

			case SDL_EVENT_FINGER_DOWN:
			case SDL_EVENT_FINGER_MOTION:
			case SDL_EVENT_FINGER_UP:
			case SDL_EVENT_FINGER_CANCELED:
				HandleTouchEvent(&event);
				break;

			case SDL_EVENT_WINDOW_RESIZED:
			case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
			case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
				gTouchLayoutValid = false;
				break;

			case SDL_EVENT_WINDOW_FOCUS_LOST:
			case SDL_EVENT_WINDOW_MINIMIZED:
				TouchControls_ClearFingers(&gTouchState);		// no stuck buttons across focus loss
				break;

			case SDL_EVENT_KEY_DOWN:
				// The Android back button doesn't count as switching to a keyboard
				if (!event.key.repeat && event.key.scancode != SDL_SCANCODE_AC_BACK)
					DeactivateTouchControls(false);
				gUserPrefersGamepad = false;
				break;

			case SDL_EVENT_TEXT_INPUT:
				SDL_snprintf(gTextInput, sizeof(gTextInput), "%s", event.text.text);
				break;

			case SDL_EVENT_MOUSE_BUTTON_DOWN:
				if (event.button.which != SDL_TOUCH_MOUSEID)
					DeactivateTouchControls(false);
				break;

			case SDL_EVENT_MOUSE_MOTION:
				if (event.motion.which != SDL_TOUCH_MOUSEID)
				{
					gMouseMotionNow = true;
					gUserPrefersGamepad = false;
					if (gIgnoreMouseMotionFrames == 0)
						TouchControls_HandleMouseMotion(&gTouchState, event.motion.xrel, event.motion.yrel);
				}
#if MOUSE_SMOOTHING
				MouseSmoothing_OnMouseMotion(&event.motion);
#endif
				break;

			case SDL_EVENT_MOUSE_WHEEL:
				gUserPrefersGamepad = false;
				mouseWheelDeltaX += event.wheel.y;
				mouseWheelDeltaY += event.wheel.x;
				if (event.wheel.which != SDL_TOUCH_MOUSEID)
					DeactivateTouchControls(false);
				break;

			case SDL_EVENT_GAMEPAD_ADDED:
				TryOpenGamepadFromJoystick(event.gdevice.which);
				break;

			case SDL_EVENT_GAMEPAD_REMOVED:
				OnJoystickRemoved(event.gdevice.which);
				break;

			case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
			case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
				DeactivateTouchControls(true);
				break;

			case SDL_EVENT_GAMEPAD_BUTTON_UP:
				gUserPrefersGamepad = true;
				break;

			case SDL_EVENT_GAMEPAD_AXIS_MOTION:
				if (SDL_abs(event.gaxis.value) > kJoystickDeadZone)
					DeactivateTouchControls(true);
				break;
		}
	}

	if (gIgnoreMouseMotionFrames > 0)
		gIgnoreMouseMotionFrames--;

	// Screenshot previews and scripted taps (no-ops outside smoke tests)
	ApplySmokeTouchPreviewIfRequested();
	RefreshTouchLayout();
	InjectSmokeTouchTaps();

	// Drop stuck fingers, then turn the fingers into this frame's touch input
	PruneGhostTouchFingers();
	{
		TouchConfig cfg = GetCurrentTouchConfig();
		TouchControls_Evaluate(&gTouchState, &cfg, &gTouchLayout);
	}
	UpdateTouchInputNeeds();

	// A finger driving a menu moves the menu cursor right away, before the menu reads it
	if (IsTouchPointerActive())
		gCursorCoord = GetMouseCoords640x480();

	// Refresh the state of each individual keyboard key
	UpdateRawKeyboardStates();

	// On ALT+ENTER, toggle fullscreen, and ignore ENTER until keyup.
	// Also, on macOS, process Cmd+Q.
	ProcessSystemKeyChords();

	// Refresh the state of each mouse button
	UpdateMouseButtonStates(mouseWheelDeltaX, mouseWheelDeltaY);

	// Refresh the state of each input need
	UpdateInputNeeds();

	//-------------------------------------------------------------------------
	// Multiplayer gamepad input
	//-------------------------------------------------------------------------

	for (int controllerNum = 0; controllerNum < MAX_LOCAL_PLAYERS; controllerNum++)
	{
		UpdateControllerSpecificInputNeeds(controllerNum);
	}
}

#pragma mark - Keyboard states

int GetKeyState(uint16_t sdlScancode)
{
	if (sdlScancode >= SDL_SCANCODE_COUNT)
		return KEYSTATE_OFF;
	return gKeyboardStates[sdlScancode];
}

#pragma mark - Click states

int GetClickState(int mouseButton)
{
	if (mouseButton >= NUM_SUPPORTED_MOUSE_BUTTONS)
		return KEYSTATE_OFF;
	return gMouseButtonStates[mouseButton];
}

#pragma mark - Need states

static int GetNeedStateAnyP(int needID)
{
	gLastGamepadForNeedAnyP[needID] = -1;

	for (int i = 0; i < MAX_LOCAL_PLAYERS; i++)
	{
		if (gGamepads[i].open && gGamepads[i].needStates[needID])
		{
			gLastGamepadForNeedAnyP[needID] = i;
			return gGamepads[i].needStates[needID];
		}
	}

	// Fallback to KB/M and touch
	return MergeKeyStates(gNeedStates[needID], gTouchNeedStates[needID]);
}

int GetNeedState(int needID, int playerID)
{
	if (playerID == ANY_PLAYER)
	{
		return GetNeedStateAnyP(needID);
	}

	GAME_ASSERT(playerID >= 0);
	GAME_ASSERT(playerID < MAX_LOCAL_PLAYERS);
	GAME_ASSERT(needID >= 0);
	GAME_ASSERT(needID < NUM_CONTROL_NEEDS);

	const Gamepad* controller = &gGamepads[playerID];

	if (controller->open && controller->needStates[needID])
	{
		return controller->needStates[needID];
	}

	// The touch controls always belong to player 1
	int touchState = playerID == 0 ? gTouchNeedStates[needID] : KEYSTATE_OFF;

	// Fallback to KB/M
#if REQUIRE_LOCK_MAPPING
	if (gNumLocalPlayers <= 1 || controller->fallbackToKeyboard)
#else
	if (playerID == KBMFallbackPlayer())
#endif
	{
		return MergeKeyStates(gNeedStates[needID], touchState);
	}

	return touchState;
}

int GetLastControllerForNeedAnyP(int needID)
{
	GAME_ASSERT(needID >= 0);
	GAME_ASSERT(needID < NUM_CONTROL_NEEDS);

	return gLastGamepadForNeedAnyP[needID];
}

static float GetNeedAnalogValueAnyP(int needID)
{
	for (int i = 0; i < MAX_LOCAL_PLAYERS; i++)
	{
		if (gGamepads[i].open && gGamepads[i].needStates[needID])
		{
			return GetNeedAnalogValue(needID, i);
		}
	}

	// Fallback to KB/M
	return GetNeedAnalogValue(needID, KBMFallbackPlayer());
}

float GetNeedAnalogValue(int needID, int playerID)
{
	if (playerID == ANY_PLAYER)
	{
		return GetNeedAnalogValueAnyP(needID);
	}

	GAME_ASSERT(playerID >= 0);
	GAME_ASSERT(playerID < MAX_LOCAL_PLAYERS);
	GAME_ASSERT(needID >= 0);
	GAME_ASSERT(needID < NUM_CONTROL_NEEDS);

	const Gamepad* controller = &gGamepads[playerID];

	float value = 0.0f;

	if (controller->open && controller->needAnalog[needID] != 0.0f)
	{
		value = controller->needAnalog[needID];
	}
	// Fallback to KB/M
#if REQUIRE_LOCK_MAPPING
	else if (gNumLocalPlayers <= 1 || controller->fallbackToKeyboard)
#else
	else if (playerID == KBMFallbackPlayer())
#endif
	{
		if (gNeedStates[needID] & KEYSTATE_ACTIVE_BIT)
		{
			value = 1.0f;
		}
	}

	// The touch controls always belong to player 1
	if (playerID == 0 && gTouchNeedAnalog[needID] > value)
	{
		value = gTouchNeedAnalog[needID];
	}

	return value;
}

float GetNeedAnalogSteering(int negativeNeedID, int positiveNeedID, int playerID)
{
	float neg = GetNeedAnalogValue(negativeNeedID, playerID);
	float pos = GetNeedAnalogValue(positiveNeedID, playerID);

	if (neg > pos)
	{
		return -neg;
	}
	else
	{
		return pos;
	}
}

Boolean UserWantsOut(void)
{
	if (gGammaFadeFrac < 1)				// disallow skipping during fade-in
		return false;

	return IsNeedDown(kNeed_UIConfirm, ANY_PLAYER)
		|| IsNeedDown(kNeed_UIBack, ANY_PLAYER)
		|| IsNeedDown(kNeed_UIPause, ANY_PLAYER)
		|| IsClickDown(SDL_BUTTON_LEFT);
}

Boolean IsCmdQDown(void)
{
#if __APPLE__
	return (IsKeyHeld(SDL_SCANCODE_LGUI) || IsKeyHeld(SDL_SCANCODE_RGUI))
		&& IsKeyDown(SDL_GetScancodeFromKey(SDLK_Q, NULL));
#else
	// On non-macOS systems, alt-f4 is handled by the system
	return false;
#endif
}

Boolean IsCheatKeyComboDown(void)
{
	// The original Mac version used B-R-I, but some cheap PC keyboards can't register
	// this particular key combo, so C-M-R is available as an alternative.
	return (IsKeyHeld(SDL_SCANCODE_B) && IsKeyHeld(SDL_SCANCODE_R) && IsKeyHeld(SDL_SCANCODE_I))
		|| (IsKeyHeld(SDL_SCANCODE_C) && IsKeyHeld(SDL_SCANCODE_M) && IsKeyHeld(SDL_SCANCODE_R));
}

#pragma mark - Analog steering

static float GetControllerAnalogSteeringAxis(SDL_Gamepad* sdlController, SDL_GamepadAxis axis)
{
			/****************************/
			/* SET PLAYER AXIS CONTROLS */
			/****************************/

	float steer = 0; 											// assume no control input

			/* FIRST CHECK ANALOG AXES */

	if (sdlController)
	{
		Sint16 dxRaw = SDL_GetGamepadAxis(sdlController, axis);

		steer = dxRaw / 32767.0f;
		float steerMag = fabsf(steer);

		if (steerMag < kJoystickDeadZoneFrac)
		{
			steer = 0;
		}
		else if (steer < -1.0f)
		{
			steer = -1.0f;
		}
		else if (steer > 1.0f)
		{
			steer = 1.0f;
		}
		else
		{
			// Avoid magnitude bump when thumbstick is pushed past dead zone:
			// Bring magnitude from [kJoystickDeadZoneFrac, 1.0] to [0.0, 1.0].
			float steerSign = steer < 0 ? -1.0f : 1.0f;
			steer = steerSign * (steerMag - kJoystickDeadZoneFrac) / (1.0f - kJoystickDeadZoneFrac);
		}
	}

	return steer;
}

#pragma mark - Controller mapping

/****************************** SDL JOYSTICK FUNCTIONS ********************************/

int GetNumGamepad(void)
{
	int count = 0;

#if 0
	for (int i = 0; i < SDL_NumJoysticks(); ++i)
	{
		if (SDL_IsGameController(i))
		{
			count++;
		}
	}
#else
	for (int i = 0; i < MAX_LOCAL_PLAYERS; i++)
	{
		if (gGamepads[i].open)
		{
			count++;
		}
	}
#endif

	return count;
}

SDL_Gamepad* GetGamepad(int n)
{
	if (gGamepads[n].open)
	{
		return gGamepads[n].sdlGamepad;
	}
	else
	{
		return NULL;
	}
}

static int FindFreeGamepadSlot()
{
	for (int i = 0; i < MAX_LOCAL_PLAYERS; i++)
	{
		if (!gGamepads[i].open)
		{
			return i;
		}
	}

	return -1;
}

static int GetGamepadSlotFromJoystick(SDL_JoystickID joystickID)
{
	for (int gamepadSlot = 0; gamepadSlot < MAX_LOCAL_PLAYERS; gamepadSlot++)
	{
		Gamepad* gamepad = &gGamepads[gamepadSlot];
		if (gamepad->open && SDL_GetGamepadID(gamepad->sdlGamepad) == joystickID)
		{
			return gamepadSlot;
		}
	}

	return -1;
}

static SDL_Gamepad* TryOpenGamepadFromJoystick(SDL_JoystickID joystickID)
{
	int gamepadSlot = -1;

	// First, check that it's not in use already
	gamepadSlot = GetGamepadSlotFromJoystick(joystickID);
	if (gamepadSlot >= 0)	// in use
	{
		return gGamepads[gamepadSlot].sdlGamepad;
	}

	// If we can't get an SDL_Gamepad from that joystick, don't bother
	if (!SDL_IsGamepad(joystickID))
	{
		return NULL;
	}

	// Reserve a gamepad slot
	gamepadSlot = FindFreeGamepadSlot();
	if (gamepadSlot < 0)
	{
		SDL_Log("All controller slots used up.");
		// TODO: when a controller is unplugged, if all controller slots are used up, re-scan connected joysticks and try to open any unopened joysticks.
		return NULL;
	}

	// Use this one
	SDL_Gamepad* sdlGamepad = SDL_OpenGamepad(joystickID);

	// Assign player ID
	SDL_SetGamepadPlayerIndex(sdlGamepad, gamepadSlot);

	// Get properties
	SDL_PropertiesID props = SDL_GetGamepadProperties(sdlGamepad);

	gGamepads[gamepadSlot] = (Gamepad)
	{
		.open = true,
		.sdlGamepad = sdlGamepad,
		.hasRumble = SDL_GetBooleanProperty(props, SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false),
	};

	SDL_Log("Opened joystick %d as gamepad: \"%s\" - Rumble support: %d",
			joystickID,
			SDL_GetGamepadName(gGamepads[gamepadSlot].sdlGamepad),
			gGamepads[gamepadSlot].hasRumble);

	gUserPrefersGamepad = true;

	return gGamepads[gamepadSlot].sdlGamepad;
}

static SDL_Gamepad* TryOpenAnyUnusedGamepad(bool showMessage)
{
	int numJoysticks = 0;
	int numJoysticksAlreadyInUse = 0;

	SDL_JoystickID* joysticks = SDL_GetJoysticks(&numJoysticks);
	SDL_Gamepad* newGamepad = NULL;

	for (int i = 0; i < numJoysticks; ++i)
	{
		SDL_JoystickID joystickID = joysticks[i];

		// Usable as an SDL_Gamepad?
		if (!SDL_IsGamepad(joystickID))
		{
			continue;
		}

		// Already in use?
		if (GetGamepadSlotFromJoystick(joystickID) >= 0)
		{
			numJoysticksAlreadyInUse++;
			continue;
		}

		// Use this one
		newGamepad = TryOpenGamepadFromJoystick(joystickID);
		if (newGamepad)
		{
			break;
		}
	}

	if (newGamepad)
	{
		// OK
	}
	else if (numJoysticksAlreadyInUse == numJoysticks)
	{
		// No-op; All joysticks already in use (or there might be zero joysticks)
	}
	else
	{
		SDL_Log("%d joysticks found, but none is suitable as an SDL_Gamepad.", numJoysticks);
		if (showMessage)
		{
			char messageBuf[1024];
			SDL_snprintf(messageBuf, sizeof(messageBuf),
						 "The game does not support your controller yet (\"%s\").\n\n"
						 "You can play with the keyboard and mouse instead. Sorry!",
						 SDL_GetJoystickNameForID(joysticks[0]));
			SDL_ShowSimpleMessageBox(
				SDL_MESSAGEBOX_WARNING,
				"Controller not supported",
				messageBuf,
				gSDLWindow);
		}
	}

	SDL_free(joysticks);

	return newGamepad;
}

void Rumble(float lowFrequencyStrength, float highFrequencyStrength, uint32_t ms, int playerID)
{
	// Don't bother if rumble turned off in prefs
	if (gGamePrefs.rumbleIntensity == 0)
	{
		return;
	}

	float rumbleIntensityFrac = ((float) gGamePrefs.rumbleIntensity) * (1.0f / 100.0f);
	lowFrequencyStrength *= rumbleIntensityFrac;
	highFrequencyStrength *= rumbleIntensityFrac;

	// If ANY_PLAYER, do rumble on all controllers
	if (playerID == ANY_PLAYER)
	{
		for (int i = 0; i < MAX_LOCAL_PLAYERS; i++)
		{
			Rumble(lowFrequencyStrength, highFrequencyStrength, ms, i);
		}
		return;
	}

	GAME_ASSERT(playerID >= 0);
	GAME_ASSERT(playerID < MAX_LOCAL_PLAYERS);

	const Gamepad* gamepad = &gGamepads[playerID];

	// Gotta have a valid SDL_Gamepad instance
	if (!gamepad->hasRumble || !gamepad->sdlGamepad)
	{
		return;
	}

	SDL_RumbleGamepad(
		gamepad->sdlGamepad,
		(Uint16)(lowFrequencyStrength * 65535),
		(Uint16)(highFrequencyStrength * 65535),
		(Uint32)((float)ms * rumbleIntensityFrac));

	// Prevent jetpack effect from kicking in while we're playing this
	gPlayerInfo[playerID].jetpackRumbleCooldown = ms * (1.0f / 1000.0f);
}

static void CloseGamepad(int controllerSlot)
{
	GAME_ASSERT(gGamepads[controllerSlot].open);
	GAME_ASSERT(gGamepads[controllerSlot].sdlGamepad);

	SDL_CloseGamepad(gGamepads[controllerSlot].sdlGamepad);
	gGamepads[controllerSlot].open = false;
	gGamepads[controllerSlot].sdlGamepad = NULL;
	gGamepads[controllerSlot].hasRumble = false;
}

static void MoveController(int oldSlot, int newSlot)
{
	if (oldSlot == newSlot)
		return;

	SDL_Log("Remapped player controller %d ---> %d\n", oldSlot, newSlot);

	gGamepads[newSlot] = gGamepads[oldSlot];

	// TODO: Does this actually work??
	if (gGamepads[newSlot].open)
	{
		SDL_SetGamepadPlayerIndex(gGamepads[newSlot].sdlGamepad, newSlot);
	}

	// Clear duplicate slot so we don't read it by mistake in the future
	gGamepads[oldSlot].open = false;
	gGamepads[oldSlot].sdlGamepad = NULL;
	gGamepads[oldSlot].hasRumble = false;
}

static void CompactGamepadSlots(void)
{
	int writeIndex = 0;

	for (int i = 0; i < MAX_LOCAL_PLAYERS; i++)
	{
		GAME_ASSERT(writeIndex <= i);

		if (gGamepads[i].open)
		{
			MoveController(i, writeIndex);
			writeIndex++;
		}
	}
}

void SwapControllers(int slotA, int slotB)
{
	if (slotA == slotB
		|| slotA < 0
		|| slotB < 0)
	{
		return;
	}

	Gamepad copy = gGamepads[slotB];
	gGamepads[slotB] = gGamepads[slotA];
	gGamepads[slotA] = copy;

	if (gGamepads[slotA].open)
		SDL_SetGamepadPlayerIndex(gGamepads[slotA].sdlGamepad, slotA);

	if (gGamepads[slotB].open)
		SDL_SetGamepadPlayerIndex(gGamepads[slotB].sdlGamepad, slotB);
}

void SetMainController(int oldSlot)
{
	SwapControllers(0, oldSlot);
}

static void TryFillUpVacantGamepadSlots(void)
{
	while (TryOpenAnyUnusedGamepad(false) != NULL)
	{
		// Successful; there might be more joysticks available, keep going
	}
}

static void OnJoystickRemoved(SDL_JoystickID joystickID)
{
	int gamepadSlot = GetGamepadSlotFromJoystick(joystickID);

	if (gamepadSlot >= 0)		// we're using this joystick
	{
		SDL_Log("Joystick %d was removed, was used by gamepad slot #%d", joystickID, gamepadSlot);

		// Nuke reference to this SDL_Gamepad
		CloseGamepad(gamepadSlot);
	}

	if (!gGamepadPlayerMappingLocked)
	{
		CompactGamepadSlots();
	}

	// Fill up any gamepad slots that are vacant
	TryFillUpVacantGamepadSlots();

	// Disable gUserPrefersGamepad if there are no gamepads connected
	if (0 == GetNumGamepad())
		gUserPrefersGamepad = false;
}

#if REQUIRE_LOCK_MAPPING
void LockPlayerGamepadMapping(void)
{
	int keyboardPlayer = gNumLocalPlayers-1;

	for (int i = 0; i < MAX_LOCAL_PLAYERS; i++)
	{
		gGamepads[i].fallbackToKeyboard = (i == keyboardPlayer);
	}

	gGamepadPlayerMappingLocked = true;
}

void UnlockPlayerGamepadMapping(void)
{
	gGamepadPlayerMappingLocked = false;
	CompactGamepadSlots();
	TryFillUpVacantGamepadSlots();
}
#endif

#if 0
const char* GetPlayerName(int whichPlayer)
{
	static char playerName[64];

	SDL_snprintf(playerName, sizeof(playerName),
			"%s %d", Localize(STR_PLAYER), whichPlayer+1);

	return playerName;
}

const char* GetPlayerNameWithInputDeviceHint(int whichPlayer)
{
	static char playerName[128];

	playerName[0] = '\0';

	snprintfcat(playerName, sizeof(playerName),
			"%s %d", Localize(STR_PLAYER), whichPlayer+1);

	if (gGameMode == GAME_MODE_CAPTUREFLAG)
	{
		snprintfcat(playerName, sizeof(playerName),
			", %s", Localize(gPlayerInfo[whichPlayer].team == 0 ? STR_RED_TEAM : STR_GREEN_TEAM));
	}

	bool enoughControllers = GetNumControllers() >= gNumLocalPlayers;

	if (!enoughControllers)
	{
		bool hasGamepad = gControllers[whichPlayer].open;
		snprintfcat(playerName, sizeof(playerName),
					"\n[%s]", Localize(hasGamepad? STR_GAMEPAD: STR_KEYBOARD));
	}

	return playerName;
}
#endif

#pragma mark - Reset bindings

void ResetDefaultKeyboardBindings(void)
{
	for (int i = 0; i < NUM_CONTROL_NEEDS; i++)
	{
		SDL_memcpy(gGamePrefs.bindings[i].key, kDefaultInputBindings[i].key, sizeof(gGamePrefs.bindings[i].key));
	}
}

void ResetDefaultGamepadBindings(void)
{
	for (int i = 0; i < NUM_CONTROL_NEEDS; i++)
	{
		SDL_memcpy(gGamePrefs.bindings[i].pad, kDefaultInputBindings[i].pad, sizeof(gGamePrefs.bindings[i].pad));
	}

	gGamePrefs.rumbleIntensity = 100;
}

void ResetDefaultMouseBindings(void)
{
	gGamePrefs.mouseSensitivityLevel = DEFAULT_MOUSE_SENSITIVITY_LEVEL;

	for (int i = 0; i < NUM_CONTROL_NEEDS; i++)
	{
		gGamePrefs.bindings[i].mouseButton = kDefaultInputBindings[i].mouseButton;
	}
}

#pragma mark - Mouse smoothing

#if MOUSE_SMOOTHING
static void MouseSmoothing_PopOldestSnapshot(void)
{
	struct MouseSmoothingState* state = &gMouseSmoothing;

	state->dxAccu -= state->snapshots[state->ringStart].dx;
	state->dyAccu -= state->snapshots[state->ringStart].dy;

	state->ringStart = (state->ringStart + 1) % DELTA_MOUSE_MAX_SNAPSHOTS;
	state->ringLength--;

	GAME_ASSERT(state->ringLength != 0 || (state->dxAccu == 0 && state->dyAccu == 0));
}

static void MouseSmoothing_ResetState(void)
{
	struct MouseSmoothingState* state = &gMouseSmoothing;
	state->ringLength = 0;
	state->ringStart = 0;
	state->dxAccu = 0;
	state->dyAccu = 0;
}

static void MouseSmoothing_StartFrame(void)
{
	struct MouseSmoothingState* state = &gMouseSmoothing;

	if (!state->initialized)
	{
		MouseSmoothing_ResetState();
		state->initialized = true;
	}

	uint32_t now = SDL_GetTicksNS();
	uint32_t cutoffTimestamp = now - kMouseSmoothingAccumulatorWindowNanoseconds;

	// Purge old snapshots
	while (state->ringLength > 0 &&
		   state->snapshots[state->ringStart].timestamp < cutoffTimestamp)
	{
		MouseSmoothing_PopOldestSnapshot();
	}
}

static void MouseSmoothing_OnMouseMotion(const SDL_MouseMotionEvent* motion)
{
	struct MouseSmoothingState* state = &gMouseSmoothing;

	// ignore mouse input if user has alt-tabbed away from the game
	if (!(SDL_GetWindowFlags(gSDLWindow) & SDL_WINDOW_INPUT_FOCUS))
	{
		return;
	}

	if (state->ringLength == DELTA_MOUSE_MAX_SNAPSHOTS)
	{
//		SDL_Log("%s: buffer full!!\n", __func__);
		MouseSmoothing_PopOldestSnapshot();				// make room at start of ring buffer
	}

	int i = (state->ringStart + state->ringLength) % DELTA_MOUSE_MAX_SNAPSHOTS;
	state->ringLength++;

	state->snapshots[i].timestamp = motion->timestamp;
	state->snapshots[i].dx = motion->xrel;
	state->snapshots[i].dy = motion->yrel;

	state->dxAccu += motion->xrel;
	state->dyAccu += motion->yrel;
}
#endif

OGLVector2D GetMouseDelta(void)
{
#if MOUSE_SMOOTHING
	struct MouseSmoothingState* state = &gMouseSmoothing;

	GAME_ASSERT(state->ringLength != 0 || (state->dxAccu == 0 && state->dyAccu == 0));

	return (OGLVector2D) {state->dxAccu, state->dyAccu};
#else
	static float timeSinceLastCall = 0;
	static OGLVector2D lastDelta = { 0, 0 };

	timeSinceLastCall += gFramesPerSecondFrac;

	// Mouse sensitivity settings are calibrated to feel good at 60 FPS,
	// so we mustn't poll GetRelativeMouseState any faster than 60 Hz.
	if (timeSinceLastCall >= (1.0f / 60.0f))
	{
		float x = 0;
		float y = 0;
		SDL_GetRelativeMouseState(&x, &y);
		lastDelta = (OGLVector2D){ x, y };
		timeSinceLastCall = 0;
	}

	return lastDelta;
#endif
}

OGLPoint2D GetMouseCoords640x480(void)
{
	float mx, my;
	int ww, wh;
	SDL_GetMouseState(&mx, &my);
	SDL_GetWindowSize(gSDLWindow, &ww, &wh);

	OGLRect r = Get2DLogicalRect(GetOverlayPaneNumber(), 1);

	if (IsTouchPointerActive())
	{
		// The finger tapping the menu stands in for the mouse
		return (OGLPoint2D)
		{
			r.left + gTouchState.output.pointerX * (r.right - r.left),
			r.top + gTouchState.output.pointerY * (r.bottom - r.top),
		};
	}

	float screenToPaneX = (r.right - r.left) / (float)ww;
	float screenToPaneY = (r.bottom - r.top) / (float)wh;

	OGLPoint2D p =
	{
		mx * screenToPaneX + r.left,
		my * screenToPaneY + r.top
	};

	return p;
}

void BackupRestoreCursorCoord(Boolean backup)
{
	static OGLPoint2D cursorCoordBackup = { -1, -1 };

	if (backup)
	{
		cursorCoordBackup = gCursorCoord;
	}
	else if (cursorCoordBackup.x >= 0)
	{
		gCursorCoord = cursorCoordBackup;
		OGLRect r = Get2DLogicalRect(GetOverlayPaneNumber(), 1);

		int ww, wh;
		SDL_GetWindowSize(gSDLWindow, &ww, &wh);

		float screenToPaneX = (r.right - r.left) / (float)ww;
		float screenToPaneY = (r.bottom - r.top) / (float)wh;

		float mx = (gCursorCoord.x - r.left) / screenToPaneX;
		float my = (gCursorCoord.y - r.top) / screenToPaneY;
		SDL_WarpMouseInWindow(gSDLWindow, mx, my);
	}
}

void GrabMouse(Boolean capture)
{
	if (capture)
	{
		BackupRestoreCursorCoord(true);
	}

	gIgnoreMouseMotionFrames = 3;

	SDL_SetWindowMouseGrab(gSDLWindow, capture);
	SDL_SetWindowRelativeMouseMode(gSDLWindow, capture);
//	SDL_ShowCursor(capture? 0: 1);
	SetMacLinearMouse(capture);

	if (!capture)
	{
		BackupRestoreCursorCoord(false);
	}
}
