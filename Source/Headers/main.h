//
// main.h
//

#pragma once

enum
{
	LEVEL_NUM_ADVENTURE1 = 0,
	LEVEL_NUM_ADVENTURE2,
	LEVEL_NUM_ADVENTURE3,

	LEVEL_NUM_RACE1,
	LEVEL_NUM_RACE2,
	LEVEL_NUM_BATTLE1,
	LEVEL_NUM_BATTLE2,
	LEVEL_NUM_FLAG1,
	LEVEL_NUM_FLAG2,

	NUM_LEVELS
};


enum
{
	BIOME_FOREST,
	BIOME_DESERT,
	BIOME_SWAMP,
	NUM_BIOMES
};


  	/* NANO VS. NANO MODES */

enum
{
	VS_MODE_NONE = 0,
	VS_MODE_RACE,
	VS_MODE_BATTLE,
	VS_MODE_CAPTURETHEFLAG
};




		/* COMMAND LINE */

#define MAX_SMOKE_TOUCH_TAPS	16

typedef struct
{
	int			frame;					// input frame on which the finger goes down
	int			holdFrames;				// input frames until it lifts
	float		x;						// normalized window coordinates
	float		y;
	char		target[12];				// if set, a control to tap instead (see --smoke-touch-tap)
} SmokeTouchTap;

typedef struct
{
	int			bootToLevel;			// 1-based adventure level to boot straight into (0 = normal boot)
	int			smokeTestFrames;		// quit after this many frames (in-level frames with --level, else any screen; 0 = run normally)
	char		smokeScreenshotPath[512];	// save the last smoke-test frame here (BMP)
	char		smokeTouchPreview[16];	// force the touch overlay on for screenshots: "fixed", "floating" or "menu"
	int			vsyncOverride;			// -2 = use prefs, else 0/1
	int			numSmokeTouchTaps;
	SmokeTouchTap smokeTouchTaps[MAX_SMOKE_TOUCH_TAPS];	// scripted touchscreen taps for smoke tests
} CommandLineOptions;

extern CommandLineOptions gCommandLine;


//=================================================


void GameMain(void);
extern	void ToolBoxInit(void);
void MoveEverything(void);
void InitDefaultPrefs(void);
void StartLevelCompletion(float coolDownTimer);
Boolean PrimeTimeDemoSpline(long splineNum, SplineItemType *itemPtr);

void LoadGlobalAssets(void);
void DisposeGlobalAssets(void);
