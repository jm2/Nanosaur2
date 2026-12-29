//
// TouchControlsTests.c
// Unit tests for TouchControls.c: direct-touch device filtering, reveal/hide
// rules, menu (tap-to-select) and flight layouts across aspect ratios, safe
// areas and sizes, hitbox/visual alignment, stick response, and finger upkeep.
//

#include "touch_controls.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)																\
	do {																		\
		if (!(cond)) {															\
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);		\
			exit(1);															\
		}																		\
	} while (0)

#define DIRECT		SDL_TOUCH_DEVICE_DIRECT
#define kTouch		((SDL_TouchID) 77)

static const TouchConfig kDefaultConfig =
{
	.overlayMode	= kTouchOverlayMode_Auto,
	.stickLayout	= kTouchStick_Fixed,
	.opacity		= kTouchOpacity_Medium,
	.scale			= kTouchScale_Medium,
};

static const TouchButtonSpec* FindButton(const TouchLayout* layout, TouchControlId ctrl)
{
	for (int i = 0; i < layout->numButtons; i++)
	{
		if (layout->buttons[i].control == ctrl)
			return &layout->buttons[i];
	}
	return NULL;
}

static float LogicalToNormX(const TouchLayout* layout, float lx)
{
	return lx / layout->logicalWidth + 0.5f;
}

static float LogicalToNormY(const TouchLayout* layout, float ly)
{
	return ly / layout->logicalHeight + 0.5f;
}

static void FlightLayout(TouchLayout* layout, const TouchConfig* cfg, float lw, float lh, const TouchSafeInsets* insets)
{
	TouchControls_ComputeLayout(lw, lh, insets, kTouchContext_Flight, cfg, false, 0.0f, layout);
}

// Put the overlay on screen without pressing anything (the revealing touch presses nothing).
static void Reveal(TouchControllerState* state, const TouchConfig* cfg, const TouchLayout* layout)
{
	CHECK(TouchControls_HandleFingerDown(state, cfg, layout, kTouch, DIRECT, "", 900, 0.5f, 0.02f));
	TouchControls_HandleFingerUp(state, kTouch, 900);
	TouchControls_Evaluate(state, cfg, layout);
	CHECK(state->visible);
}

/****************************/
/*    DEVICE FILTERING      */
/****************************/

