// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DataSources/AudioToolkitFixedSampledSequenceView.h"

namespace UE::Audio::WidgetToolkit::Tests
{
	inline TArray<float> MakeRamp(const int32 InNumSamples, const float InFirstValue = 0.0f)
	{
		TArray<float> Ramp;
		Ramp.Reserve(InNumSamples);

		for (int32 Index = 0; Index < InNumSamples; ++Index)
		{
			Ramp.Add(InFirstValue + static_cast<float>(Index) * 0.1f);
		}

		return Ramp;
	}

	inline FAudioToolkitFixedSampledSequenceView MakeView(const TArrayView<const float> InSamples, const uint32 InNumDimensions = 2, const uint32 InSampleRate = 48000)
	{
		FAudioToolkitFixedSampledSequenceView View;
		View.SampleData = InSamples;
		View.NumDimensions = InNumDimensions;
		View.SampleRate = InSampleRate;

		return View;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
