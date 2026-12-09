// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StaticArray.h"
#include "CoreTypes.h"
#include "UObject/NameTypes.h"

/** Fixed series shared by navigation recording and its playback tools; Metrics events send values in this order. */
enum class ENavigationHistogramMetric : uint8
{
	DroppedRecords,
	Count
};

namespace UE::Navigation
{
	inline constexpr int32 HistogramMetricCount = static_cast<int32>(ENavigationHistogramMetric::Count);
	using FHistogramValues = TStaticArray<double, HistogramMetricCount>;

	/** Returns the stable series name shown by playback tools; Count returns NAME_None. */
	NAVIGATIONINSIGHTSRUNTIME_API FName GetHistogramMetricName(ENavigationHistogramMetric Metric);
}
