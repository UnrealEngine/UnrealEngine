// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Utils/AudioToolkitAxisGridUtils.h"

#include "Math/UnrealMathUtility.h"
#include "Settings/AudioToolkitAxisGridWidgetSettings.h"

namespace UE::Audio::WidgetToolkit
{
	void AxisGridUtils::BuildMinorRatios(const TArray<float>& InMajorRatios, int32 InNumMinorDivisions, float InMinMinorGap, TArray<float>& OutMinorRatios)
	{
		OutMinorRatios.Reset();

		// Clamp here too: the settings ClampMax metadata only bounds the editor spinbox, not Blueprint/C++ callers.
		const int32 NumMinorDivisions = FMath::Min(InNumMinorDivisions, AxisGridWidgetSettingsDefaults::MaxMinorDivisions);

		if (InMajorRatios.Num() < 2 || NumMinorDivisions < 2)
		{
			return;
		}

		const float MinMinorGap = FMath::Max(InMinMinorGap, UE_KINDA_SMALL_NUMBER);

		// Steps InFirstStep..InLastStep of InMinorGap from InOrigin, skipping the steps that land where a major would.
		const auto AddCarriedMinors = [&OutMinorRatios, NumMinorDivisions](float InOrigin, float InMinorGap, int32 InFirstStep, int32 InLastStep)
		{
			for (int32 Step = InFirstStep; Step <= InLastStep; ++Step)
			{
				if (Step % NumMinorDivisions == 0)
				{
					continue;
				}

				OutMinorRatios.Add(FMath::Clamp(InOrigin + static_cast<float>(Step) * InMinorGap, 0.0f, 1.0f));
			}
		};

		// The outer gaps are taken between distinct majors, so a major repeated at an edge does not leave that edge bare.
		const int32 LastIndex = InMajorRatios.Num() - 1;
		int32 FirstGapEnd = 1;

		while (FirstGapEnd < LastIndex && InMajorRatios[FirstGapEnd] <= InMajorRatios[0])
		{
			++FirstGapEnd;
		}

		int32 LastGapStart = LastIndex - 1;

		while (LastGapStart > 0 && InMajorRatios[LastGapStart] >= InMajorRatios[LastIndex])
		{
			--LastGapStart;
		}

		// Before the first major, carried on at the first gap's spacing.
		const float FirstMinorGap = (InMajorRatios[FirstGapEnd] - InMajorRatios[0]) / static_cast<float>(NumMinorDivisions);

		if (FirstMinorGap >= MinMinorGap)
		{
			AddCarriedMinors(InMajorRatios[0], FirstMinorGap, FMath::CeilToInt((0.0f - InMajorRatios[0]) / FirstMinorGap - UE_KINDA_SMALL_NUMBER), -1);
		}

		// Each gap is subdivided on its own, so unevenly spaced majors keep their minors inside their gaps.
		for (int32 Index = 1; Index < InMajorRatios.Num(); ++Index)
		{
			const float MinorGap = (InMajorRatios[Index] - InMajorRatios[Index - 1]) / static_cast<float>(NumMinorDivisions);

			if (MinorGap < MinMinorGap)
			{
				continue;
			}

			AddCarriedMinors(InMajorRatios[Index - 1], MinorGap, 1, NumMinorDivisions - 1);
		}

		// After the last major, carried on at the last gap's spacing.
		const float LastMajor = InMajorRatios[LastIndex];
		const float LastMinorGap = (LastMajor - InMajorRatios[LastGapStart]) / static_cast<float>(NumMinorDivisions);

		if (LastMinorGap >= MinMinorGap)
		{
			AddCarriedMinors(LastMajor, LastMinorGap, 1, FMath::FloorToInt((1.0f - LastMajor) / LastMinorGap + UE_KINDA_SMALL_NUMBER));
		}
	}
}
