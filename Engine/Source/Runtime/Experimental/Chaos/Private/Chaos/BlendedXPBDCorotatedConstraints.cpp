// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Chaos/BlendedXPBDCorotatedConstraints.h"

namespace Chaos::Softs
{
	FBlendedXPBDCorotatedTetrahedralConstraints::FBlendedXPBDCorotatedTetrahedralConstraints(
		const FSolverParticles& InParticles,
		const TArray<TVector<int32, 4>>& InMesh,
		const bool bRecordMetricIn,
		const FSolverReal& EMesh,
		const FSolverReal& NuMesh,
		const FSolverReal& InZeta)
		: Base(InParticles, InMesh, bRecordMetricIn, EMesh, NuMesh), Zeta(FMath::Clamp(InZeta, (FSolverReal)0., (FSolverReal)1.))
	{
		InitContributions();
	}

	FBlendedXPBDCorotatedTetrahedralConstraints::FBlendedXPBDCorotatedTetrahedralConstraints(
		const FSolverParticles& InParticles,
		const TArray<TVector<int32, 4>>& InMesh,
		const TArray<FSolverReal>& EMeshArray,
		const FSolverReal& NuMesh,
		const bool bRecordMetricIn,
		const FSolverReal& InZeta)
		: Base(InParticles, InMesh, EMeshArray, NuMesh, bRecordMetricIn), Zeta(FMath::Clamp(InZeta, (FSolverReal)0., (FSolverReal)1.))
	{
		InitContributions();
	}

	FBlendedXPBDCorotatedTetrahedralConstraints::FBlendedXPBDCorotatedTetrahedralConstraints(
		const FSolverParticlesRange& InParticles,
		const TArray<TVector<int32, 4>>& InMesh,
		const TArray<FSolverReal>& EMeshArray,
		const TArray<FSolverReal>& NuMeshArray,
		TArray<FSolverReal>&& AlphaJMeshArray,
		const FDeformableXPBDCorotatedParams& InParams,
		const FSolverReal InZeta,
		const FSolverReal& NuMesh,
		const bool bRecordMetricIn,
		const bool bDoColoring)
		: Base(InParticles, InMesh, EMeshArray, NuMeshArray, MoveTemp(AlphaJMeshArray), InParams, NuMesh, bRecordMetricIn, bDoColoring)
		, Zeta(FMath::Clamp(InZeta, (FSolverReal)0., (FSolverReal)1.))
	{
		InitContributions();
	}

	void FBlendedXPBDCorotatedTetrahedralConstraints::ApplyInSerial(FSolverParticlesRange& Particles, const FSolverReal Dt, const int32 ElementIndex) const
	{
		TVec4<TVector<FSolverReal, 3>> PolarDelta = GetPolarDelta(Particles, Dt, ElementIndex);

		for (int i = 0; i < 4; i++)
		{
			Particles.P(MeshConstraints[ElementIndex][i]) += PolarDelta[i];
		}

		TVec4<TVector<FSolverReal, 3>> DetDelta = GetDeterminantDelta(Particles, Dt, ElementIndex);

		for (int i = 0; i < 4; i++)
		{
			Particles.P(MeshConstraints[ElementIndex][i]) += DetDelta[i];
		}
	}

	void FBlendedXPBDCorotatedTetrahedralConstraints::Init() const
	{
		for (FSolverReal& Lambdas : LambdaArray) { Lambdas = (FSolverReal)0.; }
		C1Contribution.Init(TVec4<TVector<FSolverReal, 3>>(TVector<FSolverReal, 3>((FSolverReal)0.)), MeshConstraints.Num());
		C2Contribution.Init(TVec4<TVector<FSolverReal, 3>>(TVector<FSolverReal, 3>((FSolverReal)0.)), MeshConstraints.Num());
	}

	TVec4<TVector<FSolverReal, 3>> FBlendedXPBDCorotatedTetrahedralConstraints::GetDeterminantDelta(const FSolverParticlesRange& Particles, const FSolverReal Dt, const int32 ElementIndex, const FSolverReal Tol) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(STAT_ChaosBlendedXPBDCorotatedApplyDet);

		const PMatrix<FSolverReal, 3, 3> Fe = Base::F(ElementIndex, Particles);
		PMatrix<FSolverReal, 3, 3> DmInvT = Base::ElementDmInv(ElementIndex).GetTransposed();

		FSolverReal J = Fe.Determinant();
		const FSolverReal AlphaJ = GetAlphaJ(ElementIndex);
		if (J - AlphaJ < Tol)
		{
			return TVec4<TVector<FSolverReal, 3>>(TVector<FSolverReal, 3>((FSolverReal)0.));
		}

		TVec4<TVector<FSolverReal, 3>> dC2 = Base::GetDeterminantGradient(Fe, DmInvT);

		FSolverReal AlphaTilde = (FSolverReal)2. / (Dt * Dt * Base::LambdaElementArray[ElementIndex] * Measure[ElementIndex]);

		FSolverReal DLambda = (AlphaJ - J) - AlphaTilde * LambdaArray[2 * ElementIndex + 1];

