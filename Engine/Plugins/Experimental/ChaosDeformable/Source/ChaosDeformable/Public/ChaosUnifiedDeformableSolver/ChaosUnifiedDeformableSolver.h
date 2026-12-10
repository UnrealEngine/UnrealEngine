// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/Core.h"
#include "ChaosUnifiedDeformableSolver/DeformableEvolution.h"
#include "Chaos/PBDParticles.h"
#include "Chaos/PBDSoftsSolverParticles.h"
#include "Chaos/PBDSoftsEvolutionFwd.h"
#include "Chaos/TriangleMesh.h"
#include "Chaos/Deformable/ChaosDeformableSolverTypes.h"
#include "Chaos/SoftsExternalForces.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableInputBuffer.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationBase.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSoftBodyConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetDynamicWeakConstraintCreator.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Misc/Guid.h"
#include "Templates/UniquePtr.h"
#include "PhysicsProxy/PerSolverFieldSystem.h"

namespace Chaos
{
	class FDeformableSimulationConfig;
	class FDeformableSimulationBase;
	class FClothComplexColliders;
	namespace Softs
	{
		/** The cross asset springs of one asset, resolved against that asset's pieces only since piece guids are only unique within one asset. */
		struct FDeformableCrossAssetSource
		{
			// Per-LOD collections holding the spring sets, one array per spring source (e.g. the asset's collections, then its imported cross-piece collections)
			TArray<TArray<TSharedRef<const FManagedArrayCollection>>> SpringCollections;
			TMap<FGuid, const FDeformableSimulationBase*> Pieces;
		};

		class FUnifiedDeformableSolver : public FPhysicsSolverEvents
		{
			friend class FGameThreadAccess;
			friend class FPhysicsThreadAccess;

		public:

			CHAOSDEFORMABLE_API FUnifiedDeformableSolver(FDeformableSimulationConfig* InConfig = nullptr);
			CHAOSDEFORMABLE_API virtual ~FUnifiedDeformableSolver();

			/* Physics Thread Access API */
			class FPhysicsThreadAccess
			{
			public:
				FPhysicsThreadAccess(FUnifiedDeformableSolver* InSolver, const FPhysicsThreadAccessor&) : Solver(InSolver) {}
				bool operator()() { return Solver != nullptr; }

				/* Simulation Advance */
				CHAOSDEFORMABLE_API void Simulate(FSolverReal InDeltaTime);
				CHAOSDEFORMABLE_API void Reset(const FDeformableSolverProperties&);
				CHAOSDEFORMABLE_API void Update(FSolverReal InDeltaTime);

				FDeformableEvolution* GetEvolution() { return Solver->Evolution.Get(); }
				const FDeformableEvolution* GetEvolution() const { return Solver->Evolution.Get(); }

			private:
				FUnifiedDeformableSolver* Solver;
			};


			/* Game Thread Access API */
			class FGameThreadAccess
			{
			public:
				FGameThreadAccess(FUnifiedDeformableSolver* InSolver, const FGameThreadAccessor&) : Solver(InSolver) {}
				bool operator()() { return Solver != nullptr; }

				int32 GetFrame() const { return Solver->GetFrame(); }
				CHAOSDEFORMABLE_API void SetEnableSolver(bool InbEnableSolver);
				CHAOSDEFORMABLE_API bool GetEnableSolver();

#if CHAOS_DEBUG_DRAW
				void DebugDraw(const TBitArray<>& EnabledModes, const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
				{
					Solver->DebugDraw(EnabledModes, Handle, Params);
				}
				TArray<FString> GetAllWeightMapNames()   const { return Solver->GetAllWeightMapNames();   }
				TArray<FString> GetAllMorphTargetNames() const { return Solver->GetAllMorphTargetNames(); }
				TArray<FString> GetAllVertexSetNames()   const { return Solver->GetAllVertexSetNames();   }
				TArray<FString> GetAllAccessoryMeshNames() const { return Solver->GetAllAccessoryMeshNames(); }
				void GetAllMuscleActivationStatistics(TArray<FString>& OutNames, TArray<float>& OutActivations) const { Solver->GetAllMuscleActivationStatistics(OutNames, OutActivations); }
#endif

			private:
				FUnifiedDeformableSolver* Solver;
			};

