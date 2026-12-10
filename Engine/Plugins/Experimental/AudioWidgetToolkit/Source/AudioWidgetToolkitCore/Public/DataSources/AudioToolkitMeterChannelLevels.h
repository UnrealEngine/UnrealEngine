// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DataProviders/AudioToolkitDataChannel.h"
#include "Interfaces/IAudioDataProviderHandle.h"
#include "UObject/NameTypes.h"

namespace UE::Audio::WidgetToolkit
{
	// One meter level and one held peak per channel, in the source's channel order. Each is 0..1, the envelope's linear amplitude.
	struct FAudioToolkitMeterChannelLevels
	{
		TArray<float> Levels;

		// Same length as Levels.
		TArray<float> Peaks;
	};

	// Identity for per-channel meter levels.
	template <>
	struct TAudioDataTypeId<FAudioToolkitMeterChannelLevels>
	{
		static FName Get()
		{
			static const FName Id(TEXT("AudioWidgetToolkit.MeterChannelLevels"));

			return Id;
		}
	};

	// The levels own their arrays, so a copy is safe.
	template <>
	struct TAudioDataChannelUsesDefault<FAudioToolkitMeterChannelLevels>
	{
	};
}
