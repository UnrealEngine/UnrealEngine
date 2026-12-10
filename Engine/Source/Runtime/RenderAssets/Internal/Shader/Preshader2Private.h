// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	Preshader2Private.h: Shared internal helpers for Preshader2.
=============================================================================*/

#pragma once

#include "Shader/Preshader2.h"

namespace UE::Preshader2
{

// Matches GetSafeDivisor in ShaderValue.cpp -- clamps near-zero divisors to avoid inf/NaN.
template<typename T>
FORCENOINLINE static T GetSafeDivisor(T Number)
{
	if (FMath::Abs(Number) < (T)UE_DELTA)
	{
		return (Number < 0) ? -(T)UE_DELTA : (T)UE_DELTA;
	}
	return Number;
}

template<>
FORCENOINLINE inline int32 GetSafeDivisor<int32>(int32 Number)
{
	return Number != 0 ? Number : 1;
}

// Leaves float divisors as they are.  Integer division by zero traps, so a zero integer divisor still becomes 1.
template<typename T>
static T GetUnclampedDivisor(T Number)
{
	if constexpr (std::is_integral_v<T>)
	{
		return Number != 0 ? Number : 1;
	}
	else
	{
		return Number;
	}
}

struct FOpAbs { template<typename T> static T Call(T Value) { return FMath::Abs(Value); } };
struct FOpACos { template<typename T> static T Call(T Value) { return FMath::Acos(Value); } };
struct FOpASin { template<typename T> static T Call(T Value) { return FMath::Asin(Value); } };
struct FOpATan { template<typename T> static T Call(T Value) { return FMath::Atan(Value); } };
struct FOpCeil { template<typename T> static T Call(T Value) { return FMath::CeilToFloat(Value); } };
struct FOpCos { template<typename T> static T Call(T Value) { return FMath::Cos(Value); } };
struct FOpExponential { template<typename T> static T Call(T Value) { return FMath::Exp(Value); } };
struct FOpExponential2 { template<typename T> static T Call(T Value) { return FMath::Exp2(Value); } };
struct FOpFloor { template<typename T> static T Call(T Value) { return FMath::FloorToFloat(Value); } };
struct FOpFrac { template<typename T> static T Call(T Value) { return FMath::Frac(Value); } };
struct FOpFractional { template<typename T> static T Call(T Value) { return FMath::Fractional(Value); } };
struct FOpLogarithm { template<typename T> static T Call(T Value) { return FMath::Loge(Value); } };
struct FOpLogarithm2 { template<typename T> static T Call(T Value) { return FMath::Log2(Value); } };
struct FOpLogarithm10 { template<typename T> static T Call(T Value)
{
	static const T LogToLog10 = (T)1.0 / FMath::Loge((T)10);
	return FMath::Loge(Value) * LogToLog10;
}};
struct FOpNegate { template<typename T> static T Call(T Value) { return -Value; } };
struct FOpReciprocal { template<typename T> static T Call(T Value) { return (T)1 / GetSafeDivisor(Value); } };
struct FOpReciprocalUnclamped { template<typename T> static T Call(T Value) { return (T)1 / Value; } };
struct FOpRound { template<typename T> static T Call(T Value) { return FMath::RoundToFloat(Value); } };
struct FOpSaturate { template<typename T> static T Call(T Value) { return FMath::Clamp(Value, (T)0, (T)1); } };
struct FOpSign { template<typename T> static T Call(T Value) { return FMath::Sign(Value); } };
struct FOpSin { template<typename T> static T Call(T Value) { return FMath::Sin(Value); } };
struct FOpSqrt { template<typename T> static T Call(T Value) { return FMath::Sqrt(Value); } };
struct FOpTan { template<typename T> static T Call(T Value) { return FMath::Tan(Value); } };
struct FOpTruncate { template<typename T> static T Call(T Value) { return FMath::TruncToFloat(Value); } };

struct FOpAdd { template<typename T> static T Call(T A, T B) { return A + B; } };
struct FOpSubtract { template<typename T> static T Call(T A, T B) { return A - B; } };
struct FOpMultiply { template<typename T> static T Call(T A, T B) { return A * B; } };
struct FOpDivide { template<typename T> static T Call(T A, T B) { return A / GetSafeDivisor(B); } };
struct FOpDivideUnclamped { template<typename T> static T Call(T A, T B) { return A / GetUnclampedDivisor(B); } };
struct FOpMin { template<typename T> static T Call(T A, T B) { return FMath::Min(A, B); } };
struct FOpMax { template<typename T> static T Call(T A, T B) { return FMath::Max(A, B); } };
struct FOpATan2 { template<typename T> static T Call(T A, T B) { return FMath::Atan2(A, B); } };

// Note:  we are not defining a separate opcode for Fmod and Modulo.  Operations on integer will do Modulo, while operations on float will do Fmod.
struct FOpFmod
{
	static float Call(float A, float B) { return FMath::Fmod(A, GetSafeDivisor(B)); }
	static double Call(double A, double B) { return FMath::Fmod(A, GetSafeDivisor(B)); }
	static int32 Call(int32 A, int32 B) { return A % GetSafeDivisor(B); }
};

struct FOpFmodUnclamped
{
	// Not FMath::Fmod, which returns 0 for divisors close to zero and ensures on zero.
	static float Call(float A, float B) { return fmodf(A, B); }
	static double Call(double A, double B) { return fmod(A, B); }
	static int32 Call(int32 A, int32 B) { return A % GetUnclampedDivisor(B); }
};

// Logical ops, assuming canonical 0 / 1 predicate inputs.
struct FOpNot { static int32 Call(int32 A) { return A ^ 1; } };
struct FOpAnd { static int32 Call(int32 A, int32 B) { return A & B; } };
struct FOpOr { static int32 Call(int32 A, int32 B) { return A | B; } };

// Comparisons.  bUnorderedResult is the result when either floating point input is NaN.
struct FOpLessThan { static constexpr bool bUnorderedResult = false; template<typename T> static bool Call(T A, T B) { return A < B; } };
struct FOpLessThanOrEqual { static constexpr bool bUnorderedResult = false; template<typename T> static bool Call(T A, T B) { return A <= B; } };
struct FOpEqual { static constexpr bool bUnorderedResult = false; template<typename T> static bool Call(T A, T B) { return A == B; } };
struct FOpNotEqual { static constexpr bool bUnorderedResult = true; template<typename T> static bool Call(T A, T B) { return A != B; } };

// Ops that aren't per-component.  These are dummy structures for template specialization or overloading, and don't need an operator implementation.
// Unary.
struct FOpCast {};
struct FOpLength {};
struct FOpNormalize {};

// Binary.
struct FOpCross {};
struct FOpDot {};

// Custom.
struct FOpConstant {};
struct FOpMove {};
struct FOpMoveForFixup {};

// Packed bool conversions.
struct FOpUnpackBool {};
struct FOpPackBool {};

inline float& AsFloat(void* Buffer, int32 Offset, int32 Index)
{
	return ((float*)Buffer)[Offset + Index];
}

inline double& AsDouble(void* Buffer, int32 Offset, int32 Index)
{
	// Offset is always in 32-bit words, while Index applies to the double type, so the Index gets doubled.
	return (double&)((int32*)Buffer)[Offset + Index * 2];
}

inline int32& AsInt(void* Buffer, int32 Offset, int32 Index)
{
	return ((int32*)Buffer)[Offset + Index];
}

inline uint16 FetchOffset(const uint8* Ptr)
{
	return (uint16)Ptr[0] | ((uint16)Ptr[1] << 8);
}

// Increments OpcodePtr by the size of T.
template<typename T>
inline void FetchDataValue(const uint8*& OpcodePtr, T& Value)
{
	FMemory::Memcpy(&Value, OpcodePtr, sizeof(T));
	OpcodePtr += sizeof(T);
}

} // namespace UE::Preshader2