static void TestDeviceFiltering(void)
{
	CHECK(TouchControls_IsDirectTouchDeviceAllowed(1, DIRECT, ""));
	CHECK(TouchControls_IsDirectTouchDeviceAllowed(2, DIRECT, NULL));
	CHECK(TouchControls_IsDirectTouchDeviceAllowed(3, DIRECT, "ELAN Touchscreen"));
	CHECK(TouchControls_IsDirectTouchDeviceAllowed(4, DIRECT, "Goodix Capacitive TouchScreen"));
	CHECK(TouchControls_IsDirectTouchDeviceAllowed(5, DIRECT, "Wacom HID 5266 Finger"));

	// Synthetic, indirect and gamepad touch surfaces never show the overlay
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(0, DIRECT, ""));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(SDL_MOUSE_TOUCHID, DIRECT, "mouse_input"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(SDL_PEN_TOUCHID, DIRECT, "pen_input"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(6, SDL_TOUCH_DEVICE_INDIRECT_ABSOLUTE, "Apple Trackpad"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(7, SDL_TOUCH_DEVICE_INDIRECT_RELATIVE, "Magic Trackpad"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(8, SDL_TOUCH_DEVICE_INVALID, "touch"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(9, DIRECT, "Synaptics TouchPad"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(10, DIRECT, "Wireless Controller Touchpad"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(11, DIRECT, "DualSense Wireless Controller"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(12, DIRECT, "Steam Controller"));
	CHECK(!TouchControls_IsDirectTouchDeviceAllowed(13, DIRECT, "Wacom Intuos Pen"));
}

/****************************/
/*    LOOK HELPERS          */
/****************************/

static void TestLookHelpers(void)
{
	// Pressed controls are always more opaque, and levels are ordered
	for (int level = 0; level < NUM_TOUCH_OPACITY_LEVELS; level++)
	{
		float idle = TouchControls_GetOpacityAlpha((uint8_t) level, false);
		float pressed = TouchControls_GetOpacityAlpha((uint8_t) level, true);
		CHECK(idle > 0.2f && idle < 1.0f);
		CHECK(pressed > idle && pressed <= 1.0f);
	}
	CHECK(TouchControls_GetOpacityAlpha(kTouchOpacity_Low, false) < TouchControls_GetOpacityAlpha(kTouchOpacity_Medium, false));
	CHECK(TouchControls_GetOpacityAlpha(kTouchOpacity_Medium, false) < TouchControls_GetOpacityAlpha(kTouchOpacity_High, false));

	CHECK(TouchControls_GetScaleMultiplier(kTouchScale_Small) < TouchControls_GetScaleMultiplier(kTouchScale_Medium));
	CHECK(TouchControls_GetScaleMultiplier(kTouchScale_Medium) == 1.0f);
	CHECK(TouchControls_GetScaleMultiplier(kTouchScale_Medium) < TouchControls_GetScaleMultiplier(kTouchScale_Large));
	CHECK(TouchControls_GetScaleMultiplier(200) == 1.0f);		// corrupt prefs fall back to Medium

	CHECK(TouchControls_ResolveDefaultScale(true, false) == kTouchScale_Large);		// phone
	CHECK(TouchControls_ResolveDefaultScale(true, true) == kTouchScale_Medium);		// tablet
	CHECK(TouchControls_ResolveDefaultScale(false, true) == kTouchScale_Medium);	// computer
	CHECK(TouchControls_GetDefaultScale() < NUM_TOUCH_SCALE_LEVELS);
}

/****************************/
/*    REVEAL AND HIDE       */
/****************************/

static void TestRevealAndHide(void)
{
	TouchControllerState state;
	TouchLayout layout;
	TouchConfig cfg = kDefaultConfig;
	TouchControls_Reset(&state);
	FlightLayout(&layout, &cfg, 640, 480, NULL);
	CHECK(!state.visible);

	// Non-direct devices are ignored
	CHECK(!TouchControls_HandleFingerDown(&state, &cfg, &layout, 5, SDL_TOUCH_DEVICE_INDIRECT_ABSOLUTE, "Trackpad", 1, 0.9f, 0.9f));
	CHECK(!state.visible);

	// Motion never reveals
	TouchControls_HandleFingerMotion(&state, &layout, kTouch, DIRECT, "", 1, 0.5f, 0.5f);
	CHECK(!state.visible);

	// The revealing touch on the fire button shows the overlay but doesn't fire
	const TouchButtonSpec* fire = FindButton(&layout, kTouchControl_Fire);
	CHECK(fire);
	float fx = LogicalToNormX(&layout, fire->cx);
	float fy = LogicalToNormY(&layout, fire->cy);
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 1, fx, fy));
	CHECK(state.visible);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(!state.output.fire);
	TouchControls_HandleFingerUp(&state, kTouch, 1);

	// The next one does, and keeps firing while held
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 2, fx, fy));
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.fire);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.fire);
	TouchControls_HandleFingerUp(&state, kTouch, 2);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(!state.output.fire);

	// A tap that goes down and up between two frames still fires once
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 3, fx, fy));
	TouchControls_HandleFingerUp(&state, kTouch, 3);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.fire);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(!state.output.fire);

	// Small mouse jitter keeps the overlay; real mouse movement hides it
	TouchControls_HandleMouseMotion(&state, 2, 1);
	CHECK(state.visible);
	TouchControls_HandleMouseMotion(&state, 6, 4);
	CHECK(!state.visible);

	// So does any other device, and hiding releases held fingers
	Reveal(&state, &cfg, &layout);
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 4, fx, fy));
	TouchControls_HandleOtherDeviceInput(&state);
	CHECK(!state.visible);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(!state.output.fire);
	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
		CHECK(!state.fingers[i].active);
}

static void TestOffMode(void)
{
	TouchControllerState state;
	TouchLayout flight, menu;
	TouchConfig cfg = kDefaultConfig;
	cfg.overlayMode = kTouchOverlayMode_Off;
	TouchControls_Reset(&state);

	// Off: no flight controls...
	FlightLayout(&flight, &cfg, 640, 480, NULL);
	CHECK(!TouchControls_HandleFingerDown(&state, &cfg, &flight, kTouch, DIRECT, "", 1, 0.2f, 0.8f));
	CHECK(!state.visible);

	// ...but menus still take taps, so a touch-only device can reach Settings
	TouchControls_ComputeLayout(640, 480, NULL, kTouchContext_Menu, &cfg, true, 0.0f, &menu);
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &menu, kTouch, DIRECT, "", 2, 0.5f, 0.5f));
	TouchControls_Evaluate(&state, &cfg, &menu);
	CHECK(state.output.pointerActive && state.output.pointerPressed);

	// Back in flight, Off hides the overlay
	TouchControls_HandleFingerUp(&state, kTouch, 2);
	TouchControls_Evaluate(&state, &cfg, &flight);
	CHECK(!state.visible);
	CHECK(state.output.yaw == 0 && state.output.pitch == 0 && !state.output.fire);
}

