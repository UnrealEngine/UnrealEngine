// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Templates/TypeCompatibleBytes.h"
#include "Templates/UnrealTemplate.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMFloat.h"
#include "VerseVM/VVMValue.h"
#include "uLang/Common/Common.h"

ULANG_THIRD_PARTY_INCLUDES_START
#include "Misc/AutomationTest.h"
ULANG_THIRD_PARTY_INCLUDES_END

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

BEGIN_DEFINE_SPEC(FVerseVMFloatTestFixture,
	"VerseVMFloat",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FVerseVMFloatTestFixture)

namespace
{
bool IsPureNaN(Verse::VFloat F)
{
	return F.IsNaN() && BitCast<uint64>(F) <= Verse::VValue::MaxPureNaN;
}
bool RoundtripsThroughVValue(Verse::VFloat F)
{
	Verse::VValue V = F;
	return BitCast<uint64>(V.AsFloat()) == BitCast<uint64>(F);
}
void CheckEqualWithAllComparisonOperators(Verse::VFloat Left, Verse::VFloat Right)
{
	check(!(Left < Right));
	check(!(Left > Right));
	check(!(Left != Right));
	check(Left == Right);
	check(Left <= Right);
	check(Left >= Right);
	check(!(Right > Left));
	check(!(Right < Left));
	check(!(Right != Left));
	check(Right == Left);
	check(Right <= Left);
	check(Right >= Left);
};
void CheckLessWithAllComparisonOperators(Verse::VFloat Left, Verse::VFloat Right)
{
	check(!(Left > Right));
	check(!(Left >= Right));
	check(!(Left == Right));
	check(Left != Right);
	check(Left < Right);
	check(Left <= Right);
	check(!(Right < Left));
	check(!(Right <= Left));
	check(!(Right == Left));
	check(Right != Left);
	check(Right > Left);
	check(Right >= Left);
};
void CheckUnorderedWithAllComparisonOperators(Verse::VFloat Left, Verse::VFloat Right)
{
	check(!(Left == Right));
	check(!(Left < Right));
	check(!(Left > Right));
	check(!(Left >= Right));
	check(!(Left <= Right));
	check(Left != Right);
	check(!(Right == Left));
	check(!(Right < Left));
	check(!(Right > Left));
	check(!(Right >= Left));
	check(!(Right <= Left));
	check(Right != Left);
};

} // namespace

