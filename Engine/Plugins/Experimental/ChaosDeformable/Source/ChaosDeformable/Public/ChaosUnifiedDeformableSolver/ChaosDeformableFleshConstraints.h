// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/ContainersFwd.h"
#include "Templates/SharedPointer.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSoftBodyConstraints.h"
#include "Chaos/PBDSoftsEvolutionFwd.h"
#include "Chaos/Deformable/GaussSeidelCorotatedConstraints.h"
#include "Chaos/Deformable/GaussSeidelWeakConstraints.h"
#include "Chaos/XPBDWeakConstraints.h"

#include "Chaos/Deformable/GaussSeidelUnilateralTetConstraints.h"   // GSVolumeConstraints
#include "Chaos/Deformable/GaussSeidelNeohookeanConstraints.h"      // GSCorotatedConstraints (Neohookean model)
#include "Chaos/Deformable/MuscleActivationConstraints.h"           // MuscleActivationConstraints
// TODO: The following headers are not currently included but will be needed when these constraint types are enabled:
// #include "Chaos/Deformable/GaussSeidelDynamicWeakConstraints.h"     // GSDynamicWeakConstraints
// #include "Chaos/Deformable/GaussSeidelSphereRepulsionConstraints.h" // GSSphereRepulsionConstraints
// #include "Chaos/XPBDGridBasedCorotatedConstraints.h"                // GridBasedCorotatedConstraint

struct FManagedArrayCollection;

namespace Chaos
{
	class FInverseMuscleActivationConstraints;

	namespace Softs
	{
		class FUnifiedDeformableSolver;
	}

	class FDeformableFleshConstraints: public FDeformableSoftBodyConstraints
	{
	public:
		FDeformableFleshConstraints();

		inline static Softs::EDeformableType Type = Softs::EDeformableType::Flesh;

		// ---- Solver interface ----
		void Initialize(
			Softs::FDeformableEvolution* InEvolution,
			const TArray<Softs::FSolverVec3>& InNormals,
			const TArray<Softs::FSolverRigidTransform3>& InLastSubframeCollisionTransformsCCD,
			TArray<bool>& InCollisionParticleCollided,
			TArray<Softs::FSolverVec3>& InCollisionContacts,
			TArray<Softs::FSolverVec3>& InCollisionNormals,
			TArray<Softs::FSolverReal>& InCollisionPhis,
			int32 InParticleRangeId);

		void OnCollisionRangeRemoved(int32 CollisionRangeId) override;

		virtual Softs::EDeformableType GetDeformableType() const override { return Type; };

		// ---- End of Solver interface ----

		// ---- Flesh interface ----
		void AddRules(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			Softs::FSolverReal MeshScale,
			const TArray<const FClothComplexColliders*>& ComplexColliders = TArray<const FClothComplexColliders*>(),
			const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection = TSharedPtr<const FManagedArrayCollection>());

		void Update(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const TMap<FString, const TSet<int32>*>& VertexSets,
			const TMap<FString, const TSet<int32>*>& FaceSets,
			const TMap<FString, TConstArrayView<int32>>& FaceIntMaps,
			Softs::FSolverReal MeshScale,
			Softs::FSolverReal MaxDistancesScale = (Softs::FSolverReal)1.,
			const FRotation3& LocalSpaceRotation = FRotation3::Identity,
			const FRotation3& ReferenceSpaceRotation = FRotation3::Identity);

		// ---- End of Flesh interface ----

