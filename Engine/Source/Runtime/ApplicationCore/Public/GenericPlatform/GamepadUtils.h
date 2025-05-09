// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreFwd.h"
#include "CoreTypes.h"

/**
 * Properties and functions for a trigger's Dyanamic Release DeadZone.
 */
struct FDynamicReleaseDeadZone
{
public:
	FDynamicReleaseDeadZone()
	{
		RefreshSettings();
	}

	APPLICATIONCORE_API void RefreshSettings();

	APPLICATIONCORE_API void OverrideDeadZone(const float InDeadZone);

	bool IsDynamicReleaseEnabled() const;

	APPLICATIONCORE_API bool IsPressed(const uint8 TriggerAnalog, const uint8 PreviousTriggerAnalog);

	APPLICATIONCORE_API bool IsPressed(const uint8 TriggerAnalog, const uint8 PreviousTriggerAnalog, const bool bIsSimplePressed, const bool bPreviousSimplePressed);

protected:
	float DeadZone = 1.0f;
	bool bHasOverride = false;
	uint8 TriggerThreshold = 0;
};
