// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/VectorRegister.h"

namespace JOULE
{
	struct FMask4
	{
		VectorRegister4Double R;
	};

	struct FSimd4
	{
		VectorRegister4Double R;

		FSimd4() = default;
		FSimd4(VectorRegister4Double InR) : R(InR) { }
		FSimd4(double S) : R(MakeVectorRegisterDouble(S, S, S, S)) { }
	};

	FORCEINLINE FSimd4 operator+(FSimd4 A, FSimd4 B) { return VectorAdd(A.R, B.R); }
	FORCEINLINE FSimd4 operator-(FSimd4 A, FSimd4 B) { return VectorSubtract(A.R, B.R); }
	FORCEINLINE FSimd4 operator*(FSimd4 A, FSimd4 B) { return VectorMultiply(A.R, B.R); }
	FORCEINLINE FSimd4 operator/(FSimd4 A, FSimd4 B) { return VectorDivide(A.R, B.R); }
	FORCEINLINE FSimd4 operator-(FSimd4 A) { return VectorNegate(A.R); }

	FORCEINLINE FSimd4& operator+=(FSimd4& A, FSimd4 B) { A.R = VectorAdd(A.R, B.R); return A; }
	FORCEINLINE FSimd4& operator-=(FSimd4& A, FSimd4 B) { A.R = VectorSubtract(A.R, B.R); return A; }
	FORCEINLINE FSimd4& operator*=(FSimd4& A, FSimd4 B) { A.R = VectorMultiply(A.R, B.R); return A; }
	FORCEINLINE FSimd4& operator/=(FSimd4& A, FSimd4 B) { A.R = VectorDivide(A.R, B.R); return A; }

	FORCEINLINE FMask4 operator>(FSimd4 A, FSimd4 B) { return FMask4{ VectorCompareGT(A.R, B.R) }; }
	FORCEINLINE FMask4 operator<(FSimd4 A, FSimd4 B) { return FMask4{ VectorCompareGT(B.R, A.R) }; }
	FORCEINLINE FMask4 operator>=(FSimd4 A, FSimd4 B) { return FMask4{ VectorCompareGE(A.R, B.R) }; }
	FORCEINLINE FMask4 operator<=(FSimd4 A, FSimd4 B) { return FMask4{ VectorCompareGE(B.R, A.R) }; }
	FORCEINLINE FMask4 operator==(FSimd4 A, FSimd4 B) { return FMask4{ VectorCompareEQ(A.R, B.R) }; }

	FORCEINLINE FSimd4 VSelect(FMask4 M, FSimd4 IfTrue, FSimd4 IfFalse) { return VectorSelect(M.R, IfTrue.R, IfFalse.R); }
	FORCEINLINE FSimd4 VSqrt(FSimd4 A) { return VectorSqrt(A.R); }
	FORCEINLINE FSimd4 VMin(FSimd4 A, FSimd4 B) { return VectorMin(A.R, B.R); }
	FORCEINLINE FSimd4 VMax(FSimd4 A, FSimd4 B) { return VectorMax(A.R, B.R); }
	FORCEINLINE FSimd4 VAbs(FSimd4 A) { return VectorAbs(A.R); }
	FORCEINLINE FSimd4 VFma(FSimd4 A, FSimd4 B, FSimd4 C) { return VectorMultiplyAdd(A.R, B.R, C.R); }
	FORCEINLINE FSimd4 VFnma(FSimd4 A, FSimd4 B, FSimd4 C) { return VectorNegateMultiplyAdd(A.R, B.R, C.R); }
	FORCEINLINE FMask4 MaskAnd(FMask4 A, FMask4 B) { return FMask4{ VectorBitwiseAnd(A.R, B.R) }; }
	FORCEINLINE FMask4 MaskOr(FMask4 A, FMask4 B) { return FMask4{ VectorBitwiseOr(A.R, B.R) }; }

	FORCEINLINE bool AllTrue(FMask4 M) { AlignedDouble4 Lanes(M.R); return Lanes[0] != 0.0 && Lanes[1] != 0.0 && Lanes[2] != 0.0 && Lanes[3] != 0.0; }

	FORCEINLINE FSimd4 Gather4(double A, double B, double C, double D) { return MakeVectorRegisterDouble(A, B, C, D); }

	FORCEINLINE void Store4(FSimd4 V, double& OutA, double& OutB, double& OutC, double& OutD)
	{
		AlignedDouble4 Tmp(V.R);
		OutA = Tmp[0];
		OutB = Tmp[1];
		OutC = Tmp[2];
		OutD = Tmp[3];
	}

	FORCEINLINE double Lane(FSimd4 V, int32 Index)
	{
		AlignedDouble4 Tmp(V.R);
		return Tmp[Index];
	}
}
