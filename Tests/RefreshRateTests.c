//
// RefreshRateTests.c
// Unit tests for OGL_SelectAchievedRefreshRate (iOS ANGLE frame pacing).
//

#include "ogl_refresh_rate.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK_EQ(actual, expected)															\
	do {																					\
		int _a = (actual), _e = (expected);													\
		if (_a != _e) {																		\
			fprintf(stderr, "FAIL %s:%d: %s == %d, expected %d\n", __FILE__, __LINE__, #actual, _a, _e);	\
			exit(1);																		\
		}																					\
	} while (0)

int main(void)
{
	// Nothing known: assume 60
	CHECK_EQ(OGL_SelectAchievedRefreshRate(0, 0, 0), 60);

	// ProMotion running flat out
	CHECK_EQ(OGL_SelectAchievedRefreshRate(120, 120, 120), 120);
	CHECK_EQ(OGL_SelectAchievedRefreshRate(120, 120, 0), 120);

	// Timing noise near a standard tier snaps to it
	CHECK_EQ(OGL_SelectAchievedRefreshRate(120, 118, 0), 120);
	CHECK_EQ(OGL_SelectAchievedRefreshRate(0, 59, 0), 60);
	CHECK_EQ(OGL_SelectAchievedRefreshRate(61, 0, 0), 60);
	CHECK_EQ(OGL_SelectAchievedRefreshRate(0, 0, 0), 60);

	// Swap jitter inside the ~7% band keeps the granted rate
	CHECK_EQ(OGL_SelectAchievedRefreshRate(120, 120, 113), 120);
	CHECK_EQ(OGL_SelectAchievedRefreshRate(60, 60, 57), 60);

	// Low Power Mode: the OS grants 60 on a 120 Hz panel
	CHECK_EQ(OGL_SelectAchievedRefreshRate(120, 60, 60), 60);

	// The display link can't exceed what the panel can show
	CHECK_EQ(OGL_SelectAchievedRefreshRate(60, 120, 0), 60);

	// Falling behind floors to an even divisor of the granted rate, not a judder-y in-between
	CHECK_EQ(OGL_SelectAchievedRefreshRate(120, 120, 100), 60);
	CHECK_EQ(OGL_SelectAchievedRefreshRate(120, 120, 58), 60);		// within 5% of 60
	CHECK_EQ(OGL_SelectAchievedRefreshRate(120, 120, 50), 40);
	CHECK_EQ(OGL_SelectAchievedRefreshRate(120, 120, 35), 30);
	CHECK_EQ(OGL_SelectAchievedRefreshRate(60, 60, 45), 30);
	CHECK_EQ(OGL_SelectAchievedRefreshRate(90, 90, 50), 45);

	// Never below 30
	CHECK_EQ(OGL_SelectAchievedRefreshRate(120, 120, 5), 30);

	// A display link slower than 30 Hz (e.g. an idling adaptive display) still
	// reports the documented 30 Hz minimum
	CHECK_EQ(OGL_SelectAchievedRefreshRate(120, 24, 0), 30);
	CHECK_EQ(OGL_SelectAchievedRefreshRate(120, 24, 5), 30);
	CHECK_EQ(OGL_SelectAchievedRefreshRate(24, 0, 0), 30);
	CHECK_EQ(OGL_SelectAchievedRefreshRate(60, 60, 1), 30);

	printf("RefreshRateTests: all passed\n");
	return 0;
}
