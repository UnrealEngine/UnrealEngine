// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Model/AIAwarenessTimeline.h"

/** Colors shared by the map, the panel and the timing tracks, so one stimulus or alert level reads the same everywhere. */
namespace UE::AIAwarenessInsights::Colors
{
	inline constexpr FLinearColor Heard(0.25f, 0.55f, 1.0f);
	inline constexpr FLinearColor Unheard(0.5f, 0.5f, 0.5f);
	inline constexpr FLinearColor Sight(1.0f, 0.35f, 0.1f);
	inline constexpr FLinearColor IgnoredStimulus(0.5f, 0.5f, 0.5f);
	/** Awareness one NPC (or group) passed to another, and NPCs reporting threats to their group. */
	inline constexpr FLinearColor Shared(0.7f, 0.35f, 1.0f);
	inline constexpr FLinearColor Meter(0.7f, 0.7f, 1.0f);
	inline constexpr FLinearColor Neutral(0.85f, 0.85f, 0.85f);

	/** Alert level colors by the level's Order in the AlertLevel name table; higher orders use the last one. */
	inline constexpr FLinearColor AlertLevelsByOrder[] =
	{
		FLinearColor(0.6f, 0.6f, 0.6f),
		FLinearColor(1.0f, 0.9f, 0.0f),
		FLinearColor(1.0f, 0.55f, 0.0f),
		FLinearColor(1.0f, 0.1f, 0.1f)
	};

	inline FLinearColor GetAlertLevelColorByOrder(uint8 Order)
	{
		return AlertLevelsByOrder[FMath::Min(static_cast<int32>(Order), static_cast<int32>(UE_ARRAY_COUNT(AlertLevelsByOrder)) - 1)];
	}

	inline FLinearColor GetAlertLevelColor(const FAIAwarenessTimeline& Timeline, uint8 Level)
	{
		return GetAlertLevelColorByOrder(Timeline.GetOrder(NameDomains::AlertLevel, Level));
	}
}
