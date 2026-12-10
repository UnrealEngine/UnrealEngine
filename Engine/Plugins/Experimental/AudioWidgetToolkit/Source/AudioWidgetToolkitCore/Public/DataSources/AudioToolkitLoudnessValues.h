// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataProviders/AudioToolkitDataChannel.h"
#include "Interfaces/IAudioDataProviderHandle.h"
#include "Math/Interval.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

namespace UE::Audio::WidgetToolkit
{
	// Loudness of a stream of samples, as Audio Insights shows it for the main submix. A default-constructed value is the
	// empty result: the stream started over or ended, so a display clears. A value that cannot be measured yet, or that
	// silence takes to minus infinity, is unset.
	struct FAudioToolkitLoudnessValues
	{
		// Seconds of audio analyzed since the analysis started over.
		float AnalysisTimeSeconds = 0.0f;

		// LUFS over the last 400 ms.
		TOptional<float> MomentaryLoudness;

		// LUFS over the last 3 seconds, or over the audio analyzed so far when that is shorter.
		TOptional<float> ShortTermLoudness;

		// Gated LUFS (ITU-R BS.1770) over the last 30 minutes.
		TOptional<float> IntegratedLoudness;

		// Loudness range (EBU Tech 3342) in LUFS, as its lower and upper bounds.
		TOptional<FFloatInterval> LoudnessRange;

		// dBTP: the highest true peak of the samples delivered with these values. A cross-thread receiver sees only the latest.
		TOptional<float> TruePeakDb;
	};

	// Identity for loudness values.
	template <>
	struct TAudioDataTypeId<FAudioToolkitLoudnessValues>
	{
		static FName Get()
		{
			static const FName Id("AudioWidgetToolkit.LoudnessValues");

			return Id;
		}
	};

	// The values own everything they hold, so a copy is safe.
	template <>
	struct TAudioDataChannelUsesDefault<FAudioToolkitLoudnessValues>
	{
	};
}
