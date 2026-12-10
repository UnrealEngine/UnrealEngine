// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/PBDSpringConstraintsBase.h"
#include "ChaosStats.h"
#include "Chaos/ImplicitQRSVD.h"
#include "Chaos/GraphColoring.h"
#include "Chaos/Framework/Parallel.h"
#include "Chaos/XPBDCorotatedConstraints.h"


namespace Chaos::Softs
{
	class FBlendedXPBDCorotatedTetrahedralConstraints : public FXPBDCorotatedTetrahedralConstraints
	{

		typedef FXPBDCorotatedTetrahedralConstraints Base;
		using Base::MeshConstraints;
		using Base::LambdaArray;
		using Base::Measure;
		using Base::DmInverse;
		using Base::Lambda;
		using Base::bRecordMetric;

	public:
		//this one only accepts tetmesh input and mesh
		CHAOS_API FBlendedXPBDCorotatedTetrahedralConstraints(
			const FSolverParticles& InParticles,
			const TArray<TVector<int32, 4>>& InMesh,
			const bool bRecordMetricIn = true,
			const FSolverReal& EMesh = (FSolverReal)10.0,
			const FSolverReal& NuMesh = (FSolverReal).3,
			const FSolverReal& InZeta = (FSolverReal)1.);

		//this one only accepts tetmesh input and mesh
		CHAOS_API FBlendedXPBDCorotatedTetrahedralConstraints(
			const FSolverParticles& InParticles,
			const TArray<TVector<int32, 4>>& InMesh,
			const TArray<FSolverReal>& EMeshArray,
			const FSolverReal& NuMesh = (FSolverReal).3,
			const bool bRecordMetricIn = false,
			const FSolverReal& InZeta = (FSolverReal)1.);

		// Per element stiffness, incompressibility and inflation on a particle range
		CHAOS_API FBlendedXPBDCorotatedTetrahedralConstraints(
			const FSolverParticlesRange& InParticles,
			const TArray<TVector<int32, 4>>& InMesh,
			const TArray<FSolverReal>& EMeshArray,
			const TArray<FSolverReal>& NuMeshArray,
			TArray<FSolverReal>&& AlphaJMeshArray,
			const FDeformableXPBDCorotatedParams& InParams,
			const FSolverReal InZeta,
			const FSolverReal& NuMesh = (FSolverReal).3,
			const bool bRecordMetricIn = false,
			const bool bDoColoring = true);

		FBlendedXPBDCorotatedTetrahedralConstraints(
			const FSolverParticles& InParticles,
			const TArray<TVector<int32, 4>>& InMesh,
			const TArray<FSolverReal>& EMeshArray,
			const TArray<FSolverReal>& NuMeshArray,
			TArray<FSolverReal>&& AlphaJMeshArray,
			const FDeformableXPBDCorotatedParams& InParams,
			const FSolverReal InZeta,
			const FSolverReal& NuMesh = (FSolverReal).3,
			const bool bRecordMetricIn = false,
			const bool bDoColoring = true)
			: FBlendedXPBDCorotatedTetrahedralConstraints(
				FSolverParticlesRange(InParticles),
				InMesh, EMeshArray, NuMeshArray, MoveTemp(AlphaJMeshArray),
				InParams, InZeta, NuMesh, bRecordMetricIn, bDoColoring)
		{}

		virtual ~FBlendedXPBDCorotatedTetrahedralConstraints() = default;

		CHAOS_API virtual void ApplyInSerial(FSolverParticlesRange& Particles, const FSolverReal Dt, const int32 ElementIndex) const override;

		CHAOS_API virtual void Init() const override;

	protected:
		CHAOS_API virtual TVec4<TVector<FSolverReal, 3>> GetDeterminantDelta(const FSolverParticlesRange& Particles, const FSolverReal Dt, const int32 ElementIndex, const FSolverReal Tol = (FSolverReal)1e-3) const override;

		CHAOS_API virtual TVec4<TVector<FSolverReal, 3>> GetPolarDelta(const FSolverParticlesRange& Particles, const FSolverReal Dt, const int32 ElementIndex, const FSolverReal Tol = (FSolverReal)1e-3) const override;

	private:
		void InitContributions();

		// The constructors without inflation leave AlphaJArray empty, which means no inflation
		FSolverReal GetAlphaJ(const int32 ElementIndex) const;

		FSolverReal Zeta;
		mutable TArray<TVec4<TVector<FSolverReal, 3>>> C1Contribution;
		mutable TArray<TVec4<TVector<FSolverReal, 3>>> C2Contribution;
	};

	template <typename T, typename ParticleType>
	using FBlendedXPBDCorotatedConstraints UE_DEPRECATED(5.8, "Deprecated. this class is to be deleted, use FBlendedXPBDCorotatedTetrahedralConstraints instead") = FBlendedXPBDCorotatedTetrahedralConstraints;

}  // End namespace Chaos::Softs

