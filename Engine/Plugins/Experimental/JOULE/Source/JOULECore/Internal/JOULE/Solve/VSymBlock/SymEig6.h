// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "HAL/Platform.h"
#include <Eigen/Eigenvalues>
#include <cmath>

/**
 * I tried quite a few things here, 
 * 0 - Jacobi sweeps with real trig
 * 1 - Eigen solver
 * 2 - Same sweep but with another identity to avoid tigs
 * 
 * But the subtle numeric changes really cascade down, so I'm a bit stuck here.
 */
#define JOULE_PD6_VARIANT 0

namespace JOULE
{
	inline constexpr int32  GJacobiSweeps = 60;
	inline constexpr double GJacobiOffTol = 1e-28;

#if JOULE_PD6_VARIANT != 1
	inline void SymEig6(double A[6][6], double Vec[6][6], double Lambda[6])
	{
		for (int32 a = 0; a < 6; ++a)
		{
			for (int32 b = 0; b < 6; ++b)
			{
				Vec[a][b] = (a == b) ? 1.0 : 0.0;
			}
		}

		for (int32 Sweep = 0; Sweep < GJacobiSweeps; ++Sweep)
		{
			double DiagSq = 0;
			double OffSq = 0;
			for (int32 p = 0; p < 6; ++p)
			{
				DiagSq += A[p][p] * A[p][p];
				for (int32 q = p + 1; q < 6; ++q)
				{
					OffSq += A[p][q] * A[p][q];
				}
			}

			// Good enough?
			if (OffSq <= GJacobiOffTol * (DiagSq + Geometry::GTinyDenom))
			{
				break;
			}

			for (int32 p = 0; p < 6; ++p)
			{
				for (int32 q = p + 1; q < 6; ++q)
				{
					double apq = A[p][q];
					if (apq == 0.0)
					{
						continue;
					}
					double app = A[p][p];
					double aqq = A[q][q];
					
					// Identity or trig?
#if JOULE_PD6_VARIANT == 2
					const double Theta = (aqq - app) / (2.0 * apq);
					const double t = (Theta >= 0.0 ? 1.0 : -1.0) / (std::fabs(Theta) + std::sqrt(Theta * Theta + 1.0));
					const double c = 1.0 / std::sqrt(t * t + 1.0);
					const double s = t * c;
#else
					double phi = 0.5 * std::atan2(2.0 * apq, aqq - app);
					double c = std::cos(phi);
					double s = std::sin(phi);
#endif
					
					for (int32 k = 0; k < 6; ++k)
					{
						double akp = A[k][p];
						double akq = A[k][q];
						A[k][p] = c * akp - s * akq;
						A[k][q] = s * akp + c * akq;
					}
					
					for (int32 k = 0; k < 6; ++k)
					{
						double apk = A[p][k];
						double aqk = A[q][k];
						A[p][k] = c * apk - s * aqk;
						A[q][k] = s * apk + c * aqk;
					}
					
					for (int32 k = 0; k < 6; ++k)
					{
						double vkp = Vec[k][p];
						double vkq = Vec[k][q];
						Vec[k][p] = c * vkp - s * vkq;
						Vec[k][q] = s * vkp + c * vkq;
					}
				}
			}
		}

		for (int32 i = 0; i < 6; ++i)
		{
			Lambda[i] = A[i][i];
		}
	}
#endif

#if JOULE_PD6_VARIANT == 1
	inline void MakePd6(double H[6][6])
	{
		Eigen::Matrix<double, 6, 6> M;
		for (int32 a = 0; a < 6; ++a)
		{
			for (int32 b = 0; b < 6; ++b)
			{
				M(a, b) = 0.5 * (H[a][b] + H[b][a]);
			}
		}

		Eigen::SelfAdjointEigenSolver<Eigen::Matrix<double, 6, 6>> Es(M);
		const Eigen::Matrix<double, 6, 1> Lambda = Es.eigenvalues().cwiseMax(0.0);
		M = Es.eigenvectors() * Lambda.asDiagonal() * Es.eigenvectors().transpose();

		for (int32 a = 0; a < 6; ++a)
		{
			for (int32 b = 0; b < 6; ++b)
			{
				H[a][b] = M(a, b);
			}
		}
	}
#else
	inline void MakePd6(double H[6][6])
	{
		double A[6][6];
		double Norm = 0.0;
		for (int32 a = 0; a < 6; ++a)
		{
			for (int32 b = 0; b < 6; ++b)
			{
				A[a][b] = 0.5 * (H[a][b] + H[b][a]);
				Norm = std::fmax(Norm, std::fabs(A[a][b]));
			}
		}

		if (Norm <= 0.0)
		{
			for (int32 a = 0; a < 6; ++a)
			{
				for (int32 b = 0; b < 6; ++b)
				{
					H[a][b] = 0.0;
				}
			}
			return;
		}

		double InvNorm = 1.0 / Norm;
		for (int32 a = 0; a < 6; ++a)
		{
			for (int32 b = 0; b < 6; ++b)
			{
				A[a][b] *= InvNorm;
			}
		}

		double Vec[6][6];
		double Lambda[6];
		SymEig6(A, Vec, Lambda);

		for (int32 i = 0; i < 6; ++i)
		{
			Lambda[i] = (Lambda[i] < 0.0) ? 0.0 : Lambda[i] * Norm;
		}

		for (int32 a = 0; a < 6; ++a)
		{
			for (int32 b = 0; b < 6; ++b)
			{
				double Sum = 0;
				for (int32 i = 0; i < 6; ++i)
				{
					Sum += Vec[a][i] * Lambda[i] * Vec[b][i];
				}
				H[a][b] = Sum;
			}
		}
	}
#endif
}