		FSolverReal Denom = AlphaTilde;
		for (int i = 0; i < 4; i++)
		{
			for (int j = 0; j < 3; j++)
			{
				Denom += dC2[i][j] * Particles.InvM(MeshConstraints[ElementIndex][i]) * dC2[i][j];
			}
		}
		DLambda /= Denom;
		LambdaArray[2 * ElementIndex + 1] += DLambda;
		TVec4<TVector<FSolverReal, 3>> Delta2(TVector<FSolverReal, 3>((FSolverReal)0.));
		for (int i = 0; i < 4; i++)
		{
			for (int j = 0; j < 3; j++)
			{
				Delta2[i][j] = Particles.InvM(MeshConstraints[ElementIndex][i]) * dC2[i][j] * DLambda;
			}
		}
		TVec4<TVector<FSolverReal, 3>> Delta1(TVector<FSolverReal, 3>((FSolverReal)0.));
		for (int i = 0; i < 4; i++)
		{
			for (int j = 0; j < 3; j++)
			{
				Delta1[i][j] = Particles.InvM(MeshConstraints[ElementIndex][i])
					* dC2[i][j] * LambdaArray[2 * ElementIndex + 1] - C2Contribution[ElementIndex][i][j];
			}
		}
		TVec4<TVector<FSolverReal, 3>> Delta(TVector<FSolverReal, 3>((FSolverReal)0.));
		for (int i = 0; i < 4; i++)
		{
			Delta[i] = Zeta * Delta1[i] + ((FSolverReal)1. - Zeta) * Delta2[i];
		}

		for (int i = 0; i < 4; i++)
		{
			C2Contribution[ElementIndex][i] += Delta[i];
		}

		return Delta;
	}

	TVec4<TVector<FSolverReal, 3>> FBlendedXPBDCorotatedTetrahedralConstraints::GetPolarDelta(const FSolverParticlesRange& Particles, const FSolverReal Dt, const int32 ElementIndex, const FSolverReal Tol) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(STAT_ChaosBlendedXPBDCorotatedApplyPolar);
		SCOPE_CYCLE_COUNTER(STAT_ChaosXPBDCorotatedPolar);
		const PMatrix<FSolverReal, 3, 3> Fe = Base::F(ElementIndex, Particles);

		PMatrix<FSolverReal, 3, 3> Re((FSolverReal)0.), Se((FSolverReal)0.);

		Chaos::PolarDecomposition(Fe, Re, Se);

		Re *= FGenericPlatformMath::Pow(GetAlphaJ(ElementIndex), (FSolverReal)1. / (FSolverReal)3.);

		FSolverReal C1 = (FSolverReal)0.;
		for (int i = 0; i < 3; i++)
		{
			for (int j = 0; j < 3; j++)
			{
				C1 += FMath::Square((Fe - Re).GetAt(i, j));
			}
		}
		C1 = FMath::Sqrt(C1);

		if (C1 < Tol)
		{
			return TVec4<TVector<FSolverReal, 3>>(TVector<FSolverReal, 3>((FSolverReal)0.));
		}

		PMatrix<FSolverReal, 3, 3> DmInvT = Base::ElementDmInv(ElementIndex).GetTransposed();

		TVec4<TVector<FSolverReal, 3>> dC1 = Base::GetPolarGradient(Fe, Re, DmInvT, C1);

		FSolverReal AlphaTilde = (FSolverReal)1. / (Dt * Dt * Base::MuElementArray[ElementIndex] * Measure[ElementIndex]);

		FSolverReal DLambda = -C1 - AlphaTilde * LambdaArray[2 * ElementIndex + 0];

		FSolverReal Denom = AlphaTilde;
		for (int i = 0; i < 4; i++)
		{
			for (int j = 0; j < 3; j++)
			{
				Denom += dC1[i][j] * Particles.InvM(MeshConstraints[ElementIndex][i]) * dC1[i][j];
			}
		}
		DLambda /= Denom;
		LambdaArray[2 * ElementIndex + 0] += DLambda;

		TVec4<TVector<FSolverReal, 3>> Delta2(TVector<FSolverReal, 3>((FSolverReal)0.));
		for (int i = 0; i < 4; i++)
		{
			for (int j = 0; j < 3; j++)
			{
				Delta2[i][j] = Particles.InvM(MeshConstraints[ElementIndex][i]) * dC1[i][j] * DLambda;
			}
		}
		TVec4<TVector<FSolverReal, 3>> Delta1(TVector<FSolverReal, 3>((FSolverReal)0.));
		for (int i = 0; i < 4; i++)
		{
			for (int j = 0; j < 3; j++)
			{
				Delta1[i][j] = Particles.InvM(MeshConstraints[ElementIndex][i])
					* dC1[i][j] * LambdaArray[2 * ElementIndex + 0] - C1Contribution[ElementIndex][i][j];
			}
		}
		TVec4<TVector<FSolverReal, 3>> Delta(TVector<FSolverReal, 3>((FSolverReal)0.));
		for (int i = 0; i < 4; i++)
		{
			Delta[i] = Zeta * Delta1[i] + ((FSolverReal)1. - Zeta) * Delta2[i];
		}

		for (int i = 0; i < 4; i++)
		{
			C1Contribution[ElementIndex][i] += Delta[i];
		}

		return Delta;
	}

	void FBlendedXPBDCorotatedTetrahedralConstraints::InitContributions()
	{
		C1Contribution.Init(TVec4<TVector<FSolverReal, 3>>(TVector<FSolverReal, 3>((FSolverReal)0.)), MeshConstraints.Num());
		C2Contribution.Init(TVec4<TVector<FSolverReal, 3>>(TVector<FSolverReal, 3>((FSolverReal)0.)), MeshConstraints.Num());
	}

	FSolverReal FBlendedXPBDCorotatedTetrahedralConstraints::GetAlphaJ(const int32 ElementIndex) const
	{
		return Base::AlphaJArray.IsValidIndex(ElementIndex) ? Base::AlphaJArray[ElementIndex] : (FSolverReal)1.;
	}
}  // End namespace Chaos::Softs
