// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/SoftsSimulationSpace.h"
#include "Chaos/Transform.h"
#include "Chaos/TriangleMesh.h"
#include "Chaos/AABB.h"
#include "Chaos/Deformable/DeformableDebugDrawMesh.h"
#include "Containers/ContainersFwd.h"
#include "ChaosCloth/ChaosSimulationMeshBase.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableInputBuffer.h"

struct FManagedArrayCollection;
struct FUnifiedDeformableDebugDrawParams;
namespace Chaos
{
	class FDebugDrawHandle;
}

namespace Chaos
{
	namespace Softs
	{
		class FUnifiedDeformableSolver;
	}
	class FClothComplexColliders;
	class FDeformableSimulationCollider;
	class FDeformableSimulationConfig;

	// Shared reference-frame scale defaults consumed by deformable types that drive Solver::SetReferenceVelocityScale.
	namespace DeformableSimulationDefault
	{
		constexpr EChaosSoftsSimulationSpace VelocityScaleSpace = EChaosSoftsSimulationSpace::ReferenceBoneSpace;
		constexpr float VelocityScale = 0.75f;
		constexpr float MaxVelocityScale = 1.f;
		constexpr float MaxVelocity = TNumericLimits<float>::Max();
		constexpr float MaxAcceleration = TNumericLimits<float>::Max();
		constexpr float FictitiousAngularScale = 1.f; // Mirrors Softs::FExternalForces::DefaultFictitiousAngularScale.
		constexpr float ResetVelocityScale = 1.f;  // No reference motion is left after a reset, 1 keeps the pre-sim transform identity and fictitious forces off
		constexpr float TeleportVelocityScale = 0.f;  // Carry the particles rigidly through the jump
	}

	// One deformable model (cloth or flesh piece) simulated by the unified solver; owns its per-LOD particle ranges
	class FDeformableSimulationBase
	{
	public:
		enum EMassMode
		{
			UniformMass,
			TotalMass,
			Density
		};

		CHAOSDEFORMABLE_API FDeformableSimulationBase(
			FDeformableSimulationConfig* InConfig,
			TArray<FDeformableSimulationCollider*>&& InColliders,
			uint32 InGroupId);

		CHAOSDEFORMABLE_API virtual ~FDeformableSimulationBase();

		FDeformableSimulationBase(const FDeformableSimulationBase&) = delete;
		FDeformableSimulationBase(FDeformableSimulationBase&&) = delete;
		FDeformableSimulationBase& operator=(const FDeformableSimulationBase&) = delete;
		FDeformableSimulationBase& operator=(FDeformableSimulationBase&&) = delete;

		uint32 GetGroupId() const { return GroupId; }
		int32 GetLODIndex() const { return CurrentLODIndex; }
		// Solver qualified overload used by the collider template
		int32 GetLODIndex(const Softs::FUnifiedDeformableSolver* /*InSolver*/) const { return CurrentLODIndex; }
		Softs::FUnifiedDeformableSolver* GetSolver() const { return Solver; }

		// Per-frame input intake hook called by the proxy for subclasses that need per-component frame data (default no-op).
		virtual void PushFrameInputs(const Softs::FUnifiedDeformableInputBuffer& Buffer) {}

		int32 GetNumActiveKinematicParticles() const { return NumActiveKinematicParticles; }
		int32 GetNumActiveDynamicParticles() const { return NumActiveDynamicParticles; }

		// ---- Simulation requests, consumed by the next Update with a valid LOD ----
		void RequestReset() { bNeedsReset = true; }
		void RequestTeleport() { bNeedsTeleport = true; }
		// Rest length resets only apply to cloth (default no-op)
		virtual void RequestRestLengthReset(const FString& MorphTargetName) {}
		// ---- End of the simulation requests ----

		// ---- Node property getters/setters
		FSimulationMeshBase* GetMesh() const { return Mesh; }

		FDeformableSimulationConfig* GetConfig() const { return Config; }
		CHAOSDEFORMABLE_API void SetConfig(FDeformableSimulationConfig* InConfig);

		// ---- End of the Node property getters/setters

