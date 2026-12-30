//
// OGL_RefreshRate.c
// See ogl_refresh_rate.h.
//

#include "ogl_refresh_rate.h"

static int SnapNearStandardRefreshTier(int hz)
{
	static const int kStandardTiers[] = {30, 40, 48, 60, 72, 75, 80, 90, 120, 144, 165, 240};
	const int numTiers = (int)(sizeof(kStandardTiers) / sizeof(kStandardTiers[0]));
	int bestTier = hz;
	int bestDiff = 4;		// snap only when within <= 3 Hz of the closest tier

	for (int i = 0; i < numTiers; i++)
	{
		int diff = hz - kStandardTiers[i];
		if (diff < 0)
			diff = -diff;
		if (diff < bestDiff)
		{
			bestDiff = diff;
			bestTier = kStandardTiers[i];
		}
	}

	return bestTier;
}

static int FloorToDivisorCadence(int grantedHz, int measuredHz)
{
	// Floor to the highest integer divisor of grantedHz (d >= 2, e.g.
	// 120 -> 60 -> 40 -> 30; 60 -> 30; 90 -> 45 -> 30) that the device
	// sustains within a 5% measurement jitter margin, so frames present evenly.
	for (int d = 2; d <= 8; d++)
	{
		if (grantedHz % d != 0)
			continue;
		int candidate = grantedHz / d;
		if (candidate < 30)
			break;
		if (measuredHz * 100 >= candidate * 95)
			return candidate;
	}
	return 30;
}

int OGL_SelectAchievedRefreshRate(int displayMaxHz, int displayLinkHz, int measuredSwapHz)
{
	int effectiveHz = 60;

	if (displayLinkHz > 0)
		effectiveHz = SnapNearStandardRefreshTier(displayLinkHz);
	else if (displayMaxHz > 0)
		effectiveHz = SnapNearStandardRefreshTier(displayMaxHz);

	if (displayMaxHz > 0)
	{
		int snappedMax = SnapNearStandardRefreshTier(displayMaxHz);
		if (effectiveHz > snappedMax)
			effectiveHz = snappedMax;
	}

	// Allow a ~7% jitter band below the OS-granted cadence so minor swap-timing
	// noise around 113-120 Hz stays at 120 Hz without flipping. When sustained
	// presentation falls below that band, floor to an integer divisor of
	// effectiveHz so frames are presented evenly without 1/2-refresh judder.
	if (measuredSwapHz > 0 && measuredSwapHz * 100 < effectiveHz * 93)
	{
		int floored = FloorToDivisorCadence(effectiveHz, measuredSwapHz);
		if (floored < effectiveHz)
			effectiveHz = floored;
	}

	// The documented floor: a display link slower than 30 Hz (an adaptive display
	// idling, say) mustn't drag the reported rate below it
	return effectiveHz >= 30 ? effectiveHz : 30;
}
