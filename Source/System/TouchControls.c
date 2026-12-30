//
// TouchControls.c
// Layout, direct-touch filtering and finger state machine for Nanosaur 2's
// on-screen flight controls and tap-to-select menus.
// Adapted from Cro-Mag Rally's touch overlay (jm2/CroMagRally).
//

#include "touch_controls.h"
#include <ctype.h>
#include <math.h>
#include <string.h>

static float ClampFloat(float v, float lo, float hi)
{
	if (v < lo) return lo;
	if (v > hi) return hi;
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
		while (*p && *q && tolower((unsigned char) *p) == tolower((unsigned char) *q))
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
		if (tolower((unsigned char) *a) != tolower((unsigned char) *b))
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
		bool startBoundary = (h == haystack) || !isalnum((unsigned char) h[-1]);
		if (!startBoundary)
			continue;

		size_t i = 0;
		while (i < wlen && h[i] && tolower((unsigned char) h[i]) == tolower((unsigned char) word[i]))
			i++;

		if (i == wlen && (!h[i] || !isalnum((unsigned char) h[i])))
			return true;
	}
	return false;
}

/****************************/
/*    STATE                 */
/****************************/

void TouchControls_Reset(TouchControllerState* state)
{
	if (!state)
		return;
	memset(state, 0, sizeof(*state));
}

static void ReleaseStick(TouchControllerState* state)
{
	state->stickFingerActive = false;
	state->stickTouchId = 0;
	state->stickFingerId = 0;
}

static void ReleasePointerFinger(TouchControllerState* state)
{
	state->pointerFingerActive = false;
	state->pointerTouchId = 0;
	state->pointerFingerId = 0;
}

void TouchControls_ClearFingers(TouchControllerState* state)
{
	if (!state)
		return;

	ReleaseStick(state);
	ReleasePointerFinger(state);
	state->stickX = 0.0f;
	state->stickY = 0.0f;
	state->pointerTapLatched = false;
	state->pointerHasPosition = false;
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
	TouchControls_ClearFingers(state);
}

/****************************/
/*    DEVICE FILTERING      */
/****************************/

bool TouchControls_IsDirectTouchDeviceAllowed(SDL_TouchID touchID, SDL_TouchDeviceType deviceType, const char* deviceName)
{
	if (touchID == 0 || touchID == SDL_MOUSE_TOUCHID || touchID == SDL_PEN_TOUCHID)
		return false;

	// Trackpads (laptops, Chromebooks, iPad keyboards) and controller touchpads
	// report themselves as indirect.
	if (deviceType != SDL_TOUCH_DEVICE_DIRECT)
		return false;

	// Some drivers misreport controllers, trackpads and pens as direct touch.
	// Don't block "virtual" (SDL's Wayland touch is named "Virtual core touch")
	// or "wacom" (2-in-1 laptops use Wacom finger digitizers).
	if (deviceName && deviceName[0] != '\0')
	{
		if (EqualsCaseInsensitive(deviceName, "pen") || EqualsCaseInsensitive(deviceName, "pen_input"))
			return false;

		static const char* const kBlockedSubstrings[] =
		{
			"touchpad", "trackpad", "clickpad", "steam", "valve", "dualsense", "dualshock",
			"playstation", "wireless controller", "game controller", "pro controller", "xbox",
			"gamepad", "joystick", "stylus", "eraser", "mouse", "intuos", "bamboo",
		};

		for (size_t i = 0; i < sizeof(kBlockedSubstrings) / sizeof(kBlockedSubstrings[0]); i++)
		{
			if (ContainsCaseInsensitive(deviceName, kBlockedSubstrings[i]))
				return false;
		}

		// Reject standalone pen nodes ("Wacom HID 5266 Pen") but keep combined
		// touchscreens whose finger node reads "... Pen and multitouch sensor Finger".
		if (ContainsWordCaseInsensitive(deviceName, "pen") && !ContainsWordCaseInsensitive(deviceName, "finger"))
			return false;
	}

	return true;
}

/****************************/
/*    APPEARANCE            */
/****************************/

float TouchControls_GetOpacityAlpha(uint8_t opacityLevel, bool pressed)
{
	switch (opacityLevel)
	{
		case kTouchOpacity_Low:		return pressed ? 0.85f : 0.40f;
		case kTouchOpacity_High:	return pressed ? 1.00f : 0.82f;
		case kTouchOpacity_Medium:
		default:					return pressed ? 0.94f : 0.60f;
	}
}

