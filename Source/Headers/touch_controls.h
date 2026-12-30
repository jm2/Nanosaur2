//
// touch_controls.h
// Layout, direct-touch device filtering and finger state machine for the
// on-screen flight controls. Kept free of GL and window code so the unit
// tests can drive every path.
//
// Coordinates: the overlay is laid out in the game's 2D logical space
// (480 units tall on widescreens, at least 640 wide), centered on the
// screen: x in [-w/2, +w/2], y in [-h/2, +h/2], y pointing down.
//

#pragma once

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TOUCH_MAX_FINGERS			10
#define TOUCH_MAX_LAYOUT_BUTTONS	8

typedef enum
{
	kTouchOverlayMode_Auto = 0,		// hidden until a direct touchscreen is touched; hides again on other input
	kTouchOverlayMode_Off = 1,		// no flight controls; menus still accept taps so touch-only devices can't get stuck
	NUM_TOUCH_OVERLAY_MODES
} TouchOverlayMode;

typedef enum
{
	kTouchStick_Fixed = 0,			// stick sits in the lower-left corner
	kTouchStick_Floating = 1,		// stick centers wherever the left thumb lands
	NUM_TOUCH_STICK_LAYOUTS
} TouchStickLayout;

typedef enum
{
	kTouchOpacity_Low = 0,
	kTouchOpacity_Medium = 1,
	kTouchOpacity_High = 2,
	NUM_TOUCH_OPACITY_LEVELS
} TouchOpacityLevel;

typedef enum
{
	kTouchScale_Small = 0,
	kTouchScale_Medium = 1,
	kTouchScale_Large = 2,
	NUM_TOUCH_SCALE_LEVELS
} TouchScaleLevel;

typedef enum
{
	kTouchContext_Menu = 0,			// menus and story screens: taps drive the menu pointer
	kTouchContext_Flight = 1,		// flying a level: stick + action buttons
} TouchContext;

typedef enum
{
	kTouchControl_None = 0,
	kTouchControl_Back,
	kTouchControl_Fire,
	kTouchControl_Jetpack,
	kTouchControl_Drop,
	kTouchControl_NextWeapon,
	kTouchControl_Camera,
	kTouchControl_Pause,
	NUM_TOUCH_CONTROLS
} TouchControlId;

typedef struct
{
	uint8_t		overlayMode;		// TouchOverlayMode
	uint8_t		stickLayout;		// TouchStickLayout
	uint8_t		opacity;			// TouchOpacityLevel
	uint8_t		scale;				// TouchScaleLevel
} TouchConfig;

// Safe-area insets as fractions [0, 0.4] of the window size.
typedef struct
{
	float		left;
	float		right;
	float		top;
	float		bottom;
} TouchSafeInsets;

typedef struct
{
	TouchControlId	control;
	float			cx;
	float			cy;
	float			diameter;
	float			hitRadius;
} TouchButtonSpec;

typedef struct
{
	bool		enabled;
	bool		floating;
	float		restX;
	float		restY;
	float		ringDiameter;
	float		nubDiameter;
	float		maxTravel;			// how far the drawn nub can move from the ring's center
	float		inputTravel;		// thumb travel for full deflection (>= maxTravel)
	float		claimRadius;		// fixed stick: how close to the ring a touch must land
	float		zoneMinX;			// floating stick: where the ring may be anchored
	float		zoneMaxX;
	float		zoneMinY;
	float		zoneMaxY;
} TouchStickSpec;

typedef struct
{
	TouchContext	context;
	float			logicalWidth;
	float			logicalHeight;
	float			safeLeft;
	float			safeRight;
	float			safeTop;
	float			safeBottom;
	TouchStickSpec	stick;
	int				numButtons;
	TouchButtonSpec	buttons[TOUCH_MAX_LAYOUT_BUTTONS];
} TouchLayout;

typedef struct
{
	SDL_TouchID		touchId;
	SDL_FingerID	fingerId;
} TouchLiveFinger;

typedef struct
{
	SDL_TouchID		touchId;
	SDL_FingerID	id;
	float			normX;
	float			normY;
	bool			active;
	bool			showOnly;		// this touch revealed the hidden overlay: it presses no button until lifted
	int				ghostFrames;
} TouchFingerSlot;

typedef struct
{
	float		yaw;				// [-1, +1], + = right
	float		pitch;				// [-1, +1], + = thumb pulled down (same sign as a gamepad's left stick Y)
	bool		fire;
	bool		jetpack;
	bool		drop;
	bool		nextWeapon;
	bool		camera;
	bool		pause;
	bool		uiBack;

	bool		pointerActive;		// menu context: a finger is (or just was) driving the menu pointer
	bool		pointerPressed;		// ...and is pressing (also true for one frame after a quick tap)
	float		pointerX;			// normalized window coordinates of the pointer
	float		pointerY;
} TouchOutputState;

