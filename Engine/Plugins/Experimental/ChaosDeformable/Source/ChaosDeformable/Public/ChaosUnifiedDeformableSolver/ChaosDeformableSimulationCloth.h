// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/Transform.h"
#include "Chaos/TriangleMesh.h"
#include "Chaos/AABB.h"
#include "Containers/ContainersFwd.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationBase.h"


struct FManagedArrayCollection;

namespace Chaos
{
	namespace Softs
	{
		class FUnifiedDeformableSolver;
	}
	class FClothingSimulationMesh;
	class FDeformableSimulationCollider;
	class FDeformableSimulationConfig;

	// Cloth simulation node
	class FDeformableSimulationCloth: public FDeformableSimulationBase
	{
	public:
		CHAOSDEFORMABLE_API FDeformableSimulationCloth(
			FDeformableSimulationConfig* InConfig,
			FClothingSimulationMesh* InMesh,
			TArray<FDeformableSimulationCollider*>&& InColliders,
			uint32 InGroupId);

		CHAOSDEFORMABLE_API virtual ~FDeformableSimulationCloth() override;

		// ---- Animatable property setters ----
		void SetMaxDistancesMultiplier(FRealSingle InMaxDistancesMultiplier) { MaxDistancesMultiplier = InMaxDistancesMultiplier; }

		virtual void RequestRestLengthReset(const FString& MorphTargetName) override
		{
			bResetRestLengthsFromMorphTarget = true;
			ResetRestLengthsMorphTargetName = MorphTargetName;
		}
		// ---- End of the animatable property setters ----

		// ---- Node property getters/setters
		FClothingSimulationMesh* GetClothMesh() const { return ClothMesh; }
		CHAOSDEFORMABLE_API void SetMesh(FClothingSimulationMesh* InMesh);
		// ---- End of the Node property getters/setters

		// ---- Debugging/visualization functions
		CHAOSDEFORMABLE_API bool AccessoryMeshExists(const FName& AccessoryMeshName) const;
		// Return the named accessory mesh's positions for the current LOD, not thread safe, call must be done right after the solver update.
		CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetAccessoryMeshPositions(const FName& AccessoryMeshName) const;
		// Return the named accessory mesh's previous frame positions for the current LOD, not thread safe, call must be done right after the solver update.
		CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetOldAccessoryMeshPositions(const FName& AccessoryMeshName) const;
		// Return the named accessory mesh's normals for the current LOD, not thread safe, call must be done right after the solver update.
		CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetAccessoryMeshNormals(const FName& AccessoryMeshName) const;
		// Return the named accessory mesh's velocities for the current LOD, not thread safe, call must be done right after the solver update.
		CHAOSDEFORMABLE_API TConstArrayView<Softs::FSolverVec3> GetAccessoryMeshVelocities(const FName& AccessoryMeshName) const;
		// Return number of LOD data
		CHAOSDEFORMABLE_API virtual int32 GetNumLODData() const override;
		// Return the current LOD mesh.
		CHAOSDEFORMABLE_API virtual const FTriangleMesh& GetTriangleMesh() const override;
		CHAOSDEFORMABLE_API virtual const FTriangleMesh* GetTriangleMesh(int32 InLODIndex) const override;
		// Return the weight map of the specified name if available on the current LOD, or an empty array view otherwise.
		CHAOSDEFORMABLE_API virtual TConstArrayView<FRealSingle> GetWeightMapByName(const FString& Name) const override;
		// Return the weight map of the specified property name if it exists and is available on the current LOD, or an empty array view otherwise.
		CHAOSDEFORMABLE_API virtual TConstArrayView<FRealSingle> GetWeightMapByProperty(const FName& Property) const override;