		// ---- Debug functions ----
#if CHAOS_DEBUG_DRAW
		virtual void DebugDraw(EDeformableDebugDraw DebugDrawType, const Softs::FSolverParticlesRange& Particles, const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const override;
#endif
		const TSharedPtr<Softs::FXPBDCorotatedTetrahedralConstraints>& GetCorotatedConstraints() const { return CorotatedConstraints; }
		const TSharedPtr<Softs::FGaussSeidelCorotatedTetrahedralConstraints>& GetGSCorotatedConstraints() const { return GSCorotatedConstraints; }
		const TSharedPtr<Softs::FGaussSeidelSpringConstraints>& GetGSWeakConstraints() const { return GSWeakConstraints; }
		const TSharedPtr<Softs::FGaussSeidelUnilateralVolumeConstraints>& GetGSVolumeConstraints() const { return GSVolumeConstraints; }
		const TSharedPtr<Softs::FMuscleActivationTetrahedralConstraints>& GetMuscleActivationConstraints() const { return MuscleActivationConstraints; }
		const TSharedPtr<Softs::FXPBDWeightedSpringConstraints>& GetWeakConstraints() const { return WeakConstraints; }
		// ---- End of debug functions ----

		// Per-particle muscle activation for this soft body (0-1 contracted, -1 for non-muscle), refreshed each substep from the muscle constraints and overwritten by cache playback.
		const TArray<float>& GetParticleActivation() const { return ParticleActivation; }

		// Gathers the current per-muscle activation values alongside their authored names for the statistics overlay.
		// Names fall back to "Muscle <index>" when unauthored; OutNames and OutActivations are parallel and sized to the muscle count.
		CHAOSDEFORMABLE_API void GetMuscleActivationStatistics(TArray<FString>& OutNames, TArray<float>& OutActivations) const;
		// Overwrites the per-particle activation from a cached frame during playback, when the solver is not stepping.
		void SetParticleActivation(TConstArrayView<float> InActivation) { ParticleActivation = TArray<float>(InActivation.GetData(), InActivation.Num()); }

		// Stash the current frame's curve-driven muscle activation override for consumption by the per-substep init lambda.
		void PushMuscleOverride(TArray<int32> InMuscleIndices, TArray<float> InMuscleValues);

		// Once-per-frame inverse muscle activation solve (no-op unless DoInverseMuscleActivation is enabled).
		// Called from FDeformableSimulationFlesh::PreSimulate before the substep loop; results feed the per-substep apply path.
		void SolveInverseMuscleActivation(
			Softs::FUnifiedDeformableSolver* InSolver,
			const TArray<FTransform>& BoneTransforms,
			const TConstArrayView<int32>& BoneMap,
			const FTransform3f& ComponentToLocalSpace);

	private:
		void CreateCorotatedConstraints(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties, 
			const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
			const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection);
		void CreateWeakConstraints(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
			const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection);
		void CreateVolumeConstraints(
			const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
			const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection);
		void CreateMuscleActivationConstraints(
			const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection);
		void AddMuscleActivationInitRule(Softs::FXPBDCorotatedTetrahedralConstraints* Target);
		void CreateInverseMuscleActivationConstraints(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection);
		void AddCollisionConstraintRule();
		virtual void CreateCollisionConstraint(
			const Softs::FCollectionPropertyConstFacade& ConfigProperties,
			Softs::FSolverReal MeshScale,
			const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
			const TArray<const FClothComplexColliders*>& ComplexColliders) override;

		virtual void CreatePBDRules() override;
		virtual void CreateGSRules(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties) override;

		// Registers the per-substep init lambda for a constraint; bInitParticles selects the Init(Particles, Dt) overload.
		template<bool bInitParticles = false, typename ConstraintType>
		void AddXPBDParallelInitRule(ConstraintType* const Constraint);

		TSharedPtr<Softs::FXPBDCorotatedTetrahedralConstraints> CorotatedConstraints;
		TSharedPtr<Softs::FGaussSeidelCorotatedTetrahedralConstraints> GSCorotatedConstraints;
		TSharedPtr<Softs::FGaussSeidelSpringConstraints> GSWeakConstraints;
		TSharedPtr<Softs::FGaussSeidelUnilateralVolumeConstraints> GSVolumeConstraints;
		TSharedPtr<Softs::FXPBDWeightedSpringConstraints> WeakConstraints;

		//Muscle Activation Variables
		TSharedPtr<Softs::FMuscleActivationTetrahedralConstraints> MuscleActivationConstraints;
		// Inverse muscle activation solver (null unless DoInverseMuscleActivation is enabled); writes into MuscleActivationConstraints.
		TSharedPtr<FInverseMuscleActivationConstraints> InverseMuscleActivation;
		/** Runtime gate captured at AddRules; when set, the per-substep init lambda runs the length-based activation update. */
		bool bDoLengthBasedMuscleActivation = false;
		/** Runtime gate captured at AddRules; gates the per-substep curve-override apply path (layers on top of the base mode). */
		bool bOverrideMuscleActivationWithAnimatedCurves = false;
		/** Runtime gate captured at AddRules; when set, the once-per-frame inverse solve drives the base activations. */
		bool bDoInverseMuscleActivation = false;
		// Local muscle indices plus current and previous frame activation values feeding the per-substep blend.
		TArray<int32> MuscleOverrideIndices;
		TArray<float> CurrentMuscleOverrideValues;
		TArray<float> PreviousMuscleOverrideValues;
		// Per-particle activation 0-1 (-1 = non-muscle), scattered from the muscle constraints each substep and consumed by the cache and the muscle-activation debug draw.
		TArray<float> ParticleActivation;
		// Authored muscle names cached at setup (the rest collection is not retained), parallel to the muscle constraints' indices, for the statistics overlay.
		TArray<FString> MuscleNames;
		// Animation curve name driving each muscle (empty when none), parallel to MuscleNames; shown in parentheses in the statistics overlay.
		TArray<FString> MuscleCurveNames;
	};
} // namespace Chaos
