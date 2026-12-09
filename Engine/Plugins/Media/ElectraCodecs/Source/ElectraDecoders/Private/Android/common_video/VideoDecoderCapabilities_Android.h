// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"

#include "common_video/VideoDecoderCommon_Android.h"

/**
 * What one of the device's video decoders is capable of.
 */
struct FElectraAndroidVideoCodecCapabilities
{
	struct FProfileLevel
	{
		int32 Profile = -1;			// -1 when the codec has no profile to gate on
		int32 Level = 0;			// 0 when unknown
		int32 Tier = 0;				// 0 = main tier, 1 = high tier (H.265 only)
		int32 BitDepth = 0;			// 0 when the profile already implies it (everything but AV1)
	};

	// Name of the decoder that would be used, for logging.
	FString DecoderName;
	// Profiles with the highest level supported for each combination of profile, tier and bit
	// depth. May be empty when the decoder does not advertise anything we recognize, in which
	// case no profile gating is possible.
	TArray<FProfileLevel> ProfileLevels;
	int32 MinWidth = 0;
	int32 MinHeight = 0;
	int32 MaxWidth = 0;
	int32 MaxHeight = 0;
	int32 WidthAlignment = 1;
	int32 HeightAlignment = 1;
	int32 MaxFrameRate = 0;
	int64 MaxPixelsPerSecond = 0;
	bool bIsAvailable = false;
	bool bIsAdaptive = false;
	bool bIsSecure = false;
	bool bIsSoftwareOnly = false;
};


namespace ElectraAndroidVideoCodecCapabilities
{
	/**
	 * Asks the device what video decoders it has and what they can do, and remembers the answer.
	 * Enumerating the codec list is expensive and the answer cannot change while the process is
	 * alive, so this is meant to be called once from module startup. Calling it again does nothing.
	 */
	void Startup();

	/**
	 * Releases the cached capabilities.
	 */
	void Shutdown();

	/**
	 * Returns whether the device could be asked about its decoders at all, and if so sets
	 * OutCapabilities to what its decoder for the given codec is capable of.
	 *
	 * Note that these are two separate answers and both have to be looked at:
	 *   false                            - nothing is known and nothing may be ruled out.
	 *   true with OutCapabilities null   - the device has no decoder for this codec.
	 *   true with OutCapabilities set    - this is what that decoder can do.
	 */
	bool Get(const FElectraAndroidVideoCodecCapabilities*& OutCapabilities, EElectraAndroidVideoCodec InCodec);
}
