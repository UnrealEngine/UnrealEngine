// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"

#include <cmath>

/**
 * Compile-time evaluation of the VectorVM ops whose runtime result differs from plain C++ / IEEE math (input guards,
 * rounding mode, sign of zero, clamp order, integer overflow, boolean encoding). Constant folding in the VVM_DXC
 * translator must use these, otherwise a folded literal (for example rsq(0) = inf, then 0 * inf = NaN) differs from
 * what the VM computes at runtime for the same inputs.
 *
 * Transcendentals (and rsq, which would otherwise round twice) are evaluated in double with the C library and rounded
 * once to float, so a folded value is the correctly rounded result in practice. The runtime's own approximations differ
 * between platforms (SVML, SSE, NEON) in the last bits, so no fold can match all of them; the most accurate value is
 * the target. Compile time does not matter here. FMath is not used for these: some of its functions are fast
 * approximations (FMath::Atan2, for example).
 */
namespace UE::VectorVM::ConstantFold
{

/** Must match VVMSet_m128Const(Epsilon, ...) in Runtime/VectorVM/Private/VectorVMRuntime.cpp. */
inline constexpr float RuntimeEpsilon = 1.e-8f;

/** VVM_Exec2f_div: |B| > Epsilon ? A / B : 0. */
inline float Div(float A, float B)
{
	return FMath::Abs(B) > RuntimeEpsilon ? A / B : 0.f;
}

/** VVM_Exec1f_rcp: |A| > Epsilon ? 1 / A : 0. */
inline float Rcp(float A)
{
	return FMath::Abs(A) > RuntimeEpsilon ? 1.f / A : 0.f;
}

/** VVM_Exec1f_rsq: A > Epsilon ? 1 / sqrt(A) : 0. */
inline float Rsq(float A)
{
	return A > RuntimeEpsilon ? static_cast<float>(1.0 / std::sqrt(static_cast<double>(A))) : 0.f;
}

/** VVM_Exec1f_sqrt: A > Epsilon ? sqrt(A) : 0. */
inline float Sqrt(float A)
{
	return A > RuntimeEpsilon ? FMath::Sqrt(A) : 0.f;
}

/**
 * VVM_Exec2f_pow: A > Epsilon ? pow(A, B) : 0. Evaluated in double and rounded once to float, so the folded value is the
 * correctly rounded result in practice. The runtime's own pow (SVML, the non-SVML SSE exp(log(a) * b), NEON) differs
 * between platforms in the last bits, so no fold can match all of them; the most accurate value is the target.
 */
inline float Pow(float A, float B)
{
	return A > RuntimeEpsilon ? static_cast<float>(std::pow(static_cast<double>(A), static_cast<double>(B))) : 0.f;
}

/**
 * VVM_Exec1f_acos: atan2(sqrt((1 - A) * (1 + A)), A) with the guarded sqrt, so inputs outside [-1, 1] stay finite. The
 * guard is decided on the float product, as at runtime; the value is computed in double.
 */
inline double AcosDouble(float A)
{
	const float GuardProduct = (1.f - A) * (1.f + A);
	const double D = static_cast<double>(A);
	const double S = GuardProduct > RuntimeEpsilon ? std::sqrt((1.0 - D) * (1.0 + D)) : 0.0;
	return std::atan2(S, D);
}

inline float Acos(float A)
{
	return static_cast<float>(AcosDouble(A));
}

/** VVM_Exec1f_asin: HalfPi - acos(A). */
inline float Asin(float A)
{
	return static_cast<float>(1.5707963267948966 - AcosDouble(A));
}

/** Correctly rounded (in practice) float results of the unguarded transcendentals, evaluated in double. */
inline float Sin(float A)
{
	return static_cast<float>(std::sin(static_cast<double>(A)));
}

inline float Cos(float A)
{
	return static_cast<float>(std::cos(static_cast<double>(A)));
}

inline float Tan(float A)
{
	return static_cast<float>(std::tan(static_cast<double>(A)));
}

inline float Atan(float A)
{
	return static_cast<float>(std::atan(static_cast<double>(A)));
}

inline float Exp(float A)
{
	return static_cast<float>(std::exp(static_cast<double>(A)));
}

inline float Exp2(float A)
{
	return static_cast<float>(std::exp2(static_cast<double>(A)));
}

inline float Log2(float A)
{
	return static_cast<float>(std::log2(static_cast<double>(A)));
}

inline float Atan2(float Y, float X)
{
	return static_cast<float>(std::atan2(static_cast<double>(Y), static_cast<double>(X)));
}

/** VVM_Exec1f_log: A > 0 ? log(A) : 0. */
inline float Log(float A)
{
	return A > 0.f ? static_cast<float>(std::log(static_cast<double>(A))) : 0.f;
}

/** VVM_Exec1f_round (VectorRound): round half to even. */
inline float Round(float A)
{
	return FMath::RoundHalfToEven(A);
}

/** VVM_Exec1f_sign: 0 for +-0, else A >= 0 ? 1 : -1 (so NaN gives -1). */
inline float Sign(float A)
{
	return A == 0.f ? 0.f : (A >= 0.f ? 1.f : -1.f);
}

/** VVM_Exec1i_absi (VectorIntAbs): two's complement abs, so absi(INT_MIN) is INT_MIN. */
inline int32 AbsI(int32 A)
{
	return (int32)(A < 0 ? 0u - (uint32)A : (uint32)A);
}

/** VVM_Exec1i_signi: (A > 0) - (A < 0), so signi(0) is 0. */
inline int32 SignI(int32 A)
{
	return A == 0 ? 0 : (A > 0 ? 1 : -1);
}

/** VVM_Exec2i_divi (VVM_SafeIntDivide): x / 0 is 0 and INT_MIN / -1 is INT_MAX. */
inline int32 DivI(int32 A, int32 B)
{
	if (B == 0)
	{
		return 0;
	}
	if (B == -1 && A == MIN_int32)
	{
		return MAX_int32;
	}
	return A / B;
}

/** Remainder with the same divide-by-zero and overflow guards as DivI. */
inline int32 RemI(int32 A, int32 B)
{
	return (B == 0 || B == -1) ? 0 : A % B;
}

/** VVM_Exec3f_clamp (VectorClamp): min(max(X, Lo), Hi), so Hi wins when Lo > Hi. */
inline float Clamp(float X, float Lo, float Hi)
{
	return FMath::Min(FMath::Max(X, Lo), Hi);
}

/**
 * VVM_Exec3f_lerp (VectorLerp): B * T + A * (1 - T). This is not A + T * (B - A): the two differ when A and B are far
 * apart, for example lerp(1e20, 1, 1) is 1 here and 0 in the other form. Rounded as on SSE; NEON fuses the final
 * multiply-add, which can differ in the last bit.
 */
inline float Lerp(float A, float B, float T)
{
	const float AScaled = A * (1.f - T);
	return B * T + AScaled;
}

/** VVM_Exec3i_clampi (VectorIntClamp): min(max(X, Lo), Hi). */
inline int32 ClampI(int32 X, int32 Lo, int32 Hi)
{
	return FMath::Min(FMath::Max(X, Lo), Hi);
}

/** VectorVM booleans are full-width lane masks: compares produce all ones, and select / logic ops are bitwise. */
inline constexpr uint32 BoolMask(bool bValue)
{
	return bValue ? 0xFFFFFFFFu : 0u;
}

} // namespace UE::VectorVM::ConstantFold
