// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/CharacterEditToolsTimingSeries.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Sort.h"
#include "Math/UnrealMathUtility.h"

namespace UE::CharacterEditTools::Tests
{
	double Median(TConstArrayView<double> InValues)
	{
		if (InValues.IsEmpty())
		{
			return -1.0;
		}
		TArray<double> Sorted(InValues);
		Algo::Sort(Sorted);
		const int32 Mid = Sorted.Num() / 2;
		return (Sorted.Num() % 2 == 1) ? Sorted[Mid] : 0.5 * (Sorted[Mid - 1] + Sorted[Mid]);
	}

	double Percentile(TConstArrayView<double> InValues, double InFraction)
	{
		if (InValues.IsEmpty())
		{
			return -1.0;
		}
		TArray<double> Sorted(InValues);
		Algo::Sort(Sorted);
		const int32 Rank = FMath::CeilToInt32(FMath::Clamp(InFraction, 0.0, 1.0) * Sorted.Num()) - 1;
		return Sorted[FMath::Clamp(Rank, 0, Sorted.Num() - 1)];
	}

	void FTimingSeries::Add(double InValue)
	{
		if (InValue >= 0.0)
		{
			Values.Add(InValue);
		}
	}

	void FTimingSeries::AddUnfiltered(double InValue)
	{
		Values.Add(InValue);
	}

	bool FTimingSeries::IsEmpty() const
	{
		return Values.IsEmpty();
	}

	int32 FTimingSeries::Num() const
	{
		return Values.Num();
	}

	TConstArrayView<double> FTimingSeries::GetValues() const
	{
		return Values;
	}

	double FTimingSeries::Median() const
	{
		return Tests::Median(Values);
	}

	double FTimingSeries::Percentile(double InFraction) const
	{
		return Tests::Percentile(Values, InFraction);
	}

	double FTimingSeries::P95() const
	{
		return Tests::Percentile(Values, 0.95);
	}

	double FTimingSeries::Min() const
	{
		return Values.IsEmpty() ? -1.0 : FMath::Min(Values);
	}

	double FTimingSeries::Max() const
	{
		return Values.IsEmpty() ? -1.0 : FMath::Max(Values);
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
