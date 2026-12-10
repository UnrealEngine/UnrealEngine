// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChannelAgnostic/SymmetricEigenDecomposition.h"

#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"

namespace Audio
{
	bool JacobiEigenDecompose(TArrayView<double> InOutMatrix, const int32 N, TArrayView<double> OutEigenvectors)
	{
		// Off-diagonal relative to diagonal, both as root-sum-of-squares.
		constexpr double RelativeOffDiagonalTolerance = 1e-12;
		constexpr double RelativeOffDiagonalToleranceSquared = RelativeOffDiagonalTolerance * RelativeOffDiagonalTolerance;

		// Typical inputs converge in under ten.
		constexpr int32 MaxSweeps = 64;

		check(N >= 0);
		check(InOutMatrix.Num() >= N * N);
		check(OutEigenvectors.Num() >= N * N);

		double* A = InOutMatrix.GetData();
		double* V = OutEigenvectors.GetData();

		FMemory::Memzero(V, sizeof(double) * N * N);
		for (int32 i = 0; i < N; ++i)
		{
			V[i * N + i] = 1.0;
		}

		for (int32 Sweep = 0; Sweep < MaxSweeps; ++Sweep)
		{
			double OffDiagonalSquared = 0.0;
			double DiagonalSquared = 0.0;
			for (int32 Row = 0; Row < N; ++Row)
			{
				DiagonalSquared += FMath::Square(A[Row * N + Row]);
				for (int32 Col = Row + 1; Col < N; ++Col)
				{
					OffDiagonalSquared += FMath::Square(A[Row * N + Col]);
				}
			}
			if (OffDiagonalSquared <= RelativeOffDiagonalToleranceSquared * DiagonalSquared)
			{
				return true;
			}

			for (int32 P = 0; P < N; ++P)
			{
				for (int32 Q = P + 1; Q < N; ++Q)
				{
					const double Apq = A[P * N + Q];
					if (Apq == 0.0)
					{
						continue;
					}

					// Rotation that zeroes A[P][Q], via tan for accuracy when the diagonals are close (Numerical Recipes 11.1).
					const double Theta = (A[Q * N + Q] - A[P * N + P]) / (2.0 * Apq);
					const double Tan = (Theta >= 0.0 ? 1.0 : -1.0) / (FMath::Abs(Theta) + FMath::Sqrt(Theta * Theta + 1.0));
					const double Cos = 1.0 / FMath::Sqrt(Tan * Tan + 1.0);
					const double Sin = Tan * Cos;

					// A = J^T A J, columns then rows, and V = V J.
					for (int32 K = 0; K < N; ++K)
					{
						double* RowK = A + K * N;
						const double Akp = RowK[P];
						const double Akq = RowK[Q];
						RowK[P] = Cos * Akp - Sin * Akq;
						RowK[Q] = Sin * Akp + Cos * Akq;
					}

					double* RowP = A + P * N;
					double* RowQ = A + Q * N;
					for (int32 K = 0; K < N; ++K)
					{
						const double Apk = RowP[K];
						const double Aqk = RowQ[K];
						RowP[K] = Cos * Apk - Sin * Aqk;
						RowQ[K] = Sin * Apk + Cos * Aqk;
					}

					for (int32 K = 0; K < N; ++K)
					{
						double* VRowK = V + K * N;
						const double Vkp = VRowK[P];
						const double Vkq = VRowK[Q];
						VRowK[P] = Cos * Vkp - Sin * Vkq;
						VRowK[Q] = Sin * Vkp + Cos * Vkq;
					}
				}
			}
		}

		return false;
	}
}