/****************************/
/*    LAYOUTS               */
/****************************/

static bool CirclesOverlap(float ax, float ay, float ar, float bx, float by, float br)
{
	float dx = ax - bx, dy = ay - by;
	return dx * dx + dy * dy < (ar + br) * (ar + br);
}

static void CheckFlightLayout(float lw, float lh, const TouchSafeInsets* insets, uint8_t scale, uint8_t stickLayout)
{
	TouchConfig cfg = kDefaultConfig;
	cfg.scale = scale;
	cfg.stickLayout = stickLayout;

	TouchLayout layout;
	FlightLayout(&layout, &cfg, lw, lh, insets);

	CHECK(layout.context == kTouchContext_Flight);
	CHECK(layout.logicalWidth == lw && layout.logicalHeight == lh);
	CHECK(layout.numButtons == 6);
	CHECK(layout.stick.enabled);
	CHECK(layout.stick.floating == (stickLayout == kTouchStick_Floating));
	CHECK(layout.stick.inputTravel >= layout.stick.maxTravel);
	CHECK(layout.stick.zoneMinX < layout.stick.zoneMaxX);
	CHECK(layout.stick.zoneMinY < layout.stick.zoneMaxY);

	const TouchControlId expected[] = { kTouchControl_Fire, kTouchControl_Jetpack, kTouchControl_NextWeapon,
										kTouchControl_Drop, kTouchControl_Pause, kTouchControl_Camera };
	for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++)
		CHECK(FindButton(&layout, expected[i]));
	CHECK(!FindButton(&layout, kTouchControl_Back));

	float stickR = layout.stick.ringDiameter * 0.5f;

	// Everything drawn stays inside the safe area (with a pixel of slack)
	CHECK(layout.stick.restX - stickR >= layout.safeLeft - 1.0f);
	CHECK(layout.stick.restY + stickR <= layout.safeBottom + 1.0f);
	for (int i = 0; i < layout.numButtons; i++)
	{
		const TouchButtonSpec* b = &layout.buttons[i];
		float r = b->diameter * 0.5f;
		CHECK(b->cx - r >= layout.safeLeft - 1.0f);
		CHECK(b->cx + r <= layout.safeRight + 1.0f);
		CHECK(b->cy - r >= layout.safeTop - 1.0f);
		CHECK(b->cy + r <= layout.safeBottom + 1.0f);
		CHECK(b->hitRadius >= r);							// hitboxes are never smaller than what's drawn

		// Thumb buttons on the right, the stick on the left, and no overlaps
		CHECK(b->cx > 0.0f);
		CHECK(!CirclesOverlap(b->cx, b->cy, r, layout.stick.restX, layout.stick.restY, stickR));
		for (int j = i + 1; j < layout.numButtons; j++)
		{
			const TouchButtonSpec* o = &layout.buttons[j];
			CHECK(!CirclesOverlap(b->cx, b->cy, r, o->cx, o->cy, o->diameter * 0.5f));
		}
	}

	// The fire button is the biggest target
	const TouchButtonSpec* fire = FindButton(&layout, kTouchControl_Fire);
	for (int i = 0; i < layout.numButtons; i++)
		CHECK(layout.buttons[i].diameter <= fire->diameter);

	// Pause and camera sit in the top row, the thumb buttons in the bottom half
	CHECK(FindButton(&layout, kTouchControl_Pause)->cy < -lh * 0.25f);
	CHECK(FindButton(&layout, kTouchControl_Camera)->cy < -lh * 0.25f);
	CHECK(FindButton(&layout, kTouchControl_Jetpack)->cy > 0.0f);
	CHECK(FindButton(&layout, kTouchControl_NextWeapon)->cy > 0.0f);
	CHECK(FindButton(&layout, kTouchControl_Drop)->cy > 0.0f);
	CHECK(layout.stick.restY > 0.0f);
	CHECK(layout.stick.restX < 0.0f);

	// What you see is what you press: every button's center presses exactly that button
	TouchControllerState state;
	TouchControls_Reset(&state);
	Reveal(&state, &cfg, &layout);
	for (int i = 0; i < layout.numButtons; i++)
	{
		const TouchButtonSpec* b = &layout.buttons[i];
		CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 10 + i,
											 LogicalToNormX(&layout, b->cx), LogicalToNormY(&layout, b->cy)));
		TouchControls_Evaluate(&state, &cfg, &layout);
		for (int c = kTouchControl_None + 1; c < NUM_TOUCH_CONTROLS; c++)
			CHECK(state.controlPressed[c] == (c == (int) b->control));
		CHECK(!state.stickFingerActive);
		TouchControls_HandleFingerUp(&state, kTouch, 10 + i);
		TouchControls_Evaluate(&state, &cfg, &layout);
	}
}

