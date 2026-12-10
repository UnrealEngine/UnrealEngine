// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/CollectionEmbeddedSpringConstraintFacade.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/Core.h"
#include "Chaos/PBDFlatWeightMap.h"
#include "Chaos/PBDSoftsEvolutionFwd.h"
#include "Chaos/PBDSoftsSolverParticles.h"
#include "Chaos/SoftsSolverParticlesRange.h"
#include "Containers/Array.h"

namespace Chaos
{
	class FDebugDrawHandle;
}
struct FDeformableDebugDrawParams;

namespace Chaos::Softs
{

	class FPBDUnilateralTetConstraints
	{
	public:
		static constexpr FSolverReal MinStiffness = (FSolverReal)0;
		static constexpr FSolverReal MaxStiffness = (FSolverReal)1.f;
		static constexpr FSolverReal DefaultStiffness = (FSolverReal)0.5f;

		CHAOS_API FPBDUnilateralTetConstraints(
			const FSolverParticlesRange& Particles,
			TArray<TVector<int32, 4>>&& InConstraints,
			TArray<FSolverReal>&& InVolumes,
			FSolverReal InStiffness,
			int32 InMaxNumIters);

		/** Tets between two particle ranges, the vertex (constraint index 0) in SourceParticles and the face (indices 1 to 3) in TargetParticles. */
		CHAOS_API FPBDUnilateralTetConstraints(
			const FSolverParticlesRange& SourceParticles,
			const FSolverParticlesRange& TargetParticles,
			TArray<TVector<int32, 4>>&& InConstraints,
			TArray<FSolverReal>&& InVolumes,
			FSolverReal InStiffness,
			int32 InMaxNumIters);

		~FPBDUnilateralTetConstraints() = default;

		void ApplyProperties(const FSolverReal /*Dt*/, const int32 /*NumIterations*/)
		{
		}

		CHAOS_API void Apply(FSolverParticlesRange& Particles, const FSolverReal Dt) const;

		/** Apply the tets built between two particle ranges. */
		CHAOS_API void Apply(FSolverParticlesRange& SourceParticles, FSolverParticlesRange& TargetParticles, const FSolverReal Dt) const;

		const TArray<TVector<int32, 4>>& GetConstraints() const { return Constraints; }

#if CHAOS_DEBUG_DRAW
		const TArray<bool>& GetConstraintIsActive() const { return ConstraintIsActive; }

		CHAOS_API void DebugDraw(const FSolverParticlesRange& Particles, const Chaos::FDebugDrawHandle& Handle, const FDeformableDebugDrawParams& Params) const;
#endif

	private:

		void TrimKinematicConstraints(const FSolverParticlesRange& SourceParticles, const FSolverParticlesRange& TargetParticles);
		void InitColor(const FSolverParticlesRange& Particles);

		void ApplyVolumeConstraint(FSolverParticlesRange& SourceParticles, FSolverParticlesRange& TargetParticles) const;
#if INTEL_ISPC
		void ApplyVolumeConstraint_ISPC(FSolverParticlesRange& Particles, const FSolverReal Dt) const {}
#endif

		TArray<TVector<int32, 4>> Constraints;
		TArray<FSolverReal> Volumes;

		TArray<int32> ConstraintsPerColorStartIndex; // Constraints are ordered so each batch is contiguous. This is ColorNum + 1 length so it can be used as start and end.

#if CHAOS_DEBUG_DRAW
		// Used for debug draw to show which constraints were active last apply
		mutable TArray<bool> ConstraintIsActive;
#endif

	protected:
		FSolverReal Stiffness;
		int32 MaxNumIters;
	};

	class FPBDVertexFaceRepulsionConstraints final : public FPBDUnilateralTetConstraints
	{
	public:

		/** Base constraint set name; a named set appends "_<SetName>" to it and to its property keys. */
		static CHAOS_API const FString ConstraintNameBase;

		static CHAOS_API bool IsEnabled(const FCollectionPropertyConstFacade& PropertyCollection, const FString& ConstraintName);

		UE_DEPRECATED(6.0, "Use IsEnabled with the constraint set name instead.")
		static bool IsEnabled(const FCollectionPropertyConstFacade& PropertyCollection)
		{
			return IsEnabled(PropertyCollection, ConstraintNameBase);
		}

		CHAOS_API FPBDVertexFaceRepulsionConstraints(
			const FSolverParticlesRange& Particles,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringConstraintFacade& SpringConstraintFacade);

		/** Repulsion between two particle ranges (e.g. two cloths), the vertices in SourceParticles and the faces in TargetParticles. */
		CHAOS_API FPBDVertexFaceRepulsionConstraints(
			const FSolverParticlesRange& SourceParticles,
			const FSolverParticlesRange& TargetParticles,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringConstraintFacade& SpringConstraintFacade);

		CHAOS_API void SetProperties(const FCollectionPropertyConstFacade& PropertyCollection);

		/** Property keys of a set, e.g. "VertexFaceRepulsionStiffness_<SetName>". */
		static CHAOS_API FName GetStiffnessPropertyKey(const FString& ConstraintName);
		static CHAOS_API FName GetMaxRepulsionItersPropertyKey(const FString& ConstraintName);

	private:
		static TArray<TVector<int32, 4>> ExtractConstraintIndices(const FEmbeddedSpringConstraintFacade& SpringConstraintFacade);
		static TArray<FSolverReal> ExtractVolumes(const FSolverParticlesRange& Particles, const FEmbeddedSpringConstraintFacade& SpringConstraintFacade);

		int32 StiffnessIndex = INDEX_NONE;
		int32 MaxRepulsionItersIndex = INDEX_NONE;
	};

}  // End namespace Chaos::Softs