void FVerseVMFloatTestFixture::Define()
{
	using namespace Verse;

	Describe("VFloat tests", [this]() {
		It("all checks should pass", [this]() {
			FRunningContext::Create([this](FRunningContext Context) {
				const double MinPureNaN = BitCast<double>(0x7ff8'0000'0000'0000);
				const double MaxPureNaN = BitCast<double>(VValue::MaxPureNaN);
				const double MinImpureNaN = BitCast<double>(VValue::MaxPureNaN + 1);
				const double MaxImpureNaN = BitCast<double>(0xffff'ffff'ffff'ffff);

				constexpr double DoubleMax = 1.7976931348623158e+308;
				constexpr double SmallestNormal = 2.2250738585072014e-308;
				constexpr double SmallestNormalTimesOneHalf = SmallestNormal * 1.5;
				constexpr double LargestSubnormal = 2.225073858507201e-308;
				constexpr double HalfSmallestNormal = 1.1125369292536007e-308;
				constexpr double JustUnderHalfSmallestNormal = 1.1125369292536e-308;
				constexpr double SmallestSubnormal = 5e-324;
				constexpr double Pow2_52 = 4503599627370496.0;      // Exact
				constexpr double Pow2_Minus28 = 1.0 / 268435456.0;  // Exact
				constexpr double Pow2_Minus25 = 8.0 * Pow2_Minus28; // Exact

				// Basic VFloat construction tests
				check(BitCast<uint64>(VFloat().AsDouble()) == 0);
				check(BitCast<uint64>(VFloat(+1.0).AsDouble()) == 0x3ff0000000000000);
				check(BitCast<uint64>(VFloat(-1.0).AsDouble()) == 0xbff0000000000000);

				check(BitCast<uint64>(VFloat(+2.4703282292062328e-324).AsDouble()) == 0x0000'0000'0000'0001); // smallest positive denormal
				check(BitCast<uint64>(VFloat(-2.4703282292062328e-324).AsDouble()) == 0x8000'0000'0000'0001);

				check(BitCast<uint64>(VFloat(+2.2250738585072014e-308).AsDouble()) == 0x0010'0000'0000'0000); // smallest normal
				check(BitCast<uint64>(VFloat(-2.2250738585072014e-308).AsDouble()) == 0x8010'0000'0000'0000);

				check(BitCast<uint64>(VFloat(+1.7976931348623158e+308).AsDouble()) == 0x7fef'ffff'ffff'ffff); // largest normal
				check(BitCast<uint64>(VFloat(-1.7976931348623158e+308).AsDouble()) == 0xffef'ffff'ffff'ffff);

				// Purifying potentially impure floats
				check(BitCast<uint64>(VFloat(1.0).Purify().AsDouble()) == 0x3ff0'0000'0000'0000);
				check(IsPureNaN(VFloat(MaxPureNaN)));
				check(!IsPureNaN(VFloat(MinImpureNaN)));
				check(!IsPureNaN(VFloat(MaxImpureNaN)));
				check(IsPureNaN(VFloat(MaxPureNaN).Purify()));
				check(IsPureNaN(VFloat(MinImpureNaN).Purify()));
				check(IsPureNaN(VFloat(MaxImpureNaN).Purify()));

				// Roundtripping VFloat through VValue
				check(RoundtripsThroughVValue(VFloat(0.0)));
				check(RoundtripsThroughVValue(VFloat(-1.0)));
				check(RoundtripsThroughVValue(VFloat(+1.0)));
				check(RoundtripsThroughVValue(+VFloat::Infinity()));
				check(RoundtripsThroughVValue(-VFloat::Infinity()));
				check(RoundtripsThroughVValue(+VFloat::NaN()));
				check(RoundtripsThroughVValue(-VFloat::NaN()));
				check(RoundtripsThroughVValue(VFloat(MinPureNaN)));
				check(RoundtripsThroughVValue(VFloat(MaxPureNaN)));
				check(RoundtripsThroughVValue(VFloat(MinImpureNaN).Purify()));
				check(RoundtripsThroughVValue(VFloat(MaxImpureNaN).Purify()));

				// VFloat normalizes negative zero to positive zero.
				check(BitCast<uint64>(VFloat(+0.0).AsDouble()) == 0);
				check(BitCast<uint64>(VFloat(-0.0).AsDouble()) == 0);

				//
				// Comparisons
				//

				// Negative and positive zero should compare as equal.
				CheckEqualWithAllComparisonOperators(VFloat(-0.0), VFloat(+0.0));

				// All NaNs compare as equal.
				VFloat NaNs[] = {VFloat::NaN(), VFloat(MinPureNaN), VFloat(MaxPureNaN), VFloat(MinImpureNaN).Purify(), VFloat(MaxImpureNaN).Purify()};
				for (VFloat NaN1 : NaNs)
				{
					for (VFloat NaN2 : NaNs)
					{
						CheckEqualWithAllComparisonOperators(NaN1, NaN2);
					}
				}

				// Basic ordered comparison tests.
				VFloat OrderedFloats[] = {
					-VFloat::Infinity(),
					-VFloat(DoubleMax),
					VFloat(-0.5) * VFloat(DoubleMax),
					-VFloat(SmallestNormal),
					-VFloat(LargestSubnormal),
					VFloat(-0.0),
					VFloat(SmallestSubnormal),
					VFloat(LargestSubnormal),
					VFloat(SmallestNormal),
					VFloat(1.0),
					VFloat(123.0),
					VFloat(DoubleMax),
					VFloat::Infinity()};
				for (size_t I1 = 0; I1 < UE_ARRAY_COUNT(OrderedFloats); ++I1)
				{
					const VFloat F1 = OrderedFloats[I1];

					// Ordered comparisons
					for (size_t I2 = 0; I2 < UE_ARRAY_COUNT(OrderedFloats); ++I2)
					{
						const VFloat F2 = OrderedFloats[I2];
						if (I1 > I2)
						{
							CheckLessWithAllComparisonOperators(F2, F1);
						}
						else if (I1 < I2)
						{
							CheckLessWithAllComparisonOperators(F1, F2);
						}
						else
						{
							check(I1 == I2);
							CheckEqualWithAllComparisonOperators(F1, F2);
						}
					}

					// Unordered comparison cases (involving at least one NaN).
					// We never have true <, but we might have equality for NaN=NaN.
					for (VFloat NaN : NaNs)
					{
						CheckUnorderedWithAllComparisonOperators(F1, NaN);
					}
				}

				//
				// Addition
				//

				// Exact additions
				check(VFloat(1.0) + VFloat(2.0) == VFloat(3.0));    // Easy mode
				check(VFloat(1.0) + VFloat(-1.0) == VFloat(0.0));   // Zero result
				check(VFloat(1e+9) + VFloat(1e+9) == VFloat(2e+9)); // Exact for float64, not exact when actually computed as float32

				// Overflow of additions to infinity
				check(VFloat(+DoubleMax) + VFloat(+DoubleMax) == +VFloat::Infinity());
				check(VFloat(-DoubleMax) + VFloat(-DoubleMax) == -VFloat::Infinity());

				// Infinity plus -DoubleMax is still infinity
				check(VFloat::Infinity() + VFloat(-DoubleMax) == VFloat::Infinity());

				// Large value minus something small should round back to the large value
				check(VFloat(DoubleMax) + VFloat(-1.0) == VFloat(DoubleMax));

				// Test rounding to nearest, ties towards even
				check(VFloat(Pow2_52) + VFloat(0.33) == VFloat(Pow2_52));       // Clearly rounds down
				check(VFloat(Pow2_52) + VFloat(0.5) == VFloat(Pow2_52));        // Exactly halfway, tie-breaker rounds down
				check(VFloat(Pow2_52) + VFloat(0.67) == VFloat(Pow2_52 + 1.0)); // Clearly rounds up
				check(VFloat(Pow2_52) + VFloat(1.5) == VFloat(Pow2_52 + 2.0));  // Exactly halfway, tie-breaker rounds up

				// Infinity - infinity should be NaN
				check((VFloat::Infinity() + -VFloat::Infinity()).IsNaN());

				// NaN plus anything should be NaN
				check(VFloat::NaN() + VFloat(0.0) == VFloat::NaN());
				check(VFloat::NaN() + VFloat(LargestSubnormal) == VFloat::NaN());
				check(VFloat::NaN() + VFloat(-1.0) == VFloat::NaN());
				check(VFloat::NaN() + VFloat::Infinity() == VFloat::NaN());

				// Exact subnormal result from all-normalized inputs (gradual underflow)
				check(VFloat(SmallestNormal) + VFloat(-SmallestNormalTimesOneHalf) == VFloat(-HalfSmallestNormal));

				// Exact normalized result from all-subnormal inputs
				check(VFloat(LargestSubnormal) + VFloat(SmallestSubnormal) == VFloat(SmallestNormal));

				// Subnormal result, subnormal inputs
				check(VFloat(HalfSmallestNormal) + VFloat(-SmallestSubnormal) == VFloat(JustUnderHalfSmallestNormal));

				// Unlike IEEE-754, division by either signed zero yields positive infinity.
				check(VFloat(1.0) / VFloat(+0.0) == VFloat::Infinity());
				check(VFloat(1.0) / VFloat(-0.0) == VFloat::Infinity());

				//
				// Subtraction
				//

				// Exact subtractions.
				check(VFloat(1.0) - VFloat(-2.0) == VFloat(3.0));    // Easy mode
				check(VFloat(1.0) - VFloat(1.0) == VFloat(0.0));     // Zero result
				check(VFloat(1e+9) - VFloat(-1e+9) == VFloat(2e+9)); // Exact for float64, not exact when actually computed as float32

				// Overflow of subtractions to infinity
				check(VFloat(+DoubleMax) - VFloat(-DoubleMax) == +VFloat::Infinity());
				check(VFloat(-DoubleMax) - VFloat(+DoubleMax) == -VFloat::Infinity());

				// Infinity minus DoubleMax is still infinity
				check(VFloat::Infinity() - VFloat(DoubleMax) == VFloat::Infinity());

				// Large value minus something small should round back to the large value
				check(VFloat(DoubleMax) - VFloat(1.0) == VFloat(DoubleMax));

				// Test rounding to nearest, ties towards even
				check(VFloat(Pow2_52) - VFloat(-0.33) == VFloat(Pow2_52));       // Clearly rounds down
				check(VFloat(Pow2_52) - VFloat(-0.5) == VFloat(Pow2_52));        // Exactly halfway, tie-breaker rounds down
				check(VFloat(Pow2_52) - VFloat(-0.67) == VFloat(Pow2_52 + 1.0)); // Clearly rounds up
				check(VFloat(Pow2_52) - VFloat(-1.5) == VFloat(Pow2_52 + 2.0));  // Exactly halfway, tie-breaker rounds up

				// Infinity - infinity should be NaN
				check((VFloat::Infinity() - VFloat::Infinity()).IsNaN());

				// NaN minus anything should be NaN
				check(VFloat::NaN() - VFloat(0.0) == VFloat::NaN());
				check(VFloat::NaN() - VFloat(LargestSubnormal) == VFloat::NaN());
				check(VFloat::NaN() - VFloat(-1.0) == VFloat::NaN());
				check(VFloat::NaN() - VFloat::Infinity() == VFloat::NaN());

				// Exact subnormal result from all-normalized inputs (gradual underflow)
				check(VFloat(SmallestNormal) - VFloat(SmallestNormalTimesOneHalf) == VFloat(-HalfSmallestNormal));

				// Exact normalized result from all-subnormal inputs
				check(VFloat(LargestSubnormal) - VFloat(-SmallestSubnormal) == VFloat(SmallestNormal));

				// Subnormal result, subnormal inputs
				check(VFloat(HalfSmallestNormal) - VFloat(SmallestSubnormal) == VFloat(JustUnderHalfSmallestNormal));

				//
				// Multiplication
				//

				// Exact multiplications
				check(VFloat(1.25) * VFloat(4.0) == VFloat(5.0));
				check(VFloat(123.0) * VFloat(0.0) == VFloat(0.0));

				// Exact multiplication of normalized numbers
				check(VFloat(1.25) * VFloat(4.0) == VFloat(5.0));
				check(VFloat(123.0) * VFloat(0.0) == VFloat(0.0));

				// Overflow to infinity
				check(VFloat(DoubleMax) * VFloat(1.5) == VFloat::Infinity());
				check(VFloat(DoubleMax) * VFloat(1.5) - VFloat(DoubleMax) == VFloat::Infinity());

				// Round to nearest, breaking ties towards even
				// (1 - 2^(-28)) * (1 + 2^(-28)) = 1 - 2^-56 by binomial formula, which clearly rounds up to 1 with 53-bit mantissa
				check((VFloat(1.0) - VFloat(Pow2_Minus28)) * (VFloat(1.0) + VFloat(Pow2_Minus28)) == VFloat(1.0));

				// Hitting an exact halfway case is a bit tricky
				// we use a variant of the above: (1 - 2^(-27)) (1 + 2^(-26))
				// = 1 - 2^(-27) + 2^(-26) - 2^(-53) = 1 + 2^(-27) - 2^(-53)
				// 1 + 2^(-27) is "even" (LSB 0) so that should be what we get rounded to
				check((VFloat(1.0) - VFloat(2.0) * VFloat(Pow2_Minus28)) * (VFloat(1.0) + VFloat(4.0) * VFloat(Pow2_Minus28)) == VFloat(1.0 + 2.0 * Pow2_Minus28));

				// Infinity*0 should be NaN
				check(VFloat::Infinity() * VFloat(0.0) == VFloat::NaN());

				// Infinity*Infinity is Infinity
				check(VFloat::Infinity() * -VFloat::Infinity() == -VFloat::Infinity());

				// NaN times anything should be NaN
				check(VFloat::NaN() * VFloat(0.0) == VFloat::NaN());
				check(VFloat::NaN() * VFloat(LargestSubnormal) == VFloat::NaN());
				check(VFloat::NaN() * VFloat(-1.0) == VFloat::NaN());
				check(VFloat::NaN() * VFloat::Infinity() == VFloat::NaN());
				check(VFloat::NaN() * VFloat::NaN() == VFloat::NaN());

				// Exact subnormal results from all-normalized inputs (gradual underflow)
				check(VFloat(SmallestNormal) * VFloat(0.5) == VFloat(HalfSmallestNormal));

				// Exact normalized results from subnormal inputs
				check(VFloat(HalfSmallestNormal) * VFloat(2.0) == VFloat(SmallestNormal));

				// Subnormal results, subnormal inputs, round-to-nearest (exact halfway case)
				check(VFloat(LargestSubnormal) * VFloat(0.5) == VFloat(HalfSmallestNormal));

				// One subnormal input, one small normalized input, should underflow to 0
				check(VFloat(LargestSubnormal) * VFloat(1e-20) == VFloat(0.0));
				check(VFloat(-LargestSubnormal) * VFloat(1e-20) == VFloat(0.0));

				// Tiny normalized input times small normalized, should underflow to 0
				check(VFloat(SmallestNormal) * VFloat(1e-20) == VFloat(0.0));
				check(VFloat(-SmallestNormal) * VFloat(1e-20) == VFloat(0.0));

				//
				// Division
				//

				// Exact division
				check(VFloat(5.0) / VFloat(4.0) == VFloat(1.25));

				// Overflow to infinity from normal numbers
				check(VFloat(1e+20) / VFloat(SmallestNormal) == VFloat::Infinity());

				// Overflow to infinity from dividing by zero
				check(VFloat(-1.0) / VFloat(+0.0) == -VFloat::Infinity());
				check(VFloat(+1.0) / VFloat(+0.0) == +VFloat::Infinity());

				// Canonicalization of -0.0 to +0.0 before divide
				check(VFloat(-1.0) / VFloat(-0.0) == -VFloat::Infinity());
				check(VFloat(+1.0) / VFloat(-0.0) == +VFloat::Infinity());

				// Rounding test: division has no exact halfway rounding cases in the normal range, so we just need to test regular rounding.
				// 1 / (1 - x) = 1 + x + x^2 + ... (geometric series) so we know the infinite binary expansion
				check(VFloat(1.0) / (VFloat(1.0) - VFloat(Pow2_Minus28)) == VFloat(1.0) + VFloat(Pow2_Minus28)); // Series is 1 + 2^(-28) + 2^(-56) + ...

				// (1 + 2^(-25)) / (1 - 2^(-28)) can use the same series expansion
				// = (1 + 2^(-25)) + 2^(-28) (1 + 2^(-25)) + ...
				// = 1 + 2^(-25) + 2^(-28) + 2^(-53) + ...
				// the part before the ... is an exact halfway point and there are further non-negative terms,
				// so should round up.
				check((VFloat(1.0) + VFloat(Pow2_Minus25)) / (VFloat(1.0) - VFloat(Pow2_Minus28))
					  == VFloat(1.0 + Pow2_Minus25 + Pow2_Minus28 + 1.0 / Pow2_52));

				// 0/0 and inf/inf should yield NaNs
				check(VFloat(0.0) / VFloat(0.0) == VFloat::NaN());
				check(VFloat::Infinity() / VFloat::Infinity() == VFloat::NaN());
				check(VFloat::Infinity() / -VFloat::Infinity() == VFloat::NaN());

				// Anything non-infinity divided by infinity should be 0
				check(VFloat(0.0) / VFloat::Infinity() == VFloat(0.0));
				check(VFloat(123.0) / VFloat::Infinity() == VFloat(0.0));
				check(VFloat(DoubleMax) / -VFloat::Infinity() == VFloat(0.0));

				// NaN divided by anything, or anything divided by NaN, should be NaN
				check(VFloat::NaN() / VFloat(0.0) == VFloat::NaN());
				check(VFloat::NaN() / VFloat(LargestSubnormal) == VFloat::NaN());
				check(VFloat::NaN() / VFloat(1.0) == VFloat::NaN());
				check(VFloat::NaN() / VFloat::Infinity() == VFloat::NaN());
				check(VFloat(0.0) / VFloat::NaN() == VFloat::NaN());
				check(VFloat(-LargestSubnormal) / VFloat::NaN() == VFloat::NaN());
				check(VFloat(-1.0) / VFloat::NaN() == VFloat::NaN());
				check(-VFloat::Infinity() / VFloat::NaN() == VFloat::NaN());
				check(VFloat::NaN() / VFloat::NaN() == VFloat::NaN());

				// Two normal inputs, subnormal result
				check(VFloat(SmallestNormal) / VFloat(2.0) == VFloat(HalfSmallestNormal));

				// One subnormal input, overflow result
				check(VFloat(1.0) / VFloat(SmallestSubnormal) == VFloat::Infinity());

				// One subnormal input, subnormal result, exactly halfway rounding case
				// HalfSmallestNormal is the faithful rounding with LSB=0 ("even")
				check(VFloat(LargestSubnormal) / VFloat(2.0) == VFloat(HalfSmallestNormal));

				// Two subnormal inputs, normal result
				check(VFloat(HalfSmallestNormal) / (VFloat(0.5) * VFloat(HalfSmallestNormal)) == VFloat(2.0));
			});
		});
	});
}
#endif
