// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/Vector2D.h"
#include "TypeFamily/ChannelTypeFamily.h"

namespace Audio::ChannelAgnosticTranscoder
{
	// CAT azimuth is + right; the SH calculator takes radians, + left.
	FVector2f GetAmbiXDirection(const FDiscreteChannelTypeFamily::FSpeaker& InSpeaker);

	// One row per layout channel, LFE silent. Cached because wave players re-resolve on the audio thread. Thread safe.
	TArray<TArray<float>> GetAmbisonicDecodeGains(const int32 InOrder, const FDiscreteChannelTypeFamily& InLayout);
}