			CHAOSDEFORMABLE_API int32 GetNumIterations() const;
			CHAOSDEFORMABLE_API int32 GetMaxNumIterations() const;
			CHAOSDEFORMABLE_API int32 GetNumSubsteps() const;

			// ---- Animatable property setters ----
			CHAOSDEFORMABLE_API void SetLocalSpaceLocation(const FVec3& InLocalSpaceLocation, bool bReset = false);
			const FVec3& GetLocalSpaceLocation() const { return LocalSpaceLocation; }
			void SetLocalSpaceRotation(const FQuat& InLocalSpaceRotation) { LocalSpaceRotation = InLocalSpaceRotation; }
			const FRotation3& GetLocalSpaceRotation() const { return LocalSpaceRotation; }
			const FSolverVec3& GetOriginalReferenceSpaceVelocity(uint32 GroupId) const { return OriginalReferenceSpaceVelocities[GroupId]; }
			const FSolverVec3& GetOriginalReferenceSpaceAngularVelocity(uint32 GroupId) const { return OriginalReferenceSpaceAngularVelocities[GroupId]; }
			const FSolverVec3& GetAppliedReferenceSpaceVelocity(uint32 GroupId) const { return AppliedReferenceSpaceVelocities[GroupId]; }
			const FSolverVec3& GetAppliedReferenceSpaceAngularVelocity(uint32 GroupId) const { return AppliedReferenceSpaceAngularVelocities[GroupId]; }
			CHAOSDEFORMABLE_API void SetLocalSpaceScale(FReal InLocalSpaceScale, bool bReset = false);
			FReal GetLocalSpaceScale() const { return LocalSpaceScale; }
			void SetVelocityScale(FReal InVelocityScale) { VelocityScale = InVelocityScale; }
			FReal GetVelocityScale() const { return VelocityScale; }
			void SetGravity(const FSolverVec3& InGravity) { Gravity = InGravity; }
			const FSolverVec3& GetGravity() const { return Gravity; }
			/** Set the wind velocity in m/s, as returned by the scene wind sources. */
			CHAOSDEFORMABLE_API void SetWindVelocity(const FSolverVec3& InWindVelocity);
			const FSolverVec3& GetWindVelocity() const { return WindVelocity; }
			void EnableClothGravityOverride(bool bEnable) { bIsDeformableGravityOverrideEnabled = bEnable; }
			bool IsClothGravityOverrideEnabled() const { return bIsDeformableGravityOverrideEnabled; }

			// ---- Object management functions ----
			CHAOSDEFORMABLE_API void SetDeformables(TArray<FDeformableSimulationBase*>&& InDeformables);
			CHAOSDEFORMABLE_API void AddDeformable(FDeformableSimulationBase* InDeformable);
			/** Remove one deformable and its cross-asset constraints. The other deformables keep their particles and ids unless Gauss-Seidel cross-asset rules force a full refresh. */
			CHAOSDEFORMABLE_API void RemoveDeformable(FDeformableSimulationBase* InDeformable);
			CHAOSDEFORMABLE_API void RemoveDeformables();

			CHAOSDEFORMABLE_API void RefreshDeformable(FDeformableSimulationBase* InDeformable);
			CHAOSDEFORMABLE_API void RefreshDeformables();

			// Refresh every deformable's reference-space transform from its mesh; used on the cache-load path where the sim step that normally updates it is skipped.
			CHAOSDEFORMABLE_API void RefreshReferenceSpaceTransforms();

			TConstArrayView<const FDeformableSimulationBase*> GetDeformables() const { return Deformables; }

			/** Find the deformable whose current-LOD particle range id matches SoftBodyId, or nullptr. */
			CHAOSDEFORMABLE_API const FDeformableSimulationBase* GetDeformable(int32 SoftBodyId) const;

