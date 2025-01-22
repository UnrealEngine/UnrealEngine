// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Chaos/CollectionEmbeddedSpringConstraintFacade.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/Core.h"
#include "Chaos/PBDFlatWeightMap.h"
#include "Chaos/PBDSoftsEvolutionFwd.h"
#include "Chaos/PBDSoftsSolverParticles.h"
#include "Chaos/SoftsSolverParticlesRange.h"
#include "Containers/Array.h"

namespace Chaos::Softs
{

	class FPBDRepulsionConstraints final
	{
	public:
		static constexpr FSolverReal MinStiffness = (FSolverReal)0;
		static constexpr FSolverReal MaxStiffness = (FSolverReal)1.f;
		static constexpr FSolverReal DefaultStiffness = (FSolverReal)0.5f;
		static constexpr FSolverReal MinFriction = (FSolverReal)0;
		static constexpr FSolverReal MaxFriction = (FSolverReal)1.f;
		static constexpr FSolverReal DefaultFriction = (FSolverReal)0.f;

		static bool IsEnabled(const FCollectionPropertyConstFacade& PropertyCollection)
		{
			return IsVertexFaceRepulsionStiffnessEnabled(PropertyCollection, false);
		}

		CHAOS_API FPBDRepulsionConstraints(
			const FSolverParticlesRange& Particles,
			const FCollectionPropertyConstFacade& PropertyCollection,
			const FEmbeddedSpringConstraintFacade& SpringConstraintFacade);

		~FPBDRepulsionConstraints() = default;

		void ApplyProperties(const FSolverReal /*Dt*/, const int32 /*NumIterations*/)
		{
		}

		CHAOS_API void SetProperties(const FCollectionPropertyConstFacade& PropertyCollection);
		CHAOS_API void Apply(FSolverParticlesRange& Particles, const FSolverReal Dt) const;
		
		const TArray<TVector<int32, 4>>& GetConstraints() const { return Constraints; }
		const TArray<FSolverReal>& GetRestLengths() const { return RestLengths; }

#if CHAOS_DEBUG_DRAW
		const TArray<bool>& GetConstraintIsActive() const { return ConstraintIsActive; }
#endif

	private:

		void InitColor(const FSolverParticlesRange& Particles);

		TArray<TVector<int32, 4>> Constraints; // Index 0 is Source Vertex.
		TArray<TVector<FSolverReal, 3>> TargetWeights;
		TArray<FSolverReal> RestLengths;

		TArray<int32> ConstraintsPerColorStartIndex; // Constraints are ordered so each batch is contiguous. This is ColorNum + 1 length so it can be used as start and end.

		FSolverReal Stiffness;
		FSolverReal FrictionCoefficient;

#if CHAOS_DEBUG_DRAW
		// Used for debug draw to show which constraints were active last apply
		mutable TArray<bool> ConstraintIsActive;
#endif

		UE_CHAOS_DECLARE_PROPERTYCOLLECTION_NAME(VertexFaceRepulsionStiffness, float);
		UE_CHAOS_DECLARE_PROPERTYCOLLECTION_NAME(VertexFaceRepulsionFrictionCoefficient, float);
	};
}  // End namespace Chaos::Softs

