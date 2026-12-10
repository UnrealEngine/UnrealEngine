// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "ChaosUnifiedDeformableSolver/ChaosDeformableConstraintsBase.h"
#include "ChaosUnifiedDeformableSolver/DeformableEvolution.h"

enum class EDeformableDebugDraw : uint8;
struct FUnifiedDeformableDebugDrawParams;

namespace Chaos
{
	class FDebugDrawHandle;
	class FClothComplexColliders;

	class FDeformableSoftBodyConstraints : public FDeformableConstraintsBase
	{
	public:
		FDeformableSoftBodyConstraints() = default;
		virtual ~FDeformableSoftBodyConstraints() = default;

		virtual void UpdateFromSolver(const Softs::FSolverVec3& SolverGravity, bool bPerClothGravityOverrideEnabled,
			const Softs::FSolverVec3& FictitiousAngularVelocity, const Softs::FSolverVec3& ReferenceSpaceLocation,
			const Softs::FSolverVec3& SolverWindVelocity, const Softs::FSolverReal LegacyWindAdaptation);

		virtual void OnCollisionRangeRemoved(int32 CollisionRangeId) = 0;

		// Re-registers this body's GS transient rules and topology after an external ResetTransientConstraintsAndRules (the caller recolors).
		virtual void ReseedTransientConstraints() {}

		// ---- Debug functions ----
#if CHAOS_DEBUG_DRAW
		virtual void DebugDraw(EDeformableDebugDraw DebugDrawType, const Softs::FSolverParticlesRange& Particles, const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const {}
#endif
		const TSharedPtr<Softs::FExternalForces>& GetExternalForces() const { return ExternalForces; }
		const TSharedPtr<Softs::FPBDSoftBodyCollisionConstraint>& GetCollisionConstraint() const { return CollisionConstraint; }
		// ---- End of debug functions ----

	protected:
		const TArray<Softs::FSolverVec3>* Normals = nullptr;
		const TArray<Softs::FSolverRigidTransform3>* LastSubframeCollisionTransformsCCD = nullptr;
		TArray<bool>* CollisionParticleCollided = nullptr;
		TArray<Softs::FSolverVec3>* CollisionContacts = nullptr;
		TArray<Softs::FSolverVec3>* CollisionNormals = nullptr;
		TArray<Softs::FSolverReal>* CollisionPhis = nullptr;

		TSharedPtr<Softs::FExternalForces> ExternalForces;
		TSharedPtr<Softs::FPBDSoftBodyCollisionConstraint> CollisionConstraint;

		void CreateExternalForces(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps
		);
		virtual void CreateCollisionConstraint(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			Softs::FSolverReal MeshScale,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const TArray<const FClothComplexColliders*>& ComplexColliders) = 0;

		// Shared per-iteration PBD collision apply used by the cloth and flesh collision rules.
		void ApplyCollisionConstraint(
			Softs::FSolverParticlesRange& Particles,
			const Softs::FSolverReal Dt,
			const TArray<Softs::FSolverCollisionParticlesRange>& CollisionParticles);

		// ---- Rule registration helpers: forward to the evolution's append API for this soft body. ----
		void AddExternalForceRule(Softs::FDeformableEvolution::PBDConstraintRuleFunc&& Rule)
		{
			Evolution->AddPBDExternalForceRule(ParticleRangeId, MoveTemp(Rule));
		}
		void AddPostInitialGuessParallelInitRule(Softs::FDeformableEvolution::ParallelInitFunc&& Rule)
		{
			Evolution->AddPostInitialGuessParallelInit(ParticleRangeId, MoveTemp(Rule));
		}
		void AddPreSubstepConstraintRule(Softs::FDeformableEvolution::ConstraintRuleFunc&& Rule)
		{
			Evolution->AddPreSubstepConstraintRule(ParticleRangeId, MoveTemp(Rule));
		}
		void AddPerIterationPBDConstraintRule(Softs::FDeformableEvolution::PBDConstraintRuleFunc&& Rule)
		{
			Evolution->AddPerIterationPBDConstraintRule(ParticleRangeId, MoveTemp(Rule));
		}
		void AddPerIterationCollisionPBDConstraintRule(Softs::FDeformableEvolution::PBDCollisionConstraintRuleFunc&& Rule)
		{
			Evolution->AddPerIterationCollisionPBDConstraintRule(ParticleRangeId, MoveTemp(Rule));
		}
		void AddPerIterationPostCollisionsPBDConstraintRule(Softs::FDeformableEvolution::PBDConstraintRuleFunc&& Rule)
		{
			Evolution->AddPerIterationPostCollisionsPBDConstraintRule(ParticleRangeId, MoveTemp(Rule));
		}
		void AddPostSubstepConstraintRule(Softs::FDeformableEvolution::ConstraintRuleFunc&& Rule)
		{
			Evolution->AddPostSubstepConstraintRule(ParticleRangeId, MoveTemp(Rule));
		}

		template<typename ConstraintType>
		void AddExternalForceRule_Apply(ConstraintType* const Constraint)
		{
			AddExternalForceRule(
				[Constraint](Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt)
			{
				Constraint->Apply(Particles, Dt);
			});
		}

		template<bool bPostCollisions, typename ConstraintType>
		void AddPerIterationPBDConstraintRule_Apply(ConstraintType* const Constraint)
		{
			if constexpr (bPostCollisions)
			{
				AddPerIterationPostCollisionsPBDConstraintRule(
					[Constraint](Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt)
				{
					Constraint->Apply(Particles, Dt);
				});
			}
			else
			{
				AddPerIterationPBDConstraintRule(
					[Constraint](Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt)
				{
					Constraint->Apply(Particles, Dt);
				});
			}
		}

		template<typename ConstraintType>
		void AddPerIterationCollisionPBDConstraintRule_Apply(ConstraintType* const Constraint)
		{
			AddPerIterationCollisionPBDConstraintRule(
				[Constraint](Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const TArray<Softs::FSolverCollisionParticlesRange>& CollisionParticles)
			{
				Constraint->Apply(Particles, Dt, CollisionParticles);
			}
			);
		}

		// ---- End of rule registration helpers ----
	};
} // namespace Chaos
