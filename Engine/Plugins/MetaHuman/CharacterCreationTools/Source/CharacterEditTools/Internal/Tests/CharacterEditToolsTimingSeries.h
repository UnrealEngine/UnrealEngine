// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"

#if WITH_DEV_AUTOMATION_TESTS

#define UE_API CHARACTEREDITTOOLS_API

namespace UE::CharacterEditTools::Tests
{
	/** Median of InValues (mean of the two middle values for an even count); -1 when empty. */
	UE_API double Median(TConstArrayView<double> InValues);

	/** Nearest-rank percentile of InValues for InFraction in [0, 1]; -1 when empty. */
	UE_API double Percentile(TConstArrayView<double> InValues, double InFraction);

	/** Timing samples (ms) of one benchmark measurement. Statistics of an empty series are -1, the "not measured" value reports print as n/a. */
	class FTimingSeries
	{
	public:
		/** Adds InValue unless it is negative: a negative timing means the sample was not measured. */
		UE_API void Add(double InValue);

		/** Adds InValue even when it is negative, for series of differences between timings. */
		UE_API void AddUnfiltered(double InValue);

		UE_API bool IsEmpty() const;
		UE_API int32 Num() const;
		UE_API TConstArrayView<double> GetValues() const;

		UE_API double Median() const;
		UE_API double Percentile(double InFraction) const;
		UE_API double P95() const;
		UE_API double Min() const;
		UE_API double Max() const;

	private:
		TArray<double> Values;
	};
}

#undef UE_API

#endif // WITH_DEV_AUTOMATION_TESTS