typedef struct
{
	bool				visible;
	bool				stickFingerActive;
	SDL_TouchID			stickTouchId;
	SDL_FingerID		stickFingerId;
	float				stickAnchorX;
	float				stickAnchorY;
	float				stickX;				// raw stick deflection, [-1, +1] on each axis
	float				stickY;
	bool				pointerFingerActive;
	SDL_TouchID			pointerTouchId;
	SDL_FingerID		pointerFingerId;
	bool				pointerHasPosition;
	bool				pointerTapLatched;	// pointer finger went down and up between two evaluations
	float				pointerX;
	float				pointerY;
	float				mouseMotionAccum;
	TouchContext		lastContext;
	TouchFingerSlot		fingers[TOUCH_MAX_FINGERS];
	bool				controlPressed[NUM_TOUCH_CONTROLS];
	bool				latchedControlPressed[NUM_TOUCH_CONTROLS];
	TouchOutputState	output;
} TouchControllerState;

void TouchControls_Reset(TouchControllerState* state);
void TouchControls_ClearFingers(TouchControllerState* state);
void TouchControls_Hide(TouchControllerState* state);

// True only for real direct touchscreens: rejects mouse/pen-synthesized touch,
// trackpads and controller touchpads (Steam Controller, DualSense...).
bool TouchControls_IsDirectTouchDeviceAllowed(SDL_TouchID touchID, SDL_TouchDeviceType deviceType, const char* deviceName);

float TouchControls_GetOpacityAlpha(uint8_t opacityLevel, bool pressed);
float TouchControls_GetScaleMultiplier(uint8_t scaleLevel);

// Large on phones, Medium on tablets, Chromebooks and computers.
uint8_t TouchControls_ResolveDefaultScale(bool isMobilePlatform, bool isTabletOrDesktopFormFactor);
uint8_t TouchControls_GetDefaultScale(void);

// Lay out every control for a context. Drawing and hit-testing both use this
// layout, so what you see is exactly what you can press.
// showMenuBack: in the menu context, whether a Back button is offered.
// menuTopReserve: logical units kept free at the top of a menu (the HUD, in the pause menu).
void TouchControls_ComputeLayout(float logicalWidth, float logicalHeight,
								 const TouchSafeInsets* insets,
								 TouchContext context,
								 const TouchConfig* config,
								 bool showMenuBack,
								 float menuTopReserve,
								 TouchLayout* outLayout);

// Finger down on a touch device. Shows the overlay (in Auto mode) if the
// device is a direct touchscreen. Returns true if the touch was accepted.
bool TouchControls_HandleFingerDown(TouchControllerState* state, const TouchConfig* config, const TouchLayout* layout,
									SDL_TouchID touchID, SDL_TouchDeviceType deviceType, const char* deviceName,
									SDL_FingerID fingerID, float normX, float normY);

// Motion of a finger that is already tracked. Never shows a hidden overlay.
void TouchControls_HandleFingerMotion(TouchControllerState* state, const TouchLayout* layout,
									  SDL_TouchID touchID, SDL_TouchDeviceType deviceType, const char* deviceName,
									  SDL_FingerID fingerID, float normX, float normY);

void TouchControls_HandleFingerUp(TouchControllerState* state, SDL_TouchID touchID, SDL_FingerID fingerID);

// Keyboard, gamepad or a real mouse click: hide the overlay right away.
void TouchControls_HandleOtherDeviceInput(TouchControllerState* state);

// Real (not touch-synthesized) mouse motion: hide once the movement is deliberate.
void TouchControls_HandleMouseMotion(TouchControllerState* state, float dx, float dy);

// Forget fingers that SDL no longer reports for more than maxGhostFrames evaluations.
void TouchControls_PruneMissingFingers(TouchControllerState* state, const TouchLiveFinger* liveFingers,
									   int numLiveFingers, int maxGhostFrames);

// Turn the tracked fingers into this frame's output.
void TouchControls_Evaluate(TouchControllerState* state, const TouchConfig* config, const TouchLayout* layout);

// Call at the start of a frame, after refreshing the layout and before handling the
// frame's touch events: if the context changed (flight <-> menu), drop the fingers
// held over from the old context now, so a finger that goes down this frame survives.
void TouchControls_SyncContext(TouchControllerState* state, const TouchLayout* layout);

#ifdef __cplusplus
}
#endif