static void TestFlightLayouts(void)
{
	const float aspects[] = { 4.0f / 3.0f, 16.0f / 10.0f, 16.0f / 9.0f, 19.5f / 9.0f, 2.4f };
	const TouchSafeInsets notch = { .left = 0.06f, .right = 0.06f, .top = 0.0f, .bottom = 0.05f };
	const TouchSafeInsets tabletBar = { .left = 0.0f, .right = 0.0f, .top = 0.03f, .bottom = 0.03f };

	for (size_t a = 0; a < sizeof(aspects) / sizeof(aspects[0]); a++)
	{
		float lw = 480.0f * aspects[a];
		float lh = 480.0f;
		for (uint8_t scale = 0; scale < NUM_TOUCH_SCALE_LEVELS; scale++)
		{
			for (uint8_t stick = 0; stick < NUM_TOUCH_STICK_LAYOUTS; stick++)
			{
				CheckFlightLayout(lw, lh, NULL, scale, stick);
				CheckFlightLayout(lw, lh, &notch, scale, stick);
				CheckFlightLayout(lw, lh, &tabletBar, scale, stick);
			}
		}
	}

	// Portrait-ish windows (the game letterboxes to 640 wide)
	CheckFlightLayout(640.0f, 640.0f * 4.0f / 3.0f, NULL, kTouchScale_Medium, kTouchStick_Fixed);

	// Bigger sizes make bigger controls, until narrow screens cap them
	TouchConfig cfg = kDefaultConfig;
	TouchLayout small, large;
	cfg.scale = kTouchScale_Small;
	FlightLayout(&small, &cfg, 853, 480, NULL);
	cfg.scale = kTouchScale_Large;
	FlightLayout(&large, &cfg, 853, 480, NULL);
	CHECK(FindButton(&large, kTouchControl_Fire)->diameter > FindButton(&small, kTouchControl_Fire)->diameter);
	CHECK(large.stick.ringDiameter > small.stick.ringDiameter);

	// Safe-area insets push the controls in from the edges
	TouchLayout plain, inset;
	cfg.scale = kTouchScale_Medium;
	TouchSafeInsets side = { .left = 0.08f, .right = 0.08f };
	FlightLayout(&plain, &cfg, 1040, 480, NULL);
	FlightLayout(&inset, &cfg, 1040, 480, &side);
	CHECK(inset.stick.restX > plain.stick.restX + 70.0f);
	CHECK(FindButton(&inset, kTouchControl_Fire)->cx < FindButton(&plain, kTouchControl_Fire)->cx - 70.0f);

	// Absurd insets are clamped instead of collapsing the layout
	TouchSafeInsets absurd = { .left = 0.9f, .right = 0.9f, .top = 0.9f, .bottom = 0.9f };
	TouchLayout clamped;
	FlightLayout(&clamped, &cfg, 853, 480, &absurd);
	CHECK(clamped.safeRight > clamped.safeLeft + 100.0f);
	CHECK(clamped.safeBottom > clamped.safeTop + 100.0f);
}