			/** Return the last delta time used for advancing the simulation. */
			FSolverReal GetDeltaTime() const { return DeltaTime; }

			/** Return the accumulated simulated time. Used by physics-field consumers. */
			FSolverReal GetTime() const { return Time; }

			/** Access the per-solver field system. Used by gameplay-driven physics-field forces
			 *  (e.g. UPhysicsFieldComponent::FillTransientCommands consumers). */
			FPerSolverFieldSystem& GetPerSolverField() { return PerSolverField; }
			const FPerSolverFieldSystem& GetPerSolverField() const { return PerSolverField; }

			/** Set the currently selected LOD for the solver's configs, clamped to the config's LOD count. */
			CHAOSDEFORMABLE_API void SetSolverLOD(int32 LODIndex);
			int32 GetSolverLOD() const { return SolverLOD; }

			/** Aggregated world-space bounds across all deformables in this solver. */
			CHAOSDEFORMABLE_API FBoxSphereBounds CalculateBounds() const;

			// ---- Deformable interface ----
			/** Add a soft body particle range with the constraints of its deformable type, return its ParticleRangeId or INDEX_NONE. */
			CHAOSDEFORMABLE_API int32 AddParticles(int32 NumParticles, uint32 GroupId, EDeformableType DeformableType);
			/** Set the collection carrying the solver-level (LOD-invariant) property keys; the host resolves which asset and entry that is. */
			CHAOSDEFORMABLE_API void SetLODInvariantCollection(const TSharedPtr<const FManagedArrayCollection>& InLODInvariantCollection);
			/** Property facade over the solver-level (LOD-invariant) property keys. */
			CHAOSDEFORMABLE_API FCollectionPropertyConstFacade GetDeformableCollectionProperties() const;
			/** Add the cross-asset constraints between the added deformables, one source per asset sharing this solver. The sources are kept to rebuild the constraints after a refresh or removal. */
			CHAOSDEFORMABLE_API void InitializeCrossAssetConstraints(const TSharedPtr<const FManagedArrayCollection>& InLODInvariantCollection, TArray<FDeformableCrossAssetSource>&& InSources);

			CHAOSDEFORMABLE_API void EnableParticles(int32 ParticleRangeId, bool bEnable);

			CHAOSDEFORMABLE_API void ResetStartPose(int32 ParticleRangeId, int32 NumParticles);
			CHAOSDEFORMABLE_API void SetParticleMassUniform(int32 ParticleRangeId, const FVector2f& UniformMass, const TConstArrayView<FRealSingle>& UniformMassMultipliers, FRealSingle MinPerParticleMass, const FTriangleMesh& Mesh, const TFunctionRef<bool(int32)>& KinematicPredicate);
			CHAOSDEFORMABLE_API void SetParticleMassFromTotalMass(int32 ParticleRangeId, FRealSingle TotalMass, FRealSingle MinPerParticleMass, const FTriangleMesh& Mesh, const TFunctionRef<bool(int32)>& KinematicPredicate);
			CHAOSDEFORMABLE_API void SetParticleMassFromDensity(int32 ParticleRangeId, const FVector2f& Density, const TConstArrayView<FRealSingle>& DensityMultipliers, FRealSingle MinPerParticleMass, const FTriangleMesh& Mesh, const TFunctionRef<bool(int32)>& KinematicPredicate);
			void SetParticleMassUniform(int32 ParticleRangeId, FRealSingle UniformMass, FRealSingle MinPerParticleMass, const FTriangleMesh& Mesh, const TFunctionRef<bool(int32)>& KinematicPredicate)
			{
				SetParticleMassUniform(ParticleRangeId, FVector2f(UniformMass), TConstArrayView<FRealSingle>(), MinPerParticleMass, Mesh, KinematicPredicate);
			}
			void SetParticleMassFromDensity(int32 ParticleRangeId, FRealSingle Density, FRealSingle MinPerParticleMass, const FTriangleMesh& Mesh, const TFunctionRef<bool(int32)>& KinematicPredicate)
			{
				SetParticleMassFromDensity(ParticleRangeId, FVector2f(Density), TConstArrayView<FRealSingle>(), MinPerParticleMass, Mesh, KinematicPredicate);
			}