		// ---- Debugging/visualization functions
		// Return the solver's input positions for this deformable's current LOD, not thread safe, call must be done right after the solver update.
		CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetAnimationPositions() const;
		// Return the solver's input positions for this deformable's current LOD, not thread safe, call must be done right after the solver update.
		CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetOldAnimationPositions() const;
		// Return the solver's input normals for this deformable's current LOD, not thread safe, call must be done right after the solver update.
		CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetAnimationNormals() const;
		// Return the solver's input velocities for this deformable's current LOD, not thread safe, call must be done right after the solver update.
		CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetAnimationVelocities() const;
		// Return the solver's positions for this deformable's current LOD, not thread safe, call must be done right after the solver update.
		CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetParticlePositions() const;
		// Return the solver's velocities for this deformable's current LOD, not thread safe, call must be done right after the solver update.
		CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetParticleVelocities() const;
		// Return the solver's normals for this deformable's current LOD, not thread safe, call must be done right after the solver update.
		CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetParticleNormals() const;
		// Return the solver's inverse masses for this deformable's current LOD, not thread safe, call must be done right after the solver update.
		CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverReal> GetParticleInvMasses() const;
		// Returns this soft body's FExternalForces gravity, or the default when none
		CHAOSDEFORMABLE_API TVec3<FRealSingle> GetGravity() const;
		// Return the current bounding box based on a given solver, not thread safe, call must be done right after the solver update.
		CHAOSDEFORMABLE_API FAABB3 CalculateBoundingBox() const;
		// Return the current LOD ParticleRangeId, or INDEX_NONE if no LOD is currently selected.
		// Non-virtual: derived classes implement the LOD-qualified 1-arg overload (pure virtual below).
		int32 GetParticleRangeId() const
		{
			return GetParticleRangeId(CurrentLODIndex);
		}
		// Return all LOD ParticleRangeId
		CHAOSDEFORMABLE_API virtual TArray<int32> GetParticleRangeIds() const;
		// Return number of LOD data
		CHAOSDEFORMABLE_API virtual int32 GetNumLODData() const { return 0; };
		// Return the current LOD num particles, or 0 if no LOD is currently selected.
		CHAOSDEFORMABLE_API virtual int32 GetNumParticles() const;
		// Return the current LOD mesh.
		CHAOSDEFORMABLE_API virtual const FTriangleMesh& GetTriangleMesh() const = 0;
		// Return the given LOD's mesh, or nullptr for an invalid or zero-particle LOD.
		CHAOSDEFORMABLE_API virtual const FTriangleMesh* GetTriangleMesh(int32 InLODIndex) const = 0;
		// Return the given LOD's particle count (0 for an invalid LOD).
		int32 GetLODNumParticles(int32 InLODIndex) const { return GetNumParticles(InLODIndex); }

#if CHAOS_DEBUG_DRAW
		CHAOSDEFORMABLE_API void DebugDrawPhysMeshWired(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void AppendColoredMeshData(FDeformableDebugDrawMesh& OutMesh, const TFunctionRef<FColor(int32 ElementIndex, int32 VertexIndex)>& ColorFunc, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void AppendPhysMeshShaded(FDeformableDebugDrawMesh& OutMesh, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void AppendWeightMapMesh(FDeformableDebugDrawMesh& OutMesh, const FString& WeightMapName, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void AppendSelfCollisionLayersMesh(FDeformableDebugDrawMesh& OutMesh, const FUnifiedDeformableDebugDrawParams& Params) const;
		// Simulation morph targets only exist on cloth (default no-op)
		virtual void DebugDrawSimMorphTarget(const Chaos::FDebugDrawHandle& Handle, const FString& MorphTargetName, const FUnifiedDeformableDebugDrawParams& Params) const {}
		CHAOSDEFORMABLE_API void DebugDrawMaxDistancesAsNumbers(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void DebugDrawLocalSpaceBoneNames(const Chaos::FDebugDrawHandle& Handle) const;
		CHAOSDEFORMABLE_API void DebugDrawCollision(const Chaos::FDebugDrawHandle& Handle, bool bWireframe) const;
		CHAOSDEFORMABLE_API void DebugDrawAnimMeshWired(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void DebugDrawParticleIndices(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void DebugDrawParticleMass(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void DebugDrawElementIndices(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void DebugDrawPointNormals(const Chaos::FDebugDrawHandle& Handle, float NormalLength, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void DebugDrawPointVelocities(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void DebugDrawAnimNormals(const Chaos::FDebugDrawHandle& Handle, float NormalLength, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void DebugDrawGravity(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void DebugDrawOpenEdges(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const;
		CHAOSDEFORMABLE_API void DebugDrawLocalSpace(const Chaos::FDebugDrawHandle& Handle) const;
		CHAOSDEFORMABLE_API void DebugDrawTeleportReset(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const;
		void DebugDrawVelocityScale(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const;
		// Wind and accessory meshes only exist on cloth (default no-op)
		virtual void DebugDrawWindVelocity(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const {}
		virtual void DebugDrawAccessoryMesh(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const {}
		virtual void DebugDrawAccessoryMeshNormals(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const {}
#endif
		// Return the weight map of the specified name if available on the current LOD, or an empty array view otherwise.
		CHAOSDEFORMABLE_API virtual TConstArrayView<FRealSingle> GetWeightMapByName(const FString& Name) const { return TConstArrayView<FRealSingle>(); }
		// Return the weight map of the specified property name if it exists and is available on the current LOD, or an empty array view otherwise.
		CHAOSDEFORMABLE_API virtual TConstArrayView<FRealSingle> GetWeightMapByProperty(const FName& Property) const { return TConstArrayView<FRealSingle>(); }

		// Return list of weight map names available across all LODs
		CHAOSDEFORMABLE_API virtual TSet<FString> GetAllWeightMapNames() const { return TSet<FString>(); }
		// Return the vertex set of the specified name if available on the current LOD, or nullptr otherwise.
		CHAOSDEFORMABLE_API virtual const TSet<int32>* GetVertexSetByName(const FString& Name) const { return nullptr; }
		// Return list of vertex set names available across all LODs
		CHAOSDEFORMABLE_API virtual TSet<FString> GetAllVertexSetNames() const { return TSet<FString>(); }
		// Return the face int map of the specified property name if it exists and is available on the current LOD, or an empty array view otherwise.
		CHAOSDEFORMABLE_API virtual TConstArrayView<int32> GetFaceIntMapByProperty(const FName& Property) const { return TConstArrayView<int32>(); }

		CHAOSDEFORMABLE_API FString GetPropertyString(const FName& Name) const;
		// Return the reference bone index for this deformable.
		CHAOSDEFORMABLE_API int32 GetReferenceBoneIndex() const { return Mesh ? Mesh->GetReferenceBoneIndex() : INDEX_NONE; }
		// Return the local reference space transform for this deformable.
		const FRigidTransform3& GetReferenceSpaceTransform() const { return ReferenceSpaceTransform;  }
		// Return the rotation of the reference bone space, taken from the rotation reference bone when there is one.
		FRotation3 GetReferenceBoneSpaceRotation() const { return RotationReferenceBoneTransform.GetRotation(); }
		// Refresh the reference space transforms from the mesh; used on the cache-load path where the sim step that normally updates them is skipped.
		CHAOSDEFORMABLE_API void UpdateReferenceSpaceTransform();
		CHAOSDEFORMABLE_API virtual int32 GetCurrentMorphTargetIndex() const { return INDEX_NONE; }
		CHAOSDEFORMABLE_API virtual TSet<FString> GetAllMorphTargetNames() const { return TSet<FString>(); }
		virtual TSet<FName> GetAllAccessoryMeshNames() const { return TSet<FName>(); }
#if CHAOS_DEBUG_DRAW
		FRealSingle GetTimeSinceLastTeleport() const { return TimeSinceLastTeleport; }
		FRealSingle GetTimeSinceLastReset() const { return TimeSinceLastReset; }
#endif
		// ---- End of the debugging/visualization functions

		// ---- Solver interface ----
		CHAOSDEFORMABLE_API void Add(Softs::FUnifiedDeformableSolver* InSolver);
		CHAOSDEFORMABLE_API void Remove();

		CHAOSDEFORMABLE_API virtual void PreUpdate();
		// Shared frame update, the deformable types fill in the hooks below
		CHAOSDEFORMABLE_API void Update();
		// Once-per-frame work that must run only on advancing frames (e.g. inverse muscle activation), called from the solver's
		// advance gate after Update but before the substep loop. Default no-op; not called on init or zero-dt ticks.
		CHAOSDEFORMABLE_API virtual void PreSimulate() {}
		CHAOSDEFORMABLE_API void PostUpdate();

		// Move the solver data owned by this node into the frame's new reference space (default no-op)
		virtual void ApplyPreSimulationTransforms(const Softs::FSolverVec3& DeltaLocalSpaceLocation, const Softs::FSolverRigidTransform3& GroupSpaceTransform, const Softs::FSolverReal DeltaTime) {}
		// Interpolate the solver data owned by this node to the substep's animation pose (default no-op)
		virtual void PreSubstep(const Softs::FSolverReal InterpolationAlpha) {}
		// ---- End of the Solver interface ----

		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(VelocityScaleSpace, int32);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(LinearVelocityScale, FVector3f);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(AngularVelocityScale, float);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(MaxVelocityScale, float);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(MaxLinearVelocity, FVector3f);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(MaxLinearAcceleration, FVector3f);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(MaxAngularVelocity, float);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(MaxAngularAcceleration, float);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(FictitiousAngularScale, float);

	private:
		CHAOSDEFORMABLE_API virtual int32 GetNumParticles(int32 InLODIndex) const = 0;
		CHAOSDEFORMABLE_API virtual int32 GetParticleRangeId(int32 InLODIndex) const = 0;

		// Add each LOD's particles and constraints to the solver
		virtual void AddLODData() = 0;
		// Reset each LOD's solver data (e.g. ParticleRangeId) so the deformable can be re-added cleanly; derived types owning LODData override this.
		CHAOSDEFORMABLE_API virtual void RemoveLODData() {}

		int32 GetValidatedParticleRangeId(int32& OutLODIndex) const;

		// Feed this frame's group reference velocity, handling the reset and teleport requests
		void UpdateReferenceVelocity(const Softs::FCollectionPropertyFacade& ConfigProperties, FRigidTransform3& InOutOldReferenceSpaceTransform, FRigidTransform3& InOutOldRotationReferenceBoneTransform);
		void UpdateRequestTimers();

		template<typename T>
		TConstArrayView<T> GetSolverParticleData(
			TFunctionRef<TConstArrayView<T>(const Softs::FUnifiedDeformableSolver*, int32)> GetDataFunc) const;

	protected:
		// ---- Update hooks, called by Update in this order ----
		// Push this frame's animation input (skinning, kinematic targets) for the current LOD
		virtual void UpdateAnimationInput(int32 PrevLODIndex) = 0;
		// Switch the active LOD and refresh the active particle counts
		virtual void UpdateLOD(int32 PrevLODIndex) = 0;
		// Push this frame's properties and constraint updates for the current valid LOD
		virtual void UpdateConstraints(const Softs::FCollectionPropertyFacade& ConfigProperties) = 0;
		// Recompute the current LOD normals after the solve
		virtual void UpdateNormals() = 0;
		// Fallback for the linear and angular velocity scale properties
		virtual float GetDefaultVelocityScale() const = 0;
		// Fallback for the damping coefficient property
		virtual float GetDefaultDampingCoefficient() const = 0;
		// ---- End of the Update hooks ----

		TArray<FClothComplexColliders*> GatherComplexColliders() const;

		// Simulation inputs (mesh, config, colliders, group)
		FSimulationMeshBase* Mesh = nullptr;  // Set by the derived class from its typed mesh
		FDeformableSimulationConfig* Config = nullptr;
		TArray<FDeformableSimulationCollider*> Colliders;
		uint32 GroupId = 0;

		TSharedPtr<FManagedArrayCollection> PropertyCollection;  // Owns the default config created when SetConfig receives nullptr

		bool bUseLODIndexOverride = false;
		int32 LODIndexOverride = 0;
		bool bNeedsReset = false;
		bool bNeedsTeleport = false;

#if CHAOS_DEBUG_DRAW
		FRealSingle TimeSinceLastTeleport = 0.f;
		FRealSingle TimeSinceLastReset = 0.f;
#endif

		// Reference space transform
		FRigidTransform3 ReferenceSpaceTransform;  // TODO: Add override in the style of LODIndexOverride
		FRigidTransform3 RotationReferenceBoneTransform;  // Same as ReferenceSpaceTransform when there is no separate rotation reference bone
		FVec3 AppliedReferenceSpaceVelocity = FVec3(0.); // After scaling/clamping
		FVec3 AppliedRotationBoneVelocity = FVec3(0.); // After scaling/clamping
		FVec3 AppliedReferenceSpaceAngularVelocity = FVec3(0.); // After scaling/clamping

		// Borrowed (non-owning) solver pointer; set in Add, cleared in Remove. The proxy owns the TUniquePtr.
		Softs::FUnifiedDeformableSolver* Solver = nullptr;
		// Current LOD index, or INDEX_NONE if no LOD is selected.
		int32 CurrentLODIndex = INDEX_NONE;

		// Stats
		int32 NumActiveKinematicParticles = 0;
		int32 NumActiveDynamicParticles = 0;
	};
} // namespace Chaos
