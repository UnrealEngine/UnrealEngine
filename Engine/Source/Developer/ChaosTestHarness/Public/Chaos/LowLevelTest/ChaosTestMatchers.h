// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Chaos/Core.h"
#include "Chaos/LowLevelTest/ChaosTestCatch2.h"

namespace Catch
{
	template <typename T, int D>
	class FVectorEqualityMatcher : public Catch::Matchers::MatcherBase<Chaos::TVector<T, D>>
	{
	public:
		using FVector = Chaos::TVector<T, D>;
		FVector Target;
		T Epsilon;

		FVectorEqualityMatcher(const FVector& InTarget, const T InEpsilon = UE_KINDA_SMALL_NUMBER)
			: Target(InTarget)
			, Epsilon(InEpsilon)
		{
		}

		// Performs the test for this matcher
		bool match(const FVector& ToCompare) const override
		{
			return FVector::PointsAreNear(ToCompare, Target, Epsilon);
		}

		// Produces a string describing what this matcher does. It should
		// include any provided data (the begin/ end in this case) and
		// be written as if it were stating a fact (in the output it will be
		// preceded by the value under test).
		virtual std::string describe() const override
		{
			std::ostringstream Stream;
			Stream << "is equal to (" << Catch::StringMaker<FVector>::convert(Target) << ") with epsilon " << Epsilon;
			return Stream.str();
		}
	};

	template <typename T, int D>
	FVectorEqualityMatcher<T, D> ApproxEq(const Chaos::TVector<T, D>& Target, const T Epsilon = UE_KINDA_SMALL_NUMBER)
	{
		return FVectorEqualityMatcher<T, D>(Target, Epsilon);
	}
} // namespace Catch 