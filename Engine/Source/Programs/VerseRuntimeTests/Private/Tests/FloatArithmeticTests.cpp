// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Math/FloatStateSaveRestore.h"
#include "Misc/AutomationTest.h"
#include "uLang/Common/Misc/Arithmetic.h"
#include "uLang/Common/Misc/MathUtils.h"

#include <float.h>
#include <math.h>
#include <string.h>

using uLang::CMath;

BEGIN_DEFINE_SPEC(FVerseFloatArithmeticTestFixture,
	"VerseVMFloatArithmetic",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FVerseFloatArithmeticTestFixture)

// We need to turn off fast-math and friends for the tests to not get miscompiled.

#if defined(__clang__)

// Clang needs to go first since it can self-report as either __GNUC__ or _MSC_VER depending on target
// and implements neither compiler's floating-point pragmas the way the original compilers do. Sigh.
#if defined(__FAST_MATH__) || __FINITE_MATH_ONLY__ != 0

// If we're in fastmath mode currently, we have to opt into precise float semantics
// Clang 11+ (in official numbering) provides a way to do this. I don't know what version
// of Apple Clang this corresponds to, and there is no feature check test for it, so
// version numbers it is for now.
#if __clang_major__ >= 11

#define CLANG_FLOAT_CONTROL_PUSHED

// Clang has float_control like MSVC does
#pragma float_control(precise, on, push)

#else

#error Clang in fast-math mode with no way to turn on precise mode; this is not allowed!

#endif // __clang_major__ >= 11

#endif // fast-math or finite-math-only

// Clang respects the standard fp_contract pragma, but has no way to push status (like MSVC).
// Also, as of this writing there seems to be a bug in Clang 14.0 (and several older versions as well)
// where disabling contractions doesn't work right if -ffast-math was specified on the compiler command
// line (probably related to the implied -ffp-contract=fast, but this is not verified). There's not
// much we can do about this case for now.
#pragma STDC FP_CONTRACT OFF

#elif defined(__GNUC__)

// These settings are used for GCC-based compilers as well as compilers pretending
// to be GCC such as Clang in GCC mode.

#pragma GCC push_options
#pragma GCC optimize("-fno-fast-math")
#pragma GCC optimize("-ffp-contract=off")

#elif defined(_MSC_VER)

#pragma float_control(precise, on, push)
// Unfortunately this option does not have a "push" setting so we don't know what it was beforehand; we just
// leave it off even in PreciseFloatsPop.
#pragma fp_contract(off)

#else

#error Compiler not recognized!

#endif

static double BitsToFloat(uint64_t Value)
{
	double Result;
	static_assert(sizeof(Value) == sizeof(Result), "Double should match uint64_t");
	memcpy(&Result, &Value, sizeof(Result));
	return Result;
}

static uint64_t FloatToBits(double Value)
{
	uint64_t Result;
	static_assert(sizeof(Value) == sizeof(Result), "Double should match uint64_t");
	memcpy(&Result, &Value, sizeof(Result));
	return Result;
}

// Can't use compiler-provided isnan because it doesn't work on targets that use -ffast-math
static bool ManualIsNaN(double Value)
{
	const uint64_t FloatBits = FloatToBits(Value);
	// If the exponent is max (sign ignored) and the payload is not all-0 (which indicates infinity), it's a NaN.
	return (FloatBits & 0x7fff'ffff'ffff'ffffu) > 0x7ff0'0000'0000'0000u;
}

void FVerseFloatArithmeticTestFixture::Define()
{
	Describe("Verse float arithmetic", [this]() {
		It("matches IEEE-754 semantics under a precise floating-point state", [this]() {
			UE::FFloatStateSaveRestoreGuard StateSaver; // Set up floating environment state as desired

			// Underlying IEEE-754 arithmetic is assumed.
			double DoubleMax = DBL_MAX;
			double PosInfty = BitsToFloat(0x7ff0'0000'0000'0000u);
			double SignalingNaN = BitsToFloat(0x7ff0'0000'1234'5678u);
			double QuietNaN = BitsToFloat(0x7ff8'0000'0000'0000u);
			double SmallestNormal = BitsToFloat(0x0010'0000'0000'0000u);
			double SmallestNormalTimesOneHalf = 1.5 * SmallestNormal;
			double LargestSubnormal = BitsToFloat(0x000f'ffff'ffff'ffffu);
			double HalfSmallestNormal = BitsToFloat(0x0008'0000'0000'0000u);
			double JustUnderHalfSmallestNormal = BitsToFloat(0x0007'ffff'ffff'ffffu);
			double SmallestSubnormal = BitsToFloat(0x0000'0000'0000'0001u);
			double Pow2_52 = pow(2.0, 52.0);       // This is a machine number (exact)
			double Pow2_Minus28 = pow(2.0, -28.0); // This is a machine number (exact)

			// ManualIsNaN
			{
				TestFalse(TEXT("ManualIsNaN(0)"), (ManualIsNaN(0)));
				TestFalse(TEXT("ManualIsNaN(-123.0)"), (ManualIsNaN(-123.0)));
				TestFalse(TEXT("ManualIsNaN(LargestSubnormal)"), (ManualIsNaN(LargestSubnormal)));
				TestFalse(TEXT("ManualIsNaN(DoubleMax)"), (ManualIsNaN(DoubleMax)));
				TestFalse(TEXT("ManualIsNaN(PosInfty)"), (ManualIsNaN(PosInfty)));
				TestTrue(TEXT("ManualIsNaN(QuietNaN)"), (ManualIsNaN(QuietNaN)));
			}

			// FloatAdd
			{
				// Exact additions of normal numbers, easy
				TestTrue(TEXT("CMath::FloatAdd(1.0, 2.0) == 3.0"), (CMath::FloatAdd(1.0, 2.0)) == (3.0));       // Easy mode
				TestTrue(TEXT("CMath::FloatAdd(1.0, -1.0) == 0.0"), (CMath::FloatAdd(1.0, -1.0)) == (0.0));     // Zero result
				TestTrue(TEXT("CMath::FloatAdd(1e+9, 1e+9) == 2e+9"), (CMath::FloatAdd(1e+9, 1e+9)) == (2e+9)); // Exact for float64, not exact when actually computed as float32

				// Overflow to infinity
				TestTrue(TEXT("CMath::FloatAdd(DoubleMax, DoubleMax) == PosInfty"), (CMath::FloatAdd(DoubleMax, DoubleMax)) == (PosInfty));
				TestTrue(TEXT("CMath::FloatAdd(-DoubleMax, -DoubleMax) == -PosInfty"), (CMath::FloatAdd(-DoubleMax, -DoubleMax)) == (-PosInfty));

				// Large value minus something small should round back to the large value
				TestTrue(TEXT("CMath::FloatAdd(DoubleMax, -1.0) == DoubleMax"), (CMath::FloatAdd(DoubleMax, -1.0)) == (DoubleMax));

				// Test rounding to nearest, ties towards even
				TestTrue(TEXT("CMath::FloatAdd(Pow2_52, 0.33) == Pow2_52"), (CMath::FloatAdd(Pow2_52, 0.33)) == (Pow2_52));             // Clearly rounds down
				TestTrue(TEXT("CMath::FloatAdd(Pow2_52, 0.5) == Pow2_52"), (CMath::FloatAdd(Pow2_52, 0.5)) == (Pow2_52));               // Exactly halfway, even is round down
				TestTrue(TEXT("CMath::FloatAdd(Pow2_52, 0.67) == Pow2_52 + 1.0"), (CMath::FloatAdd(Pow2_52, 0.67)) == (Pow2_52 + 1.0)); // Clearly rounds up
				TestTrue(TEXT("CMath::FloatAdd(Pow2_52, 1.5) == Pow2_52 + 2.0"), (CMath::FloatAdd(Pow2_52, 1.5)) == (Pow2_52 + 2.0));   // Exactly halfway, even is round up

				// Infinity - infinity should be NaN
				TestTrue(TEXT("ManualIsNaN(CMath::FloatAdd(PosInfty, -PosInfty))"), (ManualIsNaN(CMath::FloatAdd(PosInfty, -PosInfty))));

				// NaN plus anything should be NaN
				TestTrue(TEXT("ManualIsNaN(CMath::FloatAdd(QuietNaN, 0.0))"), (ManualIsNaN(CMath::FloatAdd(QuietNaN, 0.0))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatAdd(QuietNaN, LargestSubnormal))"), (ManualIsNaN(CMath::FloatAdd(QuietNaN, LargestSubnormal))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatAdd(SignalingNaN, -1.0))"), (ManualIsNaN(CMath::FloatAdd(SignalingNaN, -1.0))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatAdd(SignalingNaN, PosInfty))"), (ManualIsNaN(CMath::FloatAdd(SignalingNaN, PosInfty))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatAdd(SignalingNaN, QuietNaN))"), (ManualIsNaN(CMath::FloatAdd(SignalingNaN, QuietNaN))));

				// Exact subnormal results from all-normalized inputs (gradual underflow)
				// will fail if flush-to-zero (FTZ) is active
				TestTrue(TEXT("CMath::FloatAdd(SmallestNormal, -SmallestNormalTimesOneHalf) != 0.0"), (CMath::FloatAdd(SmallestNormal, -SmallestNormalTimesOneHalf)) != (0.0));
				TestTrue(TEXT("CMath::FloatAdd(SmallestNormal, -SmallestNormalTimesOneHalf) == -HalfSmallestNormal"), (CMath::FloatAdd(SmallestNormal, -SmallestNormalTimesOneHalf)) == (-HalfSmallestNormal));

				// Exact normalized results from all-subnormal inputs
				// will fail if denormals-are-zero (DAZ) is active
				TestTrue(TEXT("CMath::FloatAdd(LargestSubnormal, SmallestSubnormal) == SmallestNormal"), (CMath::FloatAdd(LargestSubnormal, SmallestSubnormal)) == (SmallestNormal));

				// Subnormal results, subnormal inputs
				// will fail if either FTZ or DAZ active
				TestTrue(TEXT("CMath::FloatAdd(HalfSmallestNormal, -SmallestSubnormal) == JustUnderHalfSmallestNormal"), (CMath::FloatAdd(HalfSmallestNormal, -SmallestSubnormal)) == (JustUnderHalfSmallestNormal));
			}

			// FloatSubtract, same tests as FloatAdd but with sign of second operand flipped
			{
				// Exact subtractions of normal numbers, easy
				TestTrue(TEXT("CMath::FloatSubtract(1.0, -2.0) == 3.0"), (CMath::FloatSubtract(1.0, -2.0)) == (3.0));       // Easy mode
				TestTrue(TEXT("CMath::FloatSubtract(1.0, 1.0) == 0.0"), (CMath::FloatSubtract(1.0, 1.0)) == (0.0));         // Zero result
				TestTrue(TEXT("CMath::FloatSubtract(1e+9, -1e+9) == 2e+9"), (CMath::FloatSubtract(1e+9, -1e+9)) == (2e+9)); // Exact for float64, not exact when actually computed as float32

				// Overflow to infinity
				TestTrue(TEXT("CMath::FloatSubtract(DoubleMax, -DoubleMax) == PosInfty"), (CMath::FloatSubtract(DoubleMax, -DoubleMax)) == (PosInfty));
				TestTrue(TEXT("CMath::FloatSubtract(-DoubleMax, DoubleMax) == -PosInfty"), (CMath::FloatSubtract(-DoubleMax, DoubleMax)) == (-PosInfty));

				// Large value minus something small should round back to the large value
				TestTrue(TEXT("CMath::FloatSubtract(DoubleMax, 1.0) == DoubleMax"), (CMath::FloatSubtract(DoubleMax, 1.0)) == (DoubleMax));

				// Test rounding to nearest, ties towards even
				TestTrue(TEXT("CMath::FloatSubtract(-Pow2_52, 0.33) == -Pow2_52"), (CMath::FloatSubtract(-Pow2_52, 0.33)) == (-Pow2_52));             // Clearly rounds up
				TestTrue(TEXT("CMath::FloatSubtract(-Pow2_52, 0.5) == -Pow2_52"), (CMath::FloatSubtract(-Pow2_52, 0.5)) == (-Pow2_52));               // Exactly halfway, even is round up
				TestTrue(TEXT("CMath::FloatSubtract(-Pow2_52, 0.67) == -Pow2_52 - 1.0"), (CMath::FloatSubtract(-Pow2_52, 0.67)) == (-Pow2_52 - 1.0)); // Clearly rounds down
				TestTrue(TEXT("CMath::FloatSubtract(-Pow2_52, 1.5) == -Pow2_52 - 2.0"), (CMath::FloatSubtract(-Pow2_52, 1.5)) == (-Pow2_52 - 2.0));   // Exactly halfway, even is round down

				// Infinity - infinity should be NaN
				TestTrue(TEXT("ManualIsNaN(CMath::FloatSubtract(PosInfty, PosInfty))"), (ManualIsNaN(CMath::FloatSubtract(PosInfty, PosInfty))));

				// NaN minus anything, or anything minus NaN, should be NaN
				TestTrue(TEXT("ManualIsNaN(CMath::FloatSubtract(QuietNaN, 0.0))"), (ManualIsNaN(CMath::FloatSubtract(QuietNaN, 0.0))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatSubtract(QuietNaN, LargestSubnormal))"), (ManualIsNaN(CMath::FloatSubtract(QuietNaN, LargestSubnormal))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatSubtract(SignalingNaN, -1.0))"), (ManualIsNaN(CMath::FloatSubtract(SignalingNaN, -1.0))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatSubtract(SignalingNaN, PosInfty))"), (ManualIsNaN(CMath::FloatSubtract(SignalingNaN, PosInfty))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatSubtract(-0.0, QuietNaN))"), (ManualIsNaN(CMath::FloatSubtract(-0.0, QuietNaN))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatSubtract(-LargestSubnormal, SignalingNaN))"), (ManualIsNaN(CMath::FloatSubtract(-LargestSubnormal, SignalingNaN))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatSubtract(123.0, QuietNaN))"), (ManualIsNaN(CMath::FloatSubtract(123.0, QuietNaN))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatSubtract(-PosInfty, SignalingNaN))"), (ManualIsNaN(CMath::FloatSubtract(-PosInfty, SignalingNaN))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatSubtract(SignalingNaN, QuietNaN))"), (ManualIsNaN(CMath::FloatSubtract(SignalingNaN, QuietNaN))));

				// Exact subnormal results from all-normalized inputs (gradual underflow)
				// will fail if flush-to-zero (FTZ) is active
				TestTrue(TEXT("CMath::FloatSubtract(SmallestNormal, SmallestNormalTimesOneHalf) != 0.0"), (CMath::FloatSubtract(SmallestNormal, SmallestNormalTimesOneHalf)) != (0.0));
				TestTrue(TEXT("CMath::FloatSubtract(SmallestNormal, SmallestNormalTimesOneHalf) == -HalfSmallestNormal"), (CMath::FloatSubtract(SmallestNormal, SmallestNormalTimesOneHalf)) == (-HalfSmallestNormal));

				// Exact normalized results from all-subnormal inputs
				// will fail if denormals-are-zero (DAZ) is active
				TestTrue(TEXT("CMath::FloatSubtract(LargestSubnormal, -SmallestSubnormal) == SmallestNormal"), (CMath::FloatSubtract(LargestSubnormal, -SmallestSubnormal)) == (SmallestNormal));

				// Subnormal results, subnormal inputs
				// will fail if either FTZ or DAZ active
				TestTrue(TEXT("CMath::FloatSubtract(HalfSmallestNormal, SmallestSubnormal) == JustUnderHalfSmallestNormal"), (CMath::FloatSubtract(HalfSmallestNormal, SmallestSubnormal)) == (JustUnderHalfSmallestNormal));
			}

			// FloatMultiply
			{
				// Exact multiplications of normalized numbers
				TestTrue(TEXT("CMath::FloatMultiply(1.25, 4.0) == 5.0"), (CMath::FloatMultiply(1.25, 4.0)) == (5.0));
				TestTrue(TEXT("CMath::FloatMultiply(123.0, 0.0) == 0.0"), (CMath::FloatMultiply(123.0, 0.0)) == (0.0));

				// Overflow to infinity
				TestTrue(TEXT("CMath::FloatMultiply(DoubleMax, 1.5) == PosInfty"), (CMath::FloatMultiply(DoubleMax, 1.5)) == (PosInfty));
				TestTrue(TEXT("CMath::FloatSubtract(CMath::FloatMultiply(DoubleMax, 1.5), DoubleMax) == PosInfty"), (CMath::FloatSubtract(CMath::FloatMultiply(DoubleMax, 1.5), DoubleMax)) == (PosInfty));

				// Round to nearest, breaking ties towards even
				// (1 - 2^(-28)) * (1 + 2^(-28)) = 1 - 2^-56 by binomial formula, which clearly rounds up to 1 with 53-bit mantissa
				TestTrue(TEXT("CMath::FloatMultiply(1.0 - Pow2_Minus28, 1.0 + Pow2_Minus28) == 1.0"), (CMath::FloatMultiply(1.0 - Pow2_Minus28, 1.0 + Pow2_Minus28)) == (1.0));

				// Hitting an exact halfway case is a bit tricky
				// we use a variant of the above: (1 - 2^(-27)) (1 + 2^(-26))
				// = 1 - 2^(-27) + 2^(-26) - 2^(-53) = 1 + 2^(-27) - 2^(-53)
				// 1 + 2^(-27) is "even" (LSB 0) so that should be what we get rounded to
				double Pow2_Minus27 = Pow2_Minus28 * 2.0; // Exact!
				double Pow2_Minus26 = Pow2_Minus28 * 4.0; // Exact!
				TestTrue(TEXT("CMath::FloatMultiply(1.0 - Pow2_Minus27, 1.0 + Pow2_Minus26) == 1.0 + Pow2_Minus27"), (CMath::FloatMultiply(1.0 - Pow2_Minus27, 1.0 + Pow2_Minus26)) == (1.0 + Pow2_Minus27));

				// Infinity*0 should be NaN
				TestTrue(TEXT("ManualIsNaN(CMath::FloatMultiply(PosInfty, 0.0))"), (ManualIsNaN(CMath::FloatMultiply(PosInfty, 0.0))));

				// Infinity*Infinity is Infinity
				TestTrue(TEXT("PosInfty * -PosInfty == -PosInfty"), (PosInfty * -PosInfty) == (-PosInfty));

				// NaN times anything should be NaN
				TestTrue(TEXT("ManualIsNaN(CMath::FloatMultiply(QuietNaN, 0.0))"), (ManualIsNaN(CMath::FloatMultiply(QuietNaN, 0.0))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatMultiply(QuietNaN, LargestSubnormal))"), (ManualIsNaN(CMath::FloatMultiply(QuietNaN, LargestSubnormal))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatMultiply(SignalingNaN, 1.0))"), (ManualIsNaN(CMath::FloatMultiply(SignalingNaN, 1.0))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatMultiply(SignalingNaN, PosInfty))"), (ManualIsNaN(CMath::FloatMultiply(SignalingNaN, PosInfty))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatMultiply(SignalingNaN, QuietNaN))"), (ManualIsNaN(CMath::FloatMultiply(SignalingNaN, QuietNaN))));

				// Exact subnormal results from all-normalized inputs (gradual underflow)
				// will fail if flush-to-zero (FTZ) is active
				TestTrue(TEXT("CMath::FloatMultiply(SmallestNormal, 0.5) != 0.0"), (CMath::FloatMultiply(SmallestNormal, 0.5)) != (0.0));
				TestTrue(TEXT("CMath::FloatMultiply(SmallestNormal, 0.5) == HalfSmallestNormal"), (CMath::FloatMultiply(SmallestNormal, 0.5)) == (HalfSmallestNormal));

				// Exact normalized results from subnormal inputs
				// will fail if denormals-are-zero (DAZ) is active
				TestTrue(TEXT("CMath::FloatMultiply(HalfSmallestNormal, 2.0) == SmallestNormal"), (CMath::FloatMultiply(HalfSmallestNormal, 2.0)) == (SmallestNormal));

				// Subnormal results, subnormal inputs, round-to-nearest
				// will fail if either FTZ or DAZ active or rounding wrong
				// (this is an exact halfway case)
				TestTrue(TEXT("CMath::FloatMultiply(LargestSubnormal, 0.5) == HalfSmallestNormal"), (CMath::FloatMultiply(LargestSubnormal, 0.5)) == (HalfSmallestNormal)); // HalfSmallestNormal has LSB 0 so that's what the tie-breaker should round towards

				// One subnormal input, one small normalized input, should underflow to 0
				TestTrue(TEXT("CMath::FloatMultiply(LargestSubnormal, 1e-20) == 0.0"), (CMath::FloatMultiply(LargestSubnormal, 1e-20)) == (0.0));
				TestTrue(TEXT("CMath::FloatMultiply(-LargestSubnormal, 1e-20) == 0.0"), (CMath::FloatMultiply(-LargestSubnormal, 1e-20)) == (0.0));

				// Tiny normalized input times small, should underflow to 0
				TestTrue(TEXT("CMath::FloatMultiply(SmallestNormal, 1e-20) == 0.0"), (CMath::FloatMultiply(SmallestNormal, 1e-20)) == (0.0));
				TestTrue(TEXT("CMath::FloatMultiply(-SmallestNormal, 1e-20) == 0.0"), (CMath::FloatMultiply(-SmallestNormal, 1e-20)) == (0.0));
			}

			// FloatDivide
			{
				// Exact division of normalized numbers
				TestTrue(TEXT("CMath::FloatDivide(5.0, 4.0) == 1.25"), (CMath::FloatDivide(5.0, 4.0)) == (1.25));

				// Overflow to infinity from normal numbers
				TestTrue(TEXT("CMath::FloatDivide(1e+20, SmallestNormal) == PosInfty"), (CMath::FloatDivide(1e+20, SmallestNormal)) == (PosInfty));

				// Overflow to infinity from dividing by zero
				TestTrue(TEXT("CMath::FloatDivide(-1.0, 0.0) == -PosInfty"), (CMath::FloatDivide(-1.0, 0.0)) == (-PosInfty));

				// We canonicalize -0 to +0 in "Extensionalize" so this should also be -PosInfty
				// this is not true in regular IEEE arithmetic
				TestTrue(TEXT("CMath::FloatDivide(-1.0, -0.0) == -PosInfty"), (CMath::FloatDivide(-1.0, -0.0)) == (-PosInfty));

				// Rounding test: division has no exact halfway rounding cases in the normal range, so we just need to test regular rounding.
				// 1 / (1 - x) = 1 + x + x^2 + ... (geometric series) so we know the infinite binary expansion
				TestTrue(TEXT("CMath::FloatDivide(1.0, 1.0 - Pow2_Minus28) == 1.0 + Pow2_Minus28"), (CMath::FloatDivide(1.0, 1.0 - Pow2_Minus28)) == (1.0 + Pow2_Minus28)); // 2^(-56) + ... sum to less than 2^(-53) so round down
				double Pow2_Minus25 = Pow2_Minus28 * 8.0;
				// (1 + 2^(-25)) / (1 - 2^(-28)) can use the same series expansion
				// = (1 + 2^(-25)) + 2^(-28) (1 + 2^(-25)) + ...
				// = 1 + 2^(-25) + 2^(-28) + 2^(-53) + ...
				// the part before the ... is an exact halfway point and there are further non-negative terms,
				// so should round up.
				TestTrue(TEXT("CMath::FloatDivide(1.0 + Pow2_Minus25, 1.0 - Pow2_Minus28) == 1.0 + Pow2_Minus25 + Pow2_Minus28 + (1.0 / Pow2_52)"), (CMath::FloatDivide(1.0 + Pow2_Minus25, 1.0 - Pow2_Minus28)) == (1.0 + Pow2_Minus25 + Pow2_Minus28 + (1.0 / Pow2_52)));

				// 0/0 should yield NaN, as should Inf/Inf
				TestTrue(TEXT("ManualIsNaN(CMath::FloatDivide(0.0, 0.0))"), (ManualIsNaN(CMath::FloatDivide(0.0, 0.0))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatDivide(PosInfty, -PosInfty))"), (ManualIsNaN(CMath::FloatDivide(PosInfty, -PosInfty))));

				// Anything non-infinity divided by infinity should be 0
				TestTrue(TEXT("CMath::FloatDivide(0.0, PosInfty) == 0.0"), (CMath::FloatDivide(0.0, PosInfty)) == (0.0));
				TestTrue(TEXT("CMath::FloatDivide(123.0, PosInfty) == 0.0"), (CMath::FloatDivide(123.0, PosInfty)) == (0.0));
				TestTrue(TEXT("CMath::FloatDivide(DoubleMax, -PosInfty) == 0.0"), (CMath::FloatDivide(DoubleMax, -PosInfty)) == (0.0));

				// NaN divided by anything, or anything divided by NaN, should be NaN
				TestTrue(TEXT("ManualIsNaN(CMath::FloatDivide(QuietNaN, 0.0))"), (ManualIsNaN(CMath::FloatDivide(QuietNaN, 0.0))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatDivide(QuietNaN, LargestSubnormal))"), (ManualIsNaN(CMath::FloatDivide(QuietNaN, LargestSubnormal))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatDivide(SignalingNaN, 1.0))"), (ManualIsNaN(CMath::FloatDivide(SignalingNaN, 1.0))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatDivide(SignalingNaN, PosInfty))"), (ManualIsNaN(CMath::FloatDivide(SignalingNaN, PosInfty))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatDivide(0.0, QuietNaN))"), (ManualIsNaN(CMath::FloatDivide(0.0, QuietNaN))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatDivide(-LargestSubnormal, QuietNaN))"), (ManualIsNaN(CMath::FloatDivide(-LargestSubnormal, QuietNaN))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatDivide(-1.0, SignalingNaN))"), (ManualIsNaN(CMath::FloatDivide(-1.0, SignalingNaN))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatDivide(-PosInfty, SignalingNaN))"), (ManualIsNaN(CMath::FloatDivide(-PosInfty, SignalingNaN))));
				TestTrue(TEXT("ManualIsNaN(CMath::FloatDivide(SignalingNaN, QuietNaN))"), (ManualIsNaN(CMath::FloatDivide(SignalingNaN, QuietNaN))));

				// Two normal inputs, subnormal result
				// will fail if FTZ is active
				TestTrue(TEXT("CMath::FloatDivide(SmallestNormal, 2.0) == HalfSmallestNormal"), (CMath::FloatDivide(SmallestNormal, 2.0)) == (HalfSmallestNormal));

				// One subnormal input, overflow result
				// will fail if DAZ is active
				TestTrue(TEXT("CMath::FloatDivide(1.0, SmallestSubnormal) == PosInfty"), (CMath::FloatDivide(1.0, SmallestSubnormal)) == (PosInfty));

				// One subnormal input, subnormal result
				// exactly halfway rounding case
				// will fail if DAZ or FTZ are active
				TestTrue(TEXT("CMath::FloatDivide(LargestSubnormal, 2.0) == HalfSmallestNormal"), (CMath::FloatDivide(LargestSubnormal, 2.0)) == (HalfSmallestNormal)); // Exactly halfway result, HalfSmallestNormal has LSB 0 so should be rounding target

				// Two subnormal inputs, normal result
				// will fail if DAZ is active
				TestTrue(TEXT("CMath::FloatDivide(HalfSmallestNormal, 0.5 * HalfSmallestNormal) == 2.0"), (CMath::FloatDivide(HalfSmallestNormal, 0.5 * HalfSmallestNormal)) == (2.0));
			}

			// FloatEqual
			{
				// Normalized numbers
				TestTrue(TEXT("CMath::FloatEqual(1.0, 1.0)"), (CMath::FloatEqual(1.0, 1.0)));
				TestFalse(TEXT("CMath::FloatEqual(1.0, 2.0)"), (CMath::FloatEqual(1.0, 2.0)));

				// Infinity is distinguishable from DoubleMax
				TestFalse(TEXT("CMath::FloatEqual(DoubleMax, PosInfty)"), (CMath::FloatEqual(DoubleMax, PosInfty)));

				// Zero is distinguishable from the smallest subnormal
				TestFalse(TEXT("CMath::FloatEqual(SmallestSubnormal, 0.0)"), (CMath::FloatEqual(SmallestSubnormal, 0.0)));

				// Negative and positive zero are indistinguishable under regular comparison
				TestTrue(TEXT("CMath::FloatEqual(0.0, -0.0)"), (CMath::FloatEqual(0.0, -0.0)));

				// NaNs don't compare equal under IEEE rules, but should compare equal under ours
				double NaNAddResult = CMath::FloatAdd(PosInfty, -PosInfty);
				TestFalse(TEXT("NaNAddResult == NaNAddResult"), (NaNAddResult == NaNAddResult));
				TestFalse(TEXT("NaNAddResult == QuietNaN"), (NaNAddResult == QuietNaN));
				TestTrue(TEXT("CMath::FloatEqual(NaNAddResult, NaNAddResult)"), (CMath::FloatEqual(NaNAddResult, NaNAddResult)));
				TestTrue(TEXT("CMath::FloatEqual(NaNAddResult, QuietNaN)"), (CMath::FloatEqual(NaNAddResult, QuietNaN)));

				double NaNMulResult = CMath::FloatMultiply(PosInfty, 0.0);
				TestFalse(TEXT("NaNMulResult == NaNMulResult"), (NaNMulResult == NaNMulResult));
				TestFalse(TEXT("NaNMulResult == QuietNaN"), (NaNMulResult == QuietNaN));
				TestTrue(TEXT("CMath::FloatEqual(NaNMulResult, NaNMulResult)"), (CMath::FloatEqual(NaNMulResult, NaNMulResult)));
				TestTrue(TEXT("CMath::FloatEqual(NaNMulResult, QuietNaN)"), (CMath::FloatEqual(NaNMulResult, QuietNaN)));
			}

			// FloatLess and general ordering
			{
				// Most of these are ordered wrt each other; this list has items in the expected order,
				// and we then test all pairs to check they compare as expected. This contains examples of
				// all major classes of floating-point values.
				//
				// A NaN must be last. It's special because NaNs compare unordered with everything else (but,
				// in our ordering relation, equal to themselves and all other NaNs).
				//
				// Finally, FloatRanking also exists (intended as a total order for sorted maps, hashes, and
				// potentially also general sorting) and has a total order where NaN compares strictly larger
				// than everything else.
				const double ExpectedOrdering[] = {
					// This is with NaNs ordering as super-positive-infinity.
					-PosInfty, -DoubleMax, -0.5 * DoubleMax, -SmallestNormal, -LargestSubnormal,
					-SmallestSubnormal, -0.0, SmallestSubnormal, HalfSmallestNormal, SmallestNormal, 123.0,
					DoubleMax, PosInfty, QuietNaN};
				const int ExpectedOrderingCount = ULANG_COUNTOF(ExpectedOrdering);

				for (int Index1 = 0; Index1 < ExpectedOrderingCount; ++Index1)
				{
					for (int Index2 = 0; Index2 < ExpectedOrderingCount; ++Index2)
					{
						bool FirstIsNaN = Index1 == ExpectedOrderingCount - 1;
						bool SecondIsNaN = Index2 == ExpectedOrderingCount - 1;

						// Ordered cases
						if (!FirstIsNaN && !SecondIsNaN)
						{
							TestTrue(TEXT("CMath::FloatLess(ExpectedOrdering[Index1], ExpectedOrdering[Index2]) == Index1 < Index2"), (CMath::FloatLess(ExpectedOrdering[Index1], ExpectedOrdering[Index2])) == (Index1 < Index2));
							TestTrue(TEXT("CMath::FloatLessEqual(ExpectedOrdering[Index1], ExpectedOrdering[Index2]) == Index1 <= Index2"), (CMath::FloatLessEqual(ExpectedOrdering[Index1], ExpectedOrdering[Index2])) == (Index1 <= Index2));
							TestTrue(TEXT("CMath::FloatEqual(ExpectedOrdering[Index1], ExpectedOrdering[Index2]) == Index1 == Index2"), (CMath::FloatEqual(ExpectedOrdering[Index1], ExpectedOrdering[Index2])) == (Index1 == Index2));
						}
						else
						{
							// When either value is NaN, we are definitely not less, but if both are NaN,
							// we consider those equal
							bool IsLess = false;
							bool IsEqual = Index1 == Index2;

							TestTrue(TEXT("CMath::FloatLess(ExpectedOrdering[Index1], ExpectedOrdering[Index2]) == IsLess"), (CMath::FloatLess(ExpectedOrdering[Index1], ExpectedOrdering[Index2])) == (IsLess));
							TestTrue(TEXT("CMath::FloatLessEqual(ExpectedOrdering[Index1], ExpectedOrdering[Index2]) == IsLess || IsEqual"), (CMath::FloatLessEqual(ExpectedOrdering[Index1], ExpectedOrdering[Index2])) == (IsLess || IsEqual));
							TestTrue(TEXT("CMath::FloatEqual(ExpectedOrdering[Index1], ExpectedOrdering[Index2]) == IsEqual"), (CMath::FloatEqual(ExpectedOrdering[Index1], ExpectedOrdering[Index2])) == (IsEqual));
						}

						// Ranking order is total
						const int64_t Ranking1 = CMath::FloatRanking(ExpectedOrdering[Index1]);
						const int64_t Ranking2 = CMath::FloatRanking(ExpectedOrdering[Index2]);
						TestTrue(TEXT("Ranking1 < Ranking2 == Index1 < Index2"), (Ranking1 < Ranking2) == (Index1 < Index2));
						TestTrue(TEXT("Ranking1 == Ranking2 == Index1 == Index2"), (Ranking1 == Ranking2) == (Index1 == Index2));
					}
				}

				// Test cases with distinct bit pattern that should nevertheless compare as equivalent
				TestFalse(TEXT("CMath::FloatLess(-0.0, 0.0)"), (CMath::FloatLess(-0.0, 0.0)));
				TestFalse(TEXT("CMath::FloatLess(0.0, -0.0)"), (CMath::FloatLess(0.0, -0.0)));
				TestTrue(TEXT("CMath::FloatEqual(-0.0, 0.0)"), (CMath::FloatEqual(-0.0, 0.0)));
				TestTrue(TEXT("CMath::FloatEqual(0.0, -0.0)"), (CMath::FloatEqual(0.0, -0.0)));
				TestTrue(TEXT("CMath::FloatRanking(0.0) == CMath::FloatRanking(-0.0)"), (CMath::FloatRanking(0.0) == CMath::FloatRanking(-0.0)));

				TestFalse(TEXT("CMath::FloatLess(SignalingNaN, QuietNaN)"), (CMath::FloatLess(SignalingNaN, QuietNaN)));
				TestFalse(TEXT("CMath::FloatLess(QuietNaN, SignalingNaN)"), (CMath::FloatLess(QuietNaN, SignalingNaN)));
				TestTrue(TEXT("CMath::FloatLessEqual(SignalingNaN, QuietNaN)"), (CMath::FloatLessEqual(SignalingNaN, QuietNaN)));
				TestTrue(TEXT("CMath::FloatLessEqual(QuietNaN, SignalingNaN)"), (CMath::FloatLessEqual(QuietNaN, SignalingNaN)));
				TestTrue(TEXT("CMath::FloatEqual(SignalingNaN, QuietNaN)"), (CMath::FloatEqual(SignalingNaN, QuietNaN)));
				TestTrue(TEXT("CMath::FloatEqual(QuietNaN, SignalingNaN)"), (CMath::FloatEqual(QuietNaN, SignalingNaN)));
				TestTrue(TEXT("CMath::FloatRanking(QuietNaN) == CMath::FloatRanking(SignalingNaN)"), (CMath::FloatRanking(QuietNaN) == CMath::FloatRanking(SignalingNaN)));
			}

			// The other relational operations reduce to FloatEqual and FloatLess
			// (our arithmetic is totally ordered) and are not tested separately.
		});
	});
}

#if defined(__clang__)

#ifdef CLANG_FLOAT_CONTROL_PUSHED

#pragma float_control(pop)
#undef CLANG_FLOAT_CONTROL_PUSHED

#endif

#elif defined(__GNUC__)

#pragma GCC pop_options

#elif defined(_MSC_VER)

#pragma float_control(pop)

#else

#error Compiler not recognized!

#endif