			// Set the amount of velocity allowed to filter from the given change in reference space transform, including local simulation space.
			// FictitiousAngularScale is not applied here, the external forces read it from the property collection.
			// The reference bone provides the translation and pivot, the rotation reference bone the rotation (same transform when there is none).
			CHAOSDEFORMABLE_API void SetReferenceVelocityScale(uint32 GroupId,
				const FRigidTransform3& OldReferenceSpaceTransform,
				const FRigidTransform3& OldRotationReferenceBoneTransform,
				const FRigidTransform3& ReferenceSpaceTransform,
				const FRigidTransform3& RotationReferenceBoneTransform,
				TVec3<FReal>& InOutAppliedReferenceVelocity, // Old reference velocity is passed in. New reference velocity is returned.
				TVec3<FReal>& InOutAppliedRotationBoneVelocity, // Old rotation reference bone velocity is passed in. New one is returned.
				TVec3<FReal>& InOutAppliedReferenceAngularVelocity, // Old reference velocity is passed in. New reference velocity is returned.
				const EChaosSoftsSimulationSpace VelocityScaleSpace, // the space the following linear velocity properties are in.
				const TVec3<FRealSingle>& LinearVelocityScale,
				const TVec3<FRealSingle>& MaxLinearVelocity,
				const TVec3<FRealSingle>& MaxLinearAcceleration,
				FRealSingle AngularVelocityScale,
				FRealSingle MaxAngularVelocity,
				FRealSingle MaxAngularAcceleration,
				FRealSingle FictitiousAngularScale,
				FRealSingle MaxVelocityScale,
				bool bDisableFictitiousForces);

			// DefaultDampingCoefficient is used when the property collection has no damping coefficient
			CHAOSDEFORMABLE_API void SetProperties(int32 ParticleRangeId, const FCollectionPropertyConstFacade& PropertyCollection,
				const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps, const FSolverReal DefaultDampingCoefficient);


			CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetOldAnimationPositionsView(int32 ParticleRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<Softs::FSolverVec3> GetOldAnimationPositionsView(int32 ParticleRangeId);
			CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetAnimationPositionsView(int32 ParticleRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<Softs::FSolverVec3> GetAnimationPositionsView(int32 ParticleRangeId);
			CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetInterpolatedAnimationPositionsView(int32 ParticleRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<Softs::FSolverVec3> GetInterpolatedAnimationPositionsView(int32 ParticleRangeId);
			CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetOldAnimationNormalsView(int32 ParticleRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<Softs::FSolverVec3> GetOldAnimationNormalsView(int32 ParticleRangeId);
			CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetAnimationNormalsView(int32 ParticleRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<Softs::FSolverVec3> GetAnimationNormalsView(int32 ParticleRangeId);
			CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetInterpolatedAnimationNormalsView(int32 ParticleRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<Softs::FSolverVec3> GetInterpolatedAnimationNormalsView(int32 ParticleRangeId);
			CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetNormalsView(int32 ParticleRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<Softs::FSolverVec3> GetNormalsView(int32 ParticleRangeId);
			CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetAnimationVelocitiesView(int32 ParticleRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<Softs::FSolverVec3> GetAnimationVelocitiesView(int32 ParticleRangeId);


			CHAOSDEFORMABLE_API TConstArrayView<Softs::FPAndInvM> GetParticlePandInvMsView(int32 ParticleRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<Softs::FPAndInvM> GetParticlePandInvMsView(int32 ParticleRangeId);
			CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetParticleXsView(int32 ParticleRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<Softs::FSolverVec3> GetParticleXsView(int32 ParticleRangeId);
			CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetParticleVsView(int32 ParticleRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<Softs::FSolverVec3> GetParticleVsView(int32 ParticleRangeId);
			CHAOSDEFORMABLE_API TArrayView<Softs::FSolverVec3> GetParticleAsView(int32 ParticleRangeId);
			CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverReal> GetParticleInvMassesView(int32 ParticleRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<Softs::FSolverReal> GetParticleInvMassesView(int32 ParticleRangeId);


			TMap<int32, TSharedPtr<FDeformableSoftBodyConstraints>>& GetSoftBodyConstraintsMap() { return SoftBodyConstraintsMap; }
			// Returns nullptr when the soft body has no constraints entry (e.g. INDEX_NONE while no LOD is selected).
			const FDeformableSoftBodyConstraints* FindSoftBodyDeformableConstraints(int32 ParticleRangeId) const
			{
				const TSharedPtr<FDeformableSoftBodyConstraints>* const Constraints = SoftBodyConstraintsMap.Find(ParticleRangeId);
				return Constraints ? Constraints->Get() : nullptr;
			}
			FDeformableSoftBodyConstraints* FindSoftBodyDeformableConstraints(int32 ParticleRangeId)
			{
				const TSharedPtr<FDeformableSoftBodyConstraints>* const Constraints = SoftBodyConstraintsMap.Find(ParticleRangeId);
				return Constraints ? Constraints->Get() : nullptr;
			}
			template <typename T>
			T* GetSoftBodyTypedDeformableConstraints(int32 ParticleRangeId)
			{
				FDeformableSoftBodyConstraints* const Constraints = FindSoftBodyDeformableConstraints(ParticleRangeId);
				return Constraints ? Constraints->Cast<T>() : nullptr;
			}
			template <typename T>
			const T* GetSoftBodyTypedDeformableConstraints(int32 ParticleRangeId) const
			{
				const FDeformableSoftBodyConstraints* const Constraints = FindSoftBodyDeformableConstraints(ParticleRangeId);
				return Constraints ? Constraints->Cast<T>() : nullptr;
			}
			TSharedRef<FDeformableCrossAssetConstraints> GetDeformableCrossAssetConstraints() { return DeformableCrossAssetConstraints; }
			// ---- End of the Deformable interface ----
			// 
			// ---- Collider interface ----
			CHAOSDEFORMABLE_API int32 AddCollisionParticles(int32 NumCollisionParticles, uint32 GroupId, int32 RecycledCollisionRangeId = 0);
			CHAOSDEFORMABLE_API void EnableCollisionParticles(int32 CollisionRangeId, bool bEnable);
			// The collision particle ranges the soft bodies of this group collide with, the floor included
			const TSet<int32>& GetActiveCollisionRangeIds(uint32 GroupId) const { return Evolution->GetGroupActiveCollisionParticleRanges(GroupId); }
			void ResetCollisionStartPose(int32 CollisionRangeId, int32 NumCollisionParticles);

			// The collider template supports complex colliders whenever the solver isn't the legacy PBD evolution
			bool IsLegacySolver() const { return false; }

			const FClothComplexColliders* GetComplexColliders(int32 CollisionRangeId) const
			{
				const TUniquePtr<FClothComplexColliders>* const Found = ComplexColliders.Find(CollisionRangeId);
				return Found ? Found->Get() : nullptr;
			}
			FClothComplexColliders* GetComplexColliders(int32 CollisionRangeId)
			{
				const TUniquePtr<FClothComplexColliders>* const Found = ComplexColliders.Find(CollisionRangeId);
				return Found ? Found->Get() : nullptr;
			}

			TConstArrayView<int32> GetCollisionBoneIndicesView(int32 CollisionRangeId) const;
			TArrayView<int32> GetCollisionBoneIndicesView(int32 CollisionRangeId);
			TConstArrayView<FSolverRigidTransform3> GetCollisionBaseTransformsView(int32 CollisionRangeId) const;
			TArrayView<FSolverRigidTransform3> GetCollisionBaseTransformsView(int32 CollisionRangeId);
			TConstArrayView<FSolverRigidTransform3> GetOldCollisionTransformsView(int32 CollisionRangeId) const;
			TArrayView<FSolverRigidTransform3> GetOldCollisionTransformsView(int32 CollisionRangeId);
			TConstArrayView<FSolverRigidTransform3> GetCollisionTransformsView(int32 CollisionRangeId) const;
			TArrayView<FSolverRigidTransform3> GetCollisionTransformsView(int32 CollisionRangeId);
			CHAOSDEFORMABLE_API TConstArrayView<FSolverVec3> GetCollisionParticleXsView(int32 CollisionRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<FSolverVec3> GetCollisionParticleXsView(int32 CollisionRangeId);
			CHAOSDEFORMABLE_API TConstArrayView<FSolverRotation3> GetCollisionParticleRsView(int32 CollisionRangeId) const;
			CHAOSDEFORMABLE_API TArrayView<FSolverRotation3> GetCollisionParticleRsView(int32 CollisionRangeId);
			TConstArrayView<FImplicitObjectPtr> GetCollisionGeometryView(int32 CollisionRangeId) const;
			TConstArrayView<bool> GetCollisionStatusView(int32 CollisionRangeId) const;

			CHAOSDEFORMABLE_API void SetCollisionGeometry(int32 CollisionRangeId, int32 Index, FImplicitObjectPtr&& Geometry);



			// ---- End of the Collider interface ----
		protected:

#if CHAOS_DEBUG_DRAW
			// Exposed to game thread via FGameThreadAccess::DebugDraw / GetAll*Names.
			CHAOSDEFORMABLE_API void DebugDraw(const TBitArray<>& EnabledModes, const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const;
			CHAOSDEFORMABLE_API TArray<FString> GetAllWeightMapNames() const;
			CHAOSDEFORMABLE_API TArray<FString> GetAllMorphTargetNames() const;
			CHAOSDEFORMABLE_API TArray<FString> GetAllVertexSetNames() const;
			CHAOSDEFORMABLE_API TArray<FString> GetAllAccessoryMeshNames() const;
			// Aggregates per-muscle names and activations across all flesh soft bodies for the statistics overlay.
			CHAOSDEFORMABLE_API void GetAllMuscleActivationStatistics(TArray<FString>& OutNames, TArray<float>& OutActivations) const;
#endif

			/* Simulation Advance */
			int32 GetFrame() const { return Frame; }
			CHAOSDEFORMABLE_API void Simulate(FSolverReal InDeltaTime);
			CHAOSDEFORMABLE_API void Reset();
			CHAOSDEFORMABLE_API void Update(FSolverReal InDeltaTime);
			// Keep one world space Z = 0 floor per group while the UseFloor solver property is set
			void UpdateFloorCollisions();
			// Apply the group space transforms (teleport, velocity scales) and the local space shift to the particles and colliders
			void ApplyPreSimulationTransforms();

			/* Iteration Advance */
			CHAOSDEFORMABLE_API void UpdateTransientConstraints();
			CHAOSDEFORMABLE_API void PostProcessTransientConstraints();

			/** Get the solver configuration. */
			FDeformableSimulationConfig* GetConfig() const { return Config; }

			/** Set the solver configuration. */
			CHAOSDEFORMABLE_API void SetConfig(FDeformableSimulationConfig* InConfig);

		public:
			// Solver properties, public so authoring code and tests can name the keys
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(NumIterations, int32);
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(MaxNumIterations, int32);
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(NumSubsteps, int32);
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(DynamicSubstepDeltaTime, float);
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(EnableNumSelfCollisionSubsteps, bool);
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(NumSelfCollisionSubsteps, int32);
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(UseFloor, bool);
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(UseSolverGravityOverride, bool);
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(SolverGravityOverride, FVector3f);

			// Per piece flesh tetrahedral model selection, lowered from the flesh config node model enum
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(DoBlended, bool);
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(BlendedZeta, float);
			// Muscle activation property accessors are public so constraint code in FDeformableFleshConstraints can read them without a friend declaration.
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(DoLengthBasedMuscleActivation, bool);
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(OverrideMuscleActivationWithAnimatedCurves, bool);
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(DoInverseMuscleActivation, bool);
			UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(ClampInverseActivationToOne, bool);

#if CHAOS_DEBUG_DRAW
		private:
			template <typename Func>
			void ForEachFilteredDeformable(const FDeformableDebugDrawFilter& Filter, Func&& InFunc) const
			{
				const TConstArrayView<const FDeformableSimulationBase*> AllDeformables = GetDeformables();
				for (int32 DeformableIndex = 0; DeformableIndex < AllDeformables.Num(); ++DeformableIndex)
				{
					const FDeformableSimulationBase* const Deformable = AllDeformables[DeformableIndex];
					const int32 ParticleRangeId = Deformable->GetParticleRangeId();
					if (Filter.SoftBodyIndex != INDEX_NONE && Filter.SoftBodyIndex != ParticleRangeId)
					{
						continue;
					}
					// Resolve vertex set name to data for this specific deformable
					FDeformableDebugDrawFilter ResolvedFilter = Filter;
					if (!Filter.VertexSet.IsNone())
					{
						ResolvedFilter.VertexSetData = Deformable->GetVertexSetByName(Filter.VertexSet.ToString());
						if (!ResolvedFilter.VertexSetData)
						{
							continue;  // This deformable doesn't have the requested vertex set
						}
					}
					InFunc(Deformable, ResolvedFilter);
				}
			}

			void DebugDrawShadedMesh(const Chaos::FDebugDrawHandle& Handle, const TFunctionRef<void(const FDeformableSimulationBase*, FDeformableDebugDrawMesh&, const FUnifiedDeformableDebugDrawParams&)>& AppendDeformableMeshData, const FUnifiedDeformableDebugDrawParams& Params) const;
			void DebugDrawLocalSpace(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const;
#endif

		private:
			template <typename Func>
			void ForEachDeformable(Func&& InFunc) const
			{
				for (const FDeformableSimulationBase* const Deformable : GetDeformables())
				{
					InFunc(Deformable);
				}
			}

			/** Begin Particle mass helpers */
			void ParticleMassClampAndKinematicStateUpdate(Softs::FSolverParticlesRange& Particles, Softs::FSolverReal MinPerParticleMass, const TFunctionRef<bool(int32)>& KinematicPredicate);
			Softs::FSolverReal SetParticleMassPerArea(Softs::FSolverParticlesRange& Particles, const FTriangleMesh& Mesh);
			void ParticleMassUpdateDensity(Softs::FSolverParticlesRange& Particles, const FTriangleMesh& Mesh, const Softs::FSolverVec2& Density, const TConstArrayView<FRealSingle>& DensityMultipliers);
			/** End Particle mass helpers */
			CHAOSDEFORMABLE_API void PreSubstep(const Softs::FSolverReal InterpolationAlpha, bool bDetectSelfCollisions);

		private:
			TUniquePtr<FDeformableEvolution> Evolution;
			/** Solver-level (LOD-invariant) property keys; which collection this is gets decided by the host, not the solver. */
			TSharedPtr<const FManagedArrayCollection> LODInvariantCollection;
			// Object arrays
			TArray<FDeformableSimulationBase*> Deformables;
			// Per-deformable LOD as of the last update, used to detect LOD switches
			TArray<int32> DeformableLastLODIndices;

			// Written through FGameThreadAccess while the solver isn't stepping, the step reads it
			void SetEnableSolver(bool InbEnableSolver) { bEnableSolver = InbEnableSolver; }
			bool GetEnableSolver() const { return bEnableSolver; }

			bool bEnableSolver = true;
			FSolverReal Time = 0.f;
			FSolverReal DeltaTime;
			int32 Frame = 0;
			int32 Iteration = 0;
			bool bSimulationInitialized = false;
			TArray<TVector<int32, 2>, TInlineAllocator<8>> PrevEvolutionActiveRange;
			bool bDynamicConstraintIsUpdated = false;

			// Solver config
			int32 SolverLOD = 0; // Config may contain multiple LODs.
			FDeformableSimulationConfig* Config = nullptr;

			// Simulation group attributes
			TArrayCollectionArray<FSolverRigidTransform3> PreSimulationTransforms;  // Allow a different frame of reference for each simulation group
			TArrayCollectionArray<FSolverVec3> FictitiousAngularVelocities;  // Relative angular velocity of the reference bone, the fictitious angular scale is applied later by the external forces
			TArrayCollectionArray<FSolverVec3> ReferenceSpaceLocations;  // Center of rotations for fictitious forces in local coordinate to the simulation space location
			TArrayCollectionArray<Softs::FSolverVec3> AppliedReferenceSpaceVelocities; // Used for local velocity damping.
			TArrayCollectionArray<Softs::FSolverVec3> AppliedRotationBoneVelocities; // Clamped reference velocity minus the reference bone offset change, kept out of the pre-simulation velocity rotation
			TArrayCollectionArray<Softs::FSolverVec3> AppliedReferenceSpaceAngularVelocities; // Used for local velocity damping.
			TArrayCollectionArray<Softs::FSolverVec3> OriginalReferenceSpaceVelocities; // Before velocity scaling, used for debug draw.
			TArrayCollectionArray<Softs::FSolverVec3> OriginalReferenceSpaceAngularVelocities; // Before velocity scaling, used for debug draw.

			// Collision particle attributes
			TArrayCollectionArray<int32> CollisionBoneIndices;
			TArrayCollectionArray<FSolverRigidTransform3> CollisionBaseTransforms;
			TArrayCollectionArray<FSolverRigidTransform3> OldCollisionTransforms;
			TArrayCollectionArray<FSolverRigidTransform3> CollisionTransforms;
			TArrayCollectionArray<FSolverRigidTransform3> LastSubframeCollisionTransformsCCD;
			TArrayCollectionArray<bool> Collided;

			TMap<int32, TUniquePtr<FClothComplexColliders>> ComplexColliders;  // Keyed by collision range id
			TMap<uint32, int32> FloorCollisionRangeIds;  // World space floor collision range per group

			TArray<FSolverVec3> CollisionContacts;
			TArray<FSolverVec3> CollisionNormals;
			TArray<FSolverReal> CollisionPhis;

			// Solver parameters
			FSolverVec3 Gravity;
			FSolverVec3 WindVelocity;
			FSolverReal LegacyWindAdaption;
			bool bIsDeformableGravityOverrideEnabled;

			// Deformable constraints
			TMap<int32, TSharedPtr<FDeformableSoftBodyConstraints>> SoftBodyConstraintsMap;
			TSharedRef<FDeformableCrossAssetConstraints> DeformableCrossAssetConstraints;
			TSharedRef<FCrossAssetDynamicSpringConstraintCreator> DeformableCrossAssetSpringConstraintCreator;
			// Cross-asset constraint inputs, kept to rebuild the constraints when the soft body ids change
			TSharedPtr<const FManagedArrayCollection> CrossAssetLODInvariantCollection;
			TArray<FDeformableCrossAssetSource> CrossAssetSources;
			bool bHasCrossAssetConstraints = false;

			// Build the cross-asset constraints from the kept sources and the current soft body ids. The Gauss-Seidel rules are added to the soft bodies' main constraints, so with these this needs fresh soft body constraints.
			void RebuildCrossAssetConstraints();
			// Release a group's collision particles once no deformable uses the group
			void RemoveGroupCollisionParticles(uint32 GroupId);

			// Local space simulation
			FReal OldLocalSpaceScale = 1.; // Multiply this to simulation space coordinates to get world space coordinates.
			FReal LocalSpaceScale = 1.;
			FVec3 OldLocalSpaceLocation;  // This is used to translate between world space and simulation space,
			FVec3 LocalSpaceLocation;     // add this to simulation space coordinates to get world space coordinates, must keep FReal as underlying type for LWC
			FRotation3 LocalSpaceRotation; // NOTE: Currently the simulation does not apply LocalSpaceRotation.
			FReal VelocityScale;

			// Per-solver physics field system
			FPerSolverFieldSystem PerSolverField;
		};
	} // namesapce Softs
}; // namesapce Chaos
