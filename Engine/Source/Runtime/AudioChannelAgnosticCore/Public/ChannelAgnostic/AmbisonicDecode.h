// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Vector2D.h"

namespace Audio
{
	// Mode-matching decode: the pseudo-inverse of the layout's AmbiX encode matrix, so encode then decode to the same layout
	// is identity when the order can tell every speaker apart. Horizontal layouts only get 2 * Order + 1 usable channels.
	// Directions it can't resolve are dropped, keeping gains bounded. Directions are as for ComputeAmbiXChannelGains, and
	// OutGains is one row of channels per speaker. Too slow (~100us) to call uncached on the audio thread.
	AUDIOCHANNELAGNOSTICCORE_API void ComputeAmbiXModeMatchingDecodeGains(const int32 Order, TConstArrayView<FVector2f> SpeakerDirections, TArrayView<float> OutGains);
}
