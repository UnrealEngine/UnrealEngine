// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "SLoPS/SLoPSTypes.h"
#include "Containers/ArrayView.h"

/**
 * SLoPS algorithm core: classifies one captured stream as Increasing, NonIncreasing or Discarded.
 * No I/O. Classify() reads only the record and the config, so the same input always gives the same result.
 */

enum class ESLoPSStreamTrend : uint8
{
	Increasing		/*type-I*/,
	NonIncreasing	/*type-N*/,
	Discarded
};

enum class ESLoPSDiscardReason : uint8
{
	None,
	TooFewPackets,
	SenderSpacing,
	ExcessiveLoss
};

struct FSLoPSTrendResult
{
	ESLoPSStreamTrend Trend = ESLoPSStreamTrend::Discarded;
	ESLoPSDiscardReason DiscardReason = ESLoPSDiscardReason::None;
	float PCT = 0.0f;
	float PDT = 0.0f;
	float LossRate = 0.0f;
};

struct FSLoPSTrendAnalyzer
{
	// 1. sort by Seq, drop duplicates
	// 2. sender-spacing check (context-switch detection): discard if too many gaps deviate from T
	// 3. relative OWD_k = ReceiveTimeUs_k - SenderTimeUs_k   (constant clock offset cancels)
	// 4. Gamma = floor(sqrt(n)) groups of Gamma consecutive OWDs -> median per group
	// 5. PCT and PDT over the medians
	// 6. Increasing if PCT > PCTThreshold || PDT > PDTThreshold
	static FSLoPSTrendResult Classify(const FSLoPSStreamRecord& Record, const FSLoPSLimits& Limits);

	// Exposed for unit tests
	static TArray<double> ComputeGroupMedians(TConstArrayView<double> OWDs);
	static float ComputePCT(TConstArrayView<double> Medians);
	static float ComputePDT(TConstArrayView<double> Medians);
};