static void TestMenuLayout(void)
{
	TouchConfig cfg = kDefaultConfig;
	TouchLayout layout;

	// No Back button where the menu can't go back
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Menu, &cfg, false, 0.0f, &layout);
	CHECK(layout.context == kTouchContext_Menu);
	CHECK(!layout.stick.enabled);
	CHECK(layout.numButtons == 0);

	// Otherwise Back sits in the top-left corner
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Menu, &cfg, true, 0.0f, &layout);
	CHECK(layout.numButtons == 1);
	const TouchButtonSpec* back = FindButton(&layout, kTouchControl_Back);
	CHECK(back);
	CHECK(back->cx < -853.0f * 0.4f);
	CHECK(back->cy < -480.0f * 0.4f);
	CHECK(back->cx - back->diameter * 0.5f >= layout.safeLeft - 1.0f);
	CHECK(back->cy - back->diameter * 0.5f >= layout.safeTop - 1.0f);

	// ...under the HUD in the pause menu
	TouchLayout paused;
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Menu, &cfg, true, 50.0f, &paused);
	const TouchButtonSpec* pausedBack = FindButton(&paused, kTouchControl_Back);
	CHECK(pausedBack && fabsf(pausedBack->cy - (back->cy + 50.0f)) < 0.01f);
	CHECK(pausedBack->cx == back->cx);

	// ...and a silly reserve can't push it off the screen
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Menu, &cfg, true, 10000.0f, &paused);
	pausedBack = FindButton(&paused, kTouchControl_Back);
	CHECK(pausedBack->cy + pausedBack->diameter * 0.5f <= paused.safeBottom);
}

/****************************/
/*    MENU POINTER          */
/****************************/

static void TestMenuPointer(void)
{
	TouchControllerState state;
	TouchLayout layout;
	TouchConfig cfg = kDefaultConfig;
	TouchControls_Reset(&state);
	TouchControls_ComputeLayout(640, 480, NULL, kTouchContext_Menu, &cfg, true, 0.0f, &layout);

	// The very first tap on a menu item selects it (it is also the revealing touch)
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 1, 0.5f, 0.6f));
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.pointerActive);
	CHECK(state.output.pointerPressed);
	CHECK(state.output.pointerX == 0.5f && state.output.pointerY == 0.6f);
	CHECK(!state.output.uiBack);

	// Dragging moves the pointer (slider handles)
	TouchControls_HandleFingerMotion(&state, &layout, kTouch, DIRECT, "", 1, 0.7f, 0.6f);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.pointerPressed && state.output.pointerX == 0.7f);

	// Lifting releases the click but keeps the pointer where it was
	TouchControls_HandleFingerUp(&state, kTouch, 1);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.pointerActive && !state.output.pointerPressed);
	CHECK(state.output.pointerX == 0.7f);

	// A tap quicker than a frame still clicks, for exactly one frame
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 2, 0.3f, 0.4f));
	TouchControls_HandleFingerUp(&state, kTouch, 2);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.pointerPressed && state.output.pointerX == 0.3f);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(!state.output.pointerPressed);

	// Back presses Back, and doesn't move the menu pointer
	const TouchButtonSpec* back = FindButton(&layout, kTouchControl_Back);
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 3,
										 LogicalToNormX(&layout, back->cx), LogicalToNormY(&layout, back->cy)));
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.uiBack);
	CHECK(!state.output.pointerPressed);
	CHECK(state.output.pointerX == 0.3f);
	TouchControls_HandleFingerUp(&state, kTouch, 3);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(!state.output.uiBack);

	// A second finger doesn't steal the pointer from the first
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 4, 0.5f, 0.5f));
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 5, 0.9f, 0.9f));
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.pointerX == 0.5f && state.output.pointerY == 0.5f);
	TouchControls_HandleFingerUp(&state, kTouch, 4);
	TouchControls_HandleFingerUp(&state, kTouch, 5);

	// Menu output never steers or fires
	CHECK(state.output.yaw == 0 && state.output.pitch == 0 && !state.output.fire && !state.output.pause);
}

static void TestBackButtonRevealDoesNotGoBack(void)
{
	TouchControllerState state;
	TouchLayout layout;
	TouchConfig cfg = kDefaultConfig;
	TouchControls_Reset(&state);
	TouchControls_ComputeLayout(640, 480, NULL, kTouchContext_Menu, &cfg, true, 0.0f, &layout);

	// Back wasn't on screen yet: a touch that lands where it will appear doesn't press it
	const TouchButtonSpec* back = FindButton(&layout, kTouchControl_Back);
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 1,
										 LogicalToNormX(&layout, back->cx), LogicalToNormY(&layout, back->cy)));
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.visible);
	CHECK(!state.output.uiBack);
}

/****************************/
/*    FLIGHT STICK          */
/****************************/