		// Return list of weight map names available across all LODs
		CHAOSDEFORMABLE_API virtual TSet<FString> GetAllWeightMapNames() const override;
		// Return the vertex set of the specified name if available on the current LOD, or nullptr otherwise.
		CHAOSDEFORMABLE_API virtual const TSet<int32>* GetVertexSetByName(const FString& Name) const override;
		// Return list of vertex set names available across all LODs
		CHAOSDEFORMABLE_API virtual TSet<FString> GetAllVertexSetNames() const override;
		// Return the face int map of the specified name if available on the current LOD, or an empty array view otherwise.
		CHAOSDEFORMABLE_API TConstArrayView<int32> GetFaceIntMapByName(const FString& Name) const;
		// Return the face int map of the specified property name if it exists and is available on the current LOD, or an empty array view otherwise.
		CHAOSDEFORMABLE_API virtual TConstArrayView<int32> GetFaceIntMapByProperty(const FName& Property) const override;

		CHAOSDEFORMABLE_API FString GetPropertyString(const FName& Name) const;
		// Return the current LOD tethers.
		CHAOSDEFORMABLE_API const TArray<TConstArrayView<TTuple<int32, int32, float>>>& GetTethers() const;

		CHAOSDEFORMABLE_API virtual int32 GetCurrentMorphTargetIndex() const override;
		CHAOSDEFORMABLE_API FRealSingle GetCurrentMorphTargetWeight() const;
		CHAOSDEFORMABLE_API virtual TSet<FString> GetAllMorphTargetNames() const override;
		CHAOSDEFORMABLE_API virtual TSet<FName> GetAllAccessoryMeshNames() const override;
#if CHAOS_DEBUG_DRAW
		virtual void DebugDrawWindVelocity(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const override;
		virtual void DebugDrawSimMorphTarget(const Chaos::FDebugDrawHandle& Handle, const FString& MorphTargetName, const FUnifiedDeformableDebugDrawParams& Params) const override;
		virtual void DebugDrawAccessoryMesh(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const override;
		virtual void DebugDrawAccessoryMeshNormals(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const override;
#endif
		// ---- End of the debugging/visualization functions

		// ---- Solver interface ----
		CHAOSDEFORMABLE_API virtual void ApplyPreSimulationTransforms(const Softs::FSolverVec3& DeltaLocalSpaceLocation, const Softs::FSolverRigidTransform3& GroupSpaceTransform, const Softs::FSolverReal DeltaTime) override;
		CHAOSDEFORMABLE_API virtual void PreSubstep(const Softs::FSolverReal InterpolationAlpha) override;
		// ---- End of the Solver interface ----


		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(UseGeodesicTethers, bool);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(MassMode, int32);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(MinPerParticleMass, float);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(MassValue, float);

		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(UseGravityOverride, bool);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(GravityOverride, FVector3f);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(GravityScale, float);

		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(UsePointBasedWindModel, bool);

		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(DampingCoefficient, float);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(LocalDampingCoefficient, float);

		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(CollisionThickness, float);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(FrictionCoefficient, float);
		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(UseCCD, bool);

		UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(KinematicVertices3D, bool); // Selection set name string property; bool value is not actually used.

	private:
		CHAOSDEFORMABLE_API virtual int32 GetNumParticles(int32 InLODIndex) const override;
		CHAOSDEFORMABLE_API virtual int32 GetParticleRangeId(int32 InLODIndex) const override;
		virtual void AddLODData() override;
		CHAOSDEFORMABLE_API virtual void RemoveLODData() override;

		// ---- Update hooks ----
		virtual void UpdateAnimationInput(int32 PrevLODIndex) override;
		virtual void UpdateLOD(int32 PrevLODIndex) override;
		virtual void UpdateConstraints(const Softs::FCollectionPropertyFacade& ConfigProperties) override;
		virtual void UpdateNormals() override;
		virtual float GetDefaultVelocityScale() const override { return DeformableSimulationDefault::VelocityScale; }
		virtual float GetDefaultDampingCoefficient() const override { return 0.01f; }
		// ---- End of the Update hooks ----

	private:
		struct FLODDataCloth;

		FClothingSimulationMesh* ClothMesh = nullptr;  // Same object as the base Mesh, with the cloth interface

		FRealSingle MaxDistancesMultiplier = 1.f;  // Legacy multiplier

		/** Reset restlengths from morph target. */
		bool bResetRestLengthsFromMorphTarget = false;
		FString ResetRestLengthsMorphTargetName;

		// LOD data
		TArray<TUniquePtr<FLODDataCloth>> LODData;
	};
} // namespace Chaos