float TouchControls_GetScaleMultiplier(uint8_t scaleLevel)
{
	switch (scaleLevel)
	{
		case kTouchScale_Small:		return 0.85f;
		case kTouchScale_Large:		return 1.15f;
		case kTouchScale_Medium:
		default:					return 1.00f;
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
#elif defined(__IOS__)
	return TouchControls_ResolveDefaultScale(true, SDL_IsTablet());
#else
	return TouchControls_ResolveDefaultScale(false, true);
#endif
}

/****************************/
/*    LAYOUT                */
/****************************/

// Radial dead zone, then a progressive curve per axis: gentle near the
// center for fine aiming, full rate at the rim.
static void ApplyStickResponse(float rawX, float rawY, float* outX, float* outY)
{
	const float kDeadZone = 0.12f;

	float mag = sqrtf(rawX * rawX + rawY * rawY);
	if (mag <= kDeadZone)
	{
		*outX = 0.0f;
		*outY = 0.0f;
		return;
	}

	float scaledMag = ClampFloat((mag - kDeadZone) / (1.0f - kDeadZone), 0.0f, 1.0f);
	float axes[2] = { rawX / mag * scaledMag, rawY / mag * scaledMag };

	for (int i = 0; i < 2; i++)
	{
		float a = fabsf(axes[i]);
		float curved = a * (0.40f + 0.60f * a);
		axes[i] = axes[i] < 0.0f ? -curved : curved;
	}

	*outX = axes[0];
	*outY = axes[1];
}

static void AddButton(TouchLayout* layout, TouchControlId control, float cx, float cy, float diameter, float hitScale)
{
	if (layout->numButtons >= TOUCH_MAX_LAYOUT_BUTTONS)
		return;

	TouchButtonSpec* b = &layout->buttons[layout->numButtons++];
	b->control = control;
	b->cx = cx;
	b->cy = cy;
	b->diameter = diameter;
	b->hitRadius = diameter * 0.5f * hitScale;
}

void TouchControls_ComputeLayout(float logicalWidth, float logicalHeight,
								 const TouchSafeInsets* insets,
								 TouchContext context,
								 const TouchConfig* config,
								 bool showMenuBack,
								 float menuTopReserve,
								 TouchLayout* outLayout)
{
	if (!outLayout)
		return;
	memset(outLayout, 0, sizeof(*outLayout));

	float lw = logicalWidth > 1.0f ? logicalWidth : 640.0f;
	float lh = logicalHeight > 1.0f ? logicalHeight : 480.0f;

	float inLeft	= insets ? ClampFloat(insets->left, 0.0f, 0.40f) : 0.0f;
	float inRight	= insets ? ClampFloat(insets->right, 0.0f, 0.40f) : 0.0f;
	float inTop		= insets ? ClampFloat(insets->top, 0.0f, 0.40f) : 0.0f;
	float inBottom	= insets ? ClampFloat(insets->bottom, 0.0f, 0.40f) : 0.0f;

	// The OS safe area is already applied; keep side and top padding tight
	// and leave some clearance above the bottom edge (home indicator).
	const float padX = 8.0f;
	const float padTop = 8.0f;
	const float padBottom = 14.0f;
	float safeLeft		= -lw * 0.5f + lw * inLeft + padX;
	float safeRight		=  lw * 0.5f - lw * inRight - padX;
	float safeTop		= -lh * 0.5f + lh * inTop + padTop;
	float safeBottom	=  lh * 0.5f - lh * inBottom - padBottom;

	if (safeRight <= safeLeft + 100.0f)
	{
		safeLeft = -lw * 0.5f + padX;
		safeRight = lw * 0.5f - padX;
	}
	if (safeBottom <= safeTop + 100.0f)
	{
		safeTop = -lh * 0.5f + padTop;
		safeBottom = lh * 0.5f - padTop;
	}

	float s = TouchControls_GetScaleMultiplier(config ? config->scale : kTouchScale_Medium);

	// Keep the two thumb clusters apart on narrow 4:3 screens at Large scale.
	float maxScaleForWidth = (safeRight - safeLeft) / 540.0f;
	if (maxScaleForWidth < s)
		s = ClampFloat(maxScaleForWidth, 0.65f, s);

	outLayout->context		= context;
	outLayout->logicalWidth	= lw;
	outLayout->logicalHeight = lh;
	outLayout->safeLeft		= safeLeft;
	outLayout->safeRight	= safeRight;
	outLayout->safeTop		= safeTop;
	outLayout->safeBottom	= safeBottom;

	if (context == kTouchContext_Menu)
	{
		// Menu items are tapped directly; the only button is Back, in the top-left corner.
		float reserve = ClampFloat(menuTopReserve, 0.0f, (safeBottom - safeTop) * 0.5f);
		if (showMenuBack)
			AddButton(outLayout, kTouchControl_Back, safeLeft + 30.0f * s, safeTop + reserve + 30.0f * s, 56.0f * s, 1.20f);
		return;
	}

			/* LEFT THUMB: FLIGHT STICK */

	TouchStickSpec* st = &outLayout->stick;
	st->enabled			= true;
	st->floating		= (config && config->stickLayout == kTouchStick_Floating);
	st->ringDiameter	= 126.0f * s;
	st->nubDiameter		= 62.0f * s;
	st->maxTravel		= 44.0f * s;
	// More thumb travel than the drawn nub moves: steering stays smooth while the
	// nub still reaches the rim at full deflection.
	st->inputTravel		= 70.0f * s;
	st->restX			= safeLeft + st->inputTravel + 24.0f * s;
	st->restY			= safeBottom - 76.0f * s;
	st->claimRadius		= 98.0f * s;
	st->zoneMinX		= safeLeft + st->ringDiameter * 0.45f;
	st->zoneMaxX		= -lw * 0.06f;
	if (st->zoneMaxX < st->zoneMinX + 40.0f)
		st->zoneMaxX = st->zoneMinX + 40.0f;
	st->zoneMinY		= safeTop + 90.0f * s;			// keep clear of the health/shield/fuel gauges
	st->zoneMaxY		= safeBottom - st->ringDiameter * 0.45f;
	if (st->zoneMaxY < st->zoneMinY + 20.0f)
		st->zoneMinY = st->zoneMaxY - 20.0f;

			/* RIGHT THUMB: FIRE, JETPACK, WEAPON, EGG */

	AddButton(outLayout, kTouchControl_Fire,		safeRight - 46.0f * s,	safeBottom - 54.0f * s,		88.0f * s, 1.14f);
	AddButton(outLayout, kTouchControl_Jetpack,		safeRight - 144.0f * s,	safeBottom - 48.0f * s,		78.0f * s, 1.14f);
	AddButton(outLayout, kTouchControl_NextWeapon,	safeRight - 40.0f * s,	safeBottom - 150.0f * s,	64.0f * s, 1.14f);
	AddButton(outLayout, kTouchControl_Drop,		safeRight - 128.0f * s,	safeBottom - 136.0f * s,	60.0f * s, 1.14f);

			/* TOP ROW: PAUSE AND CAMERA, LEFT OF THE EGG TALLY */

	float utilY = safeTop + 28.0f * s;
	AddButton(outLayout, kTouchControl_Pause,		safeRight - 128.0f * s,	utilY, 52.0f * s, 1.16f);
	AddButton(outLayout, kTouchControl_Camera,		safeRight - 194.0f * s,	utilY, 52.0f * s, 1.16f);
}

/****************************/
/*    HIT TESTING           */
/****************************/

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

static bool TryClaimStick(TouchControllerState* state, const TouchLayout* layout,
						  SDL_TouchID touchID, SDL_FingerID fingerID, float lx, float ly)
{
	if (!layout || !layout->stick.enabled || state->stickFingerActive)
		return false;

	const TouchStickSpec* st = &layout->stick;

	if (st->floating)
	{
		// Anywhere on the left part of the screen, below the gauges
		if (lx <= st->zoneMaxX && ly >= st->zoneMinY - 30.0f)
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

static bool IsStickFinger(const TouchControllerState* state, SDL_TouchID touchID, SDL_FingerID fingerID)
{
	return state->stickFingerActive && state->stickTouchId == touchID && state->stickFingerId == fingerID;
}

static bool IsPointerFinger(const TouchControllerState* state, SDL_TouchID touchID, SDL_FingerID fingerID)
{
	return state->pointerFingerActive && state->pointerTouchId == touchID && state->pointerFingerId == fingerID;
}

/****************************/
/*    FINGER EVENTS         */
/****************************/

bool TouchControls_HandleFingerDown(TouchControllerState* state, const TouchConfig* config, const TouchLayout* layout,
									SDL_TouchID touchID, SDL_TouchDeviceType deviceType, const char* deviceName,
									SDL_FingerID fingerID, float normX, float normY)
{
	if (!state)
		return false;

	// Off disables the flight controls only: menus keep accepting taps so a
	// touch-only phone or tablet can always get back to the settings.
	if (config && config->overlayMode == kTouchOverlayMode_Off && (!layout || layout->context != kTouchContext_Menu))
		return false;

	if (!TouchControls_IsDirectTouchDeviceAllowed(touchID, deviceType, deviceName))
		return false;

	bool wasVisible = state->visible;
	state->visible = true;
	state->mouseMotionAccum = 0.0f;
	if (!wasVisible && layout)
		state->lastContext = layout->context;

			/* FIND OR ALLOCATE A FINGER SLOT */

	int slot = -1;
	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
	{
		if (state->fingers[i].active && state->fingers[i].touchId == touchID && state->fingers[i].id == fingerID)
		{
			slot = i;
			break;
		}
	}
	if (slot < 0)
	{
		for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
		{
			if (!state->fingers[i].active)
			{
				slot = i;
				break;
			}
		}
	}
	if (slot < 0)
		return true;

	TouchFingerSlot* finger = &state->fingers[slot];
	finger->touchId		= touchID;
	finger->id			= fingerID;
	finger->normX		= normX;
	finger->normY		= normY;
	finger->active		= true;
	finger->showOnly	= !wasVisible;
	finger->ghostFrames	= 0;

	if (!layout)
		return true;

	float lx = 0.0f, ly = 0.0f;
	NormToLogical(layout, normX, normY, &lx, &ly);

	TouchControlId hit = HitTestButton(layout, lx, ly);

	if (layout->context == kTouchContext_Menu)
	{
		if (hit != kTouchControl_None)
		{
			// Buttons that weren't on screen yet don't fire on the touch that reveals them
			if (!finger->showOnly)
				state->latchedControlPressed[hit] = true;
		}
		else if (!state->pointerFingerActive)
		{
			// Everything else is a tap on the menu itself
			state->pointerFingerActive	= true;
			state->pointerTouchId		= touchID;
			state->pointerFingerId		= fingerID;
			state->pointerHasPosition	= true;
			state->pointerTapLatched	= true;		// a tap shorter than one frame still clicks
			state->pointerX				= normX;
			state->pointerY				= normY;
			finger->showOnly			= false;
		}
		return true;
	}

	bool ownsStick = IsStickFinger(state, touchID, fingerID);
	if (!ownsStick && hit == kTouchControl_None)
		ownsStick = TryClaimStick(state, layout, touchID, fingerID, lx, ly);

	if (ownsStick)
	{
		finger->showOnly = false;					// steering right away on the revealing touch is fine
	}
	else if (!finger->showOnly && hit != kTouchControl_None)
	{
		// Latch the press so a tap that lands and lifts within one frame still registers
		state->latchedControlPressed[hit] = true;
	}

	return true;
}

void TouchControls_HandleFingerMotion(TouchControllerState* state, const TouchLayout* layout,
									  SDL_TouchID touchID, SDL_TouchDeviceType deviceType, const char* deviceName,
									  SDL_FingerID fingerID, float normX, float normY)
{
	// Motion never reveals a hidden overlay
	if (!state || !state->visible)
		return;
	if (!TouchControls_IsDirectTouchDeviceAllowed(touchID, deviceType, deviceName))
		return;

	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
	{
		TouchFingerSlot* finger = &state->fingers[i];
		if (!finger->active || finger->touchId != touchID || finger->id != fingerID)
			continue;

		finger->normX = normX;
		finger->normY = normY;
		finger->ghostFrames = 0;

		if (IsPointerFinger(state, touchID, fingerID))
		{
			state->pointerX = normX;
			state->pointerY = normY;
		}
		else if (!finger->showOnly && layout && layout->context == kTouchContext_Flight
			&& !state->stickFingerActive && layout->stick.enabled && !layout->stick.floating)
		{
			// A thumb sliding onto the fixed stick picks it up
			float lx = 0.0f, ly = 0.0f;
			NormToLogical(layout, normX, normY, &lx, &ly);
			TryClaimStick(state, layout, touchID, fingerID, lx, ly);
		}
		return;
	}
}

static void ForgetFinger(TouchControllerState* state, TouchFingerSlot* finger)
{
	if (IsStickFinger(state, finger->touchId, finger->id))
		ReleaseStick(state);

	if (IsPointerFinger(state, finger->touchId, finger->id))
		ReleasePointerFinger(state);			// position and pending tap stay for the next evaluation

	finger->active		= false;
	finger->showOnly	= false;
	finger->touchId		= 0;
	finger->id			= 0;
	finger->ghostFrames	= 0;
}

void TouchControls_HandleFingerUp(TouchControllerState* state, SDL_TouchID touchID, SDL_FingerID fingerID)
{
	if (!state)
		return;

	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
	{
		TouchFingerSlot* finger = &state->fingers[i];
		if (finger->active && finger->touchId == touchID && finger->id == fingerID)
			ForgetFinger(state, finger);
	}

	if (IsStickFinger(state, touchID, fingerID))
		ReleaseStick(state);
	if (IsPointerFinger(state, touchID, fingerID))
		ReleasePointerFinger(state);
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

void TouchControls_PruneMissingFingers(TouchControllerState* state, const TouchLiveFinger* liveFingers,
									   int numLiveFingers, int maxGhostFrames)
{
	if (!state)
		return;

	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
	{
		TouchFingerSlot* finger = &state->fingers[i];
		if (!finger->active)
			continue;

		bool found = false;
		for (int j = 0; j < numLiveFingers; j++)
		{
			if (liveFingers[j].touchId == finger->touchId && liveFingers[j].fingerId == finger->id)
			{
				found = true;
				break;
			}
		}

		if (found)
		{
			finger->ghostFrames = 0;
		}
		else if (++finger->ghostFrames > maxGhostFrames)
		{
			ForgetFinger(state, finger);
		}
	}
}

/****************************/
/*    EVALUATION            */
/****************************/

void TouchControls_SyncContext(TouchControllerState* state, const TouchLayout* layout)
{
	if (!state || !layout || state->lastContext == layout->context)
		return;

	// Switching between menus and flight drops held fingers, so a flight button
	// can't confirm or cancel the pause menu it just opened.
	if (state->visible)
		TouchControls_ClearFingers(state);
	state->lastContext = layout->context;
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

	// Normally done at frame start (see TouchControls_SyncContext); this catches a
	// context switch that happened since then.
	TouchControls_SyncContext(state, layout);

	memset(state->controlPressed, 0, sizeof(state->controlPressed));
	memset(&state->output, 0, sizeof(state->output));

	if (!state->visible)
	{
		memset(state->latchedControlPressed, 0, sizeof(state->latchedControlPressed));
		state->stickX = 0.0f;
		state->stickY = 0.0f;
		state->pointerTapLatched = false;
		return;
	}

	if (state->stickFingerActive && !layout->stick.enabled)
		ReleaseStick(state);

	float rawStickX = 0.0f;
	float rawStickY = 0.0f;

	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
	{
		const TouchFingerSlot* finger = &state->fingers[i];
		if (!finger->active || finger->showOnly)
			continue;

		if (IsPointerFinger(state, finger->touchId, finger->id))
			continue;

		float lx = 0.0f, ly = 0.0f;
		NormToLogical(layout, finger->normX, finger->normY, &lx, &ly);

		if (IsStickFinger(state, finger->touchId, finger->id))
		{
			const TouchStickSpec* st = &layout->stick;
			float travel = st->inputTravel > 1.0f ? st->inputTravel : (st->maxTravel > 1.0f ? st->maxTravel : 44.0f);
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

		// A thumb can slide from one button to the next
		TouchControlId ctrl = HitTestButton(layout, lx, ly);
		if (ctrl != kTouchControl_None)
			state->controlPressed[ctrl] = true;
	}

	// Taps that went down and up since the last evaluation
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

	TouchOutputState* out = &state->output;

	if (layout->context == kTouchContext_Menu)
	{
		out->uiBack = state->controlPressed[kTouchControl_Back];

		if (state->pointerHasPosition)
		{
			out->pointerActive	= true;
			out->pointerPressed	= state->pointerFingerActive || state->pointerTapLatched;
			out->pointerX		= state->pointerX;
			out->pointerY		= state->pointerY;
		}
		state->pointerTapLatched = false;
		return;
	}

	state->pointerTapLatched = false;

	ApplyStickResponse(state->stickX, state->stickY, &out->yaw, &out->pitch);

	out->fire		= state->controlPressed[kTouchControl_Fire];
	out->jetpack	= state->controlPressed[kTouchControl_Jetpack];
	out->drop		= state->controlPressed[kTouchControl_Drop];
	out->nextWeapon	= state->controlPressed[kTouchControl_NextWeapon];
	out->camera		= state->controlPressed[kTouchControl_Camera];
	out->pause		= state->controlPressed[kTouchControl_Pause];
}