static void TestFixedStick(void)
{
	TouchControllerState state;
	TouchLayout layout;
	TouchConfig cfg = kDefaultConfig;
	TouchControls_Reset(&state);
	FlightLayout(&layout, &cfg, 853, 480, NULL);
	const TouchStickSpec* st = &layout.stick;

	float rx = LogicalToNormX(&layout, st->restX);
	float ry = LogicalToNormY(&layout, st->restY);
	float travelX = st->inputTravel / layout.logicalWidth;
	float travelY = st->inputTravel / layout.logicalHeight;

	// The revealing touch already steers
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 1, rx, ry));
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.stickFingerActive);
	CHECK(state.output.yaw == 0.0f && state.output.pitch == 0.0f);

	// Inside the dead zone: nothing
	TouchControls_HandleFingerMotion(&state, &layout, kTouch, DIRECT, "", 1, rx + travelX * 0.08f, ry);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.yaw == 0.0f);

	// Right = yaw right; full travel = full turn
	TouchControls_HandleFingerMotion(&state, &layout, kTouch, DIRECT, "", 1, rx + travelX, ry);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(fabsf(state.output.yaw - 1.0f) < 0.001f);
	CHECK(fabsf(state.output.pitch) < 0.001f);

	// Beyond the rim stays at full deflection
	TouchControls_HandleFingerMotion(&state, &layout, kTouch, DIRECT, "", 1, rx + travelX * 3.0f, ry);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(fabsf(state.output.yaw - 1.0f) < 0.001f);
	CHECK(fabsf(state.stickX) <= 1.0f);

	// Up = negative pitch, like pushing a gamepad's left stick up
	TouchControls_HandleFingerMotion(&state, &layout, kTouch, DIRECT, "", 1, rx, ry - travelY);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(fabsf(state.output.pitch + 1.0f) < 0.001f);
	CHECK(fabsf(state.output.yaw) < 0.001f);

	// Response is progressive: half travel gives less than half a turn, but more than nothing
	TouchControls_HandleFingerMotion(&state, &layout, kTouch, DIRECT, "", 1, rx - travelX * 0.5f, ry);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.yaw < -0.15f && state.output.yaw > -0.5f);

	// Monotonic along an axis
	float last = 0.0f;
	for (int i = 1; i <= 20; i++)
	{
		TouchControls_HandleFingerMotion(&state, &layout, kTouch, DIRECT, "", 1, rx, ry + travelY * (float) i / 20.0f);
		TouchControls_Evaluate(&state, &cfg, &layout);
		CHECK(state.output.pitch >= last);
		CHECK(state.output.pitch <= 1.0f);
		last = state.output.pitch;
	}
	CHECK(fabsf(last - 1.0f) < 0.001f);

	// Lifting recenters
	TouchControls_HandleFingerUp(&state, kTouch, 1);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(!state.stickFingerActive);
	CHECK(state.output.yaw == 0.0f && state.output.pitch == 0.0f);

	// A touch far from the fixed stick doesn't grab it...
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 2, 0.45f, 0.3f));
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(!state.stickFingerActive);

	// ...until the thumb slides onto it
	TouchControls_HandleFingerMotion(&state, &layout, kTouch, DIRECT, "", 2, rx, ry);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.stickFingerActive);
	TouchControls_HandleFingerUp(&state, kTouch, 2);

	// Stick and buttons work at the same time
	const TouchButtonSpec* fire = FindButton(&layout, kTouchControl_Fire);
	const TouchButtonSpec* jet = FindButton(&layout, kTouchControl_Jetpack);
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 3, rx + travelX, ry));
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 4,
										 LogicalToNormX(&layout, fire->cx), LogicalToNormY(&layout, fire->cy)));
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.yaw > 0.99f && state.output.fire && !state.output.jetpack);

	// A thumb can roll from fire onto the jetpack
	TouchControls_HandleFingerMotion(&state, &layout, kTouch, DIRECT, "", 4,
									 LogicalToNormX(&layout, jet->cx), LogicalToNormY(&layout, jet->cy));
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.yaw > 0.99f && !state.output.fire && state.output.jetpack);
	CHECK(state.stickFingerActive && state.stickFingerId == 3);
}

