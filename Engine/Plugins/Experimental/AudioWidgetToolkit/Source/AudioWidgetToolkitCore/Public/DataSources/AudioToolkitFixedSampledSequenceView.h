// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Interfaces/IAudioDataProviderHandle.h"

namespace UE::Audio::WidgetToolkit
{
	struct FAudioToolkitFixedSampledSequenceView
	{
		TArrayView<const float> SampleData;
		uint32 NumDimensions = 0;
		uint32 SampleRate = 0;
	};

	// Identity for a fixed interleaved-samples sequence view.
	template <>
	struct TAudioDataTypeId<FAudioToolkitFixedSampledSequenceView>
	{
		static FName Get()
		{
			static const FName Id(TEXT("AudioWidgetToolkit.SampledSequence"));

			return Id;
		}
	};
}
