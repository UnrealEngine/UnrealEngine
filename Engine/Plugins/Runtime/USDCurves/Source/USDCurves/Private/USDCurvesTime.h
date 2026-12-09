// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/FrameRate.h"
#include "Misc/Timecode.h"
#include "USDCurvesTypes.h"

namespace UE::USDCurves::Time
{
	/** A time in seconds as ticks at the mapping's tick resolution, rounded to a whole tick. */
	double SecondsToTicks(double Seconds, const FTimeMapping& Mapping);

	/** Whole ticks as seconds: the closest double. */
	double TicksToSeconds(double Ticks, const FTimeMapping& Mapping);

	/** A time code as ticks, rounded to a whole tick. */
	double TimeCodeToTicks(double TimeCode, const FTimeMapping& Mapping);

	/** The time code of a key at a time in seconds: its whole tick, as a time code. */
	double KeyTimeCode(double Seconds, const FTimeMapping& Mapping);

	/** The time code of a time in seconds, not rounded to a tick. */
	double SecondsToTimeCode(double Seconds, const FTimeMapping& Mapping);

	/** The seconds of a time code, not rounded to a tick. */
	double TimeCodeToSeconds(double TimeCode, const FTimeMapping& Mapping);

	/**
	 * "HH:MM:SS:FF", with ";" before the frames for drop frame, then a nonzero subframe as a decimal fraction with the fewest significant digits
	 * that read back as the same float ("01:02:03:04.5"). A timecode with a negative field has a leading "-" and every field's absolute value
	 * ("-00:00:01:05").
	 */
	FString FormatTimecode(const FTimecode& Timecode);

	/** Reads what FormatTimecode writes, a leading "-" negating every field; false for anything else. */
	bool ParseTimecode(const FString& Text, FTimecode& OutTimecode);

	/** "Numerator/Denominator". */
	FString FormatRate(const FFrameRate& Rate);

	/** Reads "Numerator/Denominator", both whole numbers above zero. */
	bool ParseRate(const FString& Text, FFrameRate& OutRate);
}