static void TestFloatingStick(void)
{
	TouchControllerState state;
	TouchLayout layout;
	TouchConfig cfg = kDefaultConfig;
	cfg.stickLayout = kTouchStick_Floating;
	TouchControls_Reset(&state);
	FlightLayout(&layout, &cfg, 853, 480, NULL);
	const TouchStickSpec* st = &layout.stick;
	CHECK(st->floating);

	// The stick centers where the thumb lands
	float lx = (st->zoneMinX + st->zoneMaxX) * 0.5f;
	float ly = (st->zoneMinY + st->zoneMaxY) * 0.5f;
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 1,
										 LogicalToNormX(&layout, lx), LogicalToNormY(&layout, ly)));
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.stickFingerActive);
	CHECK(fabsf(state.stickAnchorX - lx) < 0.01f && fabsf(state.stickAnchorY - ly) < 0.01f);
	CHECK(state.output.yaw == 0.0f && state.output.pitch == 0.0f);

	TouchControls_HandleFingerMotion(&state, &layout, kTouch, DIRECT, "", 1,
									 LogicalToNormX(&layout, lx + st->inputTravel), LogicalToNormY(&layout, ly));
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(fabsf(state.output.yaw - 1.0f) < 0.001f);
	TouchControls_HandleFingerUp(&state, kTouch, 1);

	// Near the screen edge the ring is pulled back inside its zone
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 2, 0.001f, 0.999f));
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.stickFingerActive);
	CHECK(state.stickAnchorX >= st->zoneMinX && state.stickAnchorY <= st->zoneMaxY);
	TouchControls_HandleFingerUp(&state, kTouch, 2);

	// The right half of the screen and the gauges at the top never grab it
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 3, 0.6f, 0.6f));
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 4, 0.1f, 0.02f));
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(!state.stickFingerActive);
}

/****************************/
/*    UPKEEP                */
/****************************/

static void TestContextSwitchDropsFingers(void)
{
	TouchControllerState state;
	TouchLayout flight, menu;
	TouchConfig cfg = kDefaultConfig;
	TouchControls_Reset(&state);
	FlightLayout(&flight, &cfg, 853, 480, NULL);
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Menu, &cfg, true, 0.0f, &menu);
	Reveal(&state, &cfg, &flight);

	// Holding pause opens the pause menu...
	const TouchButtonSpec* pause = FindButton(&flight, kTouchControl_Pause);
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &flight, kTouch, DIRECT, "", 1,
										 LogicalToNormX(&flight, pause->cx), LogicalToNormY(&flight, pause->cy)));
	TouchControls_Evaluate(&state, &cfg, &flight);
	CHECK(state.output.pause);

	// ...and that same finger clicks nothing in it
	TouchControls_Evaluate(&state, &cfg, &menu);
	CHECK(state.visible);
	CHECK(!state.output.pointerPressed && !state.output.uiBack);
	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
		CHECK(!state.fingers[i].active);

	// Resuming: a held stick doesn't survive either
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &menu, kTouch, DIRECT, "", 2, 0.5f, 0.5f));
	TouchControls_Evaluate(&state, &cfg, &flight);
	CHECK(!state.stickFingerActive && state.output.yaw == 0.0f);
}

// The frame loop syncs the context before handling the frame's touches, so a tap in
// the first frame after a menu opens (or closes) counts.
static void TestTapInFirstFrameAfterContextSwitch(void)
{
	TouchControllerState state;
	TouchLayout flight, menu;
	TouchConfig cfg = kDefaultConfig;
	TouchControls_Reset(&state);
	FlightLayout(&flight, &cfg, 853, 480, NULL);
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Menu, &cfg, true, 0.0f, &menu);
	Reveal(&state, &cfg, &flight);

	// Pause is still held when the pause menu opens...
	const TouchButtonSpec* pause = FindButton(&flight, kTouchControl_Pause);
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &flight, kTouch, DIRECT, "", 1,
										 LogicalToNormX(&flight, pause->cx), LogicalToNormY(&flight, pause->cy)));
	TouchControls_Evaluate(&state, &cfg, &flight);
	CHECK(state.output.pause);

	// ...and a menu tap in the menu's first frame still clicks
	TouchControls_SyncContext(&state, &menu);
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &menu, kTouch, DIRECT, "", 2, 0.5f, 0.6f));
	TouchControls_Evaluate(&state, &cfg, &menu);
	CHECK(state.output.pointerPressed);
	CHECK(state.output.pointerX == 0.5f && state.output.pointerY == 0.6f);
	TouchControls_HandleFingerUp(&state, kTouch, 1);		// the old pause finger lifting is harmless
	TouchControls_HandleFingerUp(&state, kTouch, 2);
	TouchControls_Evaluate(&state, &cfg, &menu);

	// Back in flight, the stick grabbed in the first frame steers right away
	TouchControls_SyncContext(&state, &flight);
	float stickX = LogicalToNormX(&flight, flight.stick.restX + flight.stick.inputTravel);
	float stickY = LogicalToNormY(&flight, flight.stick.restY);
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &flight, kTouch, DIRECT, "", 3, stickX, stickY));
	TouchControls_Evaluate(&state, &cfg, &flight);
	CHECK(state.stickFingerActive);
	CHECK(state.output.yaw != 0.0f);
}

static void TestGhostFingers(void)
{
	TouchControllerState state;
	TouchLayout layout;
	TouchConfig cfg = kDefaultConfig;
	TouchControls_Reset(&state);
	FlightLayout(&layout, &cfg, 853, 480, NULL);
	Reveal(&state, &cfg, &layout);

	const TouchButtonSpec* fire = FindButton(&layout, kTouchControl_Fire);
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 1,
										 LogicalToNormX(&layout, fire->cx), LogicalToNormY(&layout, fire->cy)));
	CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 2,
										 LogicalToNormX(&layout, layout.stick.restX), LogicalToNormY(&layout, layout.stick.restY)));

	// Finger 1 is still down, finger 2's lift event was lost
	TouchLiveFinger live[] = { { kTouch, 1 } };
	for (int frame = 0; frame < 3; frame++)
	{
		TouchControls_PruneMissingFingers(&state, live, 1, 3);
		TouchControls_Evaluate(&state, &cfg, &layout);
		CHECK(state.output.fire);
		CHECK(state.stickFingerActive);				// a few frames of grace
	}
	TouchControls_PruneMissingFingers(&state, live, 1, 3);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(state.output.fire);
	CHECK(!state.stickFingerActive);

	// Every finger gone: nothing stays pressed
	for (int frame = 0; frame < 5; frame++)
		TouchControls_PruneMissingFingers(&state, NULL, 0, 3);
	TouchControls_Evaluate(&state, &cfg, &layout);
	CHECK(!state.output.fire);
	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
		CHECK(!state.fingers[i].active);
}

static void TestTooManyFingers(void)
{
	TouchControllerState state;
	TouchLayout layout;
	TouchConfig cfg = kDefaultConfig;
	TouchControls_Reset(&state);
	FlightLayout(&layout, &cfg, 853, 480, NULL);
	Reveal(&state, &cfg, &layout);

	for (int i = 0; i < TOUCH_MAX_FINGERS + 5; i++)
		CHECK(TouchControls_HandleFingerDown(&state, &cfg, &layout, kTouch, DIRECT, "", 100 + i, 0.5f, 0.5f));
	TouchControls_Evaluate(&state, &cfg, &layout);

	// Lifts for fingers that never got a slot are harmless
	for (int i = 0; i < TOUCH_MAX_FINGERS + 5; i++)
		TouchControls_HandleFingerUp(&state, kTouch, 100 + i);
	TouchControls_Evaluate(&state, &cfg, &layout);
	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
		CHECK(!state.fingers[i].active);

	// Null arguments are tolerated
	TouchControls_Evaluate(NULL, &cfg, &layout);
	TouchControls_Evaluate(&state, &cfg, NULL);
	TouchControls_HandleFingerUp(NULL, kTouch, 1);
	CHECK(!TouchControls_HandleFingerDown(NULL, &cfg, &layout, kTouch, DIRECT, "", 1, 0.5f, 0.5f));
	TouchControls_ComputeLayout(853, 480, NULL, kTouchContext_Flight, &cfg, false, 0.0f, NULL);
}

int main(void)
{
	TestDeviceFiltering();
	TestLookHelpers();
	TestRevealAndHide();
	TestOffMode();
	TestFlightLayouts();
	TestMenuLayout();
	TestMenuPointer();
	TestBackButtonRevealDoesNotGoBack();
	TestFixedStick();
	TestFloatingStick();
	TestContextSwitchDropsFingers();
	TestTapInFirstFrameAfterContextSwitch();
	TestGhostFingers();
	TestTooManyFingers();

	printf("TouchControlsTests: all passed\n");
	return 0;
}
