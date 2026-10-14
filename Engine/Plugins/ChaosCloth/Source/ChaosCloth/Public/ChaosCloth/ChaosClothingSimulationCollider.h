// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "ClothCollisionData.h"
#include "Containers/BitArray.h"
#include "Containers/ContainersFwd.h"
#include "Chaos/ImplicitFwd.h"
#include "Chaos/PBDSoftsEvolutionFwd.h"
#include "Chaos/Levelset.h"
#include "Chaos/SkinnedTriangleMesh.h"
#include "Chaos/WeightedLatticeImplicitObject.h"
#include "Misc/EnumRange.h"
#include "Templates/Function.h"

class USkeletalMeshComponent;
class UClothingAssetCommon;
class UPhysicsAsset;
class FClothingSimulationContextCommon;
struct FKAggregateGeom;
struct FReferenceSkeleton;
struct TStatId;

namespace Chaos
{
	class FClothingSimulationSolver;
	class FClothingSimulationCloth;
	class FClothComplexColliders;
	template<typename T> class TWeightedLatticeImplicitObject;

	struct FLevelSetCollisionData
	{
		const TSharedPtr<Chaos::FLevelSet, ESPMode::ThreadSafe> LevelSet;
		FTransform Transform;
		int32 BoneIndex;

		FLevelSetCollisionData(const TSharedPtr<Chaos::FLevelSet, ESPMode::ThreadSafe>& InLevelSet, const FTransform& InTransform, int32 InBoneIndex)
			: LevelSet(InLevelSet)
			, Transform(InTransform)
			, BoneIndex(InBoneIndex)
		{}
	};

	struct FSkinnedLevelSetCollisionData
	{
		const TRefCountPtr<Chaos::TWeightedLatticeImplicitObject<Chaos::FLevelSet>> WeightedLevelSet;
		int32 BoneIndex;
		TArray<int32> MappedSkinnedBones;

		FSkinnedLevelSetCollisionData(const TRefCountPtr<Chaos::TWeightedLatticeImplicitObject<Chaos::FLevelSet>>& InWeightedLevelSet, int32 InBoneIndex, TArray<int32>&& InMappedSkinnedBones)
			: WeightedLevelSet(InWeightedLevelSet)
			, BoneIndex(InBoneIndex)
			, MappedSkinnedBones(MoveTemp(InMappedSkinnedBones))
		{}
	};

	struct FMLLevelSetCollisionData
	{
		const TSharedPtr<Chaos::FMLLevelSet> MLLevelSet;
		int32 BoneIndex;
		TArray<int32> MappedActiveBoneIndices;

		FMLLevelSetCollisionData(const TSharedPtr<Chaos::FMLLevelSet>& InMLLevelSet, int32 InBoneIndex, TArray<int32>&& InMappedActiveBoneIndices)
			: MLLevelSet(InMLLevelSet)
			, BoneIndex(InBoneIndex)
			, MappedActiveBoneIndices(MoveTemp(InMappedActiveBoneIndices))
		{}
	};

	struct FSkinnedTriangleMeshCollisionData
	{
		const TRefCountPtr<Chaos::FSkinnedTriangleMesh> SkinnedTriangleMesh;
		int32 BoneIndex;
		TArray<int32> MappedSkinnedBones;

		FSkinnedTriangleMeshCollisionData(const TRefCountPtr<Chaos::FSkinnedTriangleMesh>& InSkinnedTriangleMesh, int32 InBoneIndex, TArray<int32>&& InMappedSkinnedBones)
			: SkinnedTriangleMesh(InSkinnedTriangleMesh)
			, BoneIndex(InBoneIndex)
			, MappedSkinnedBones(MoveTemp(InMappedSkinnedBones))
		{}
	};

	struct FClothCollisionDataExtended
	{
		TArray<FLevelSetCollisionData> LevelSets;
		TArray<FSkinnedLevelSetCollisionData> SkinnedLevelSets;
		TArray<FMLLevelSetCollisionData> MLLevelSets;
		TArray<FSkinnedTriangleMeshCollisionData> SkinnedTriangleMeshes;

		void Reset()
		{
			LevelSets.Reset();
			SkinnedLevelSets.Reset();
			MLLevelSets.Reset();
			SkinnedTriangleMeshes.Reset();
		}
	};

	// Solver independent part of the collider, shared by every TDeformableSimulationCollider instantiation
	class FDeformableSimulationColliderBase
	{
	public:
		virtual ~FDeformableSimulationColliderBase() = default;

		enum class ECollisionDataType : int32
		{
			LODless = 0,  // Global LODless collision slot filled with physics collisions
			External,  // External collision slot added/removed at every frame
			LODs,  // LODIndex based start slot for LODs collisions
			Count
		};

		// Extract all collisions from the physics asset into a more cloth friendly format
		CHAOSCLOTH_API static void ExtractPhysicsAssetCollision(
			const UPhysicsAsset* PhysicsAsset,
			const FReferenceSkeleton* ReferenceSkeleton,
			FClothCollisionData& ClothCollisionData,
			FClothCollisionDataExtended& ClothCollisionDataExtended,
			TArray<int32>& UsedBoneIndices, // Bones that correspond with bodies
			TArray<int32>& UsedSubBoneIndices, // Bones used by extended type's internal bones, e.g., FSkinnedTriangleMeshCollisionData::MappedSkinnedBones
			bool bUseSphylsOnly = false,
			bool bSkipMissingBones = false);

		// Append the collisions of a single body, the reference skeleton is only used to map the bones of skinned/ML level sets and skinned triangle meshes
		CHAOSCLOTH_API static void ExtractAggregateGeomCollision(
			const FKAggregateGeom& AggGeom,
			int32 MappedBoneIndex,
			const FReferenceSkeleton* ReferenceSkeleton,
			FClothCollisionData& ClothCollisionData,
			FClothCollisionDataExtended& ClothCollisionDataExtended,
			TArray<int32>& UsedSubBoneIndices,
			bool bUseSphylsOnly = false);

	protected:
		struct FCollisionGeometryCounts
		{
			int32 NumSpheres = 0;  // Excludes the spheres used as capsule ends
			int32 NumCapsules = 0;
			int32 NumConvexes = 0;
			int32 NumBoxes = 0;
			int32 NumExtrudedCapsules = 0;
			int32 NumLevelSets = 0;
			int32 NumSkinnedLevelSets = 0;
			int32 NumMLLevelSets = 0;
			int32 NumSkinnedTriangleMeshes = 0;
			int32 NumGeometries = 0;
			TBitArray<TInlineAllocator<8>> CapsuleEnds;
		};

		CHAOSCLOTH_API static FCollisionGeometryCounts CountCollisionGeometries(const FClothCollisionData& ClothCollisionData, const FClothCollisionDataExtended& ClothCollisionDataExtended, bool bSupportsComplexColliders);

		// Fill the geometries, bone indices and base transforms of an already allocated collision particle range. ComplexColliders is null when unsupported.
		CHAOSCLOTH_API static void BuildCollisionGeometries(
			const FCollisionGeometryCounts& Counts,
			const FClothCollisionData& ClothCollisionData,
			const FClothCollisionDataExtended& InClothCollisionDataExtended,
			const FReal InScale,
			const TArray<int32>& UsedBoneIndices,
			const TArray<int32>& UsedSubBoneIndices,
			TArrayView<int32> BoneIndices,
			TArrayView<Softs::FSolverRigidTransform3> BaseTransforms,
			FClothComplexColliders* ComplexColliders,
			TFunctionRef<void(int32 Index, FImplicitObjectPtr&& Geometry)> SetCollisionGeometry);

		// Component scale times the authored root bone scale, warns when the component scale isn't uniform
		CHAOSCLOTH_API static FReal ComputeColliderScale(const FTransform& ComponentToWorldTransform, const FReferenceSkeleton* ReferenceSkeleton, const FString& DebugName);

		CHAOSCLOTH_API static TStatId GetColliderUpdateStatId();
	};

	// Collider simulation node for a solver and simulation object type, members are defined in ChaosClothingSimulationColliderImpl.h
	template<typename SolverType, typename SimObjectType>
	class TDeformableSimulationCollider : public FDeformableSimulationColliderBase
	{
	public:
		TDeformableSimulationCollider(const UPhysicsAsset* InPhysicsAsset, const FReferenceSkeleton* InReferenceSkeleton);
		virtual ~TDeformableSimulationCollider() override;

		TDeformableSimulationCollider(const TDeformableSimulationCollider&) = delete;
		TDeformableSimulationCollider(TDeformableSimulationCollider&&) = delete;
		TDeformableSimulationCollider& operator=(const TDeformableSimulationCollider&) = delete;
		TDeformableSimulationCollider& operator=(TDeformableSimulationCollider&&) = delete;

		int32 GetNumGeometries() const;

		// Return source (untransformed) collision data for LODless, external and active LODs.
		FClothCollisionData GetCollisionData(const SolverType* Solver, const SimObjectType* Cloth) const;

		// Add this collider's primitive counts for the given solver, without building the data
		// GetCollisionData returns; counting reads array sizes rather than copying the arrays.
		// Contributes once per collider, not once per cloth using it, and accumulates so a caller
		// can total across colliders.
		void AccumulateCollisionCounts(const SolverType* Solver, FClothCollisionCounts& InOutCounts) const;

		// ---- Animatable property setters ----
		// Set external collision data, will only get updated when used as a Solver Collider TODO: Subclass collider?
		void SetCollisionData(const FClothCollisionData* InCollisionData) { CollisionData = InCollisionData; }
		// ---- End of the animatable property setters ----

		// ---- Cloth interface ----
		void Add(SolverType* Solver, SimObjectType* Cloth);
		void Remove(SolverType* Solver, SimObjectType* Cloth);

		void PreUpdate(SolverType* Solver, SimObjectType* Cloth);
		void Update(SolverType* Solver, SimObjectType* Cloth);
		void ResetStartPose(SolverType* Solver, SimObjectType* Cloth);
		// ---- End of the Cloth interface ----

		// ---- Debugging and visualization functions ----
		// Return current active LOD collision particles translations, not thread safe, to use after solver update.
		TConstArrayView<Softs::FSolverVec3> GetCollisionTranslations(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType) const;

		// Return current active LOD collision particles rotations, not thread safe, to use after solver update.
		TConstArrayView<Softs::FSolverRotation3> GetCollisionRotations(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType) const;

		// Return current active LOD previous frame collision particles transforms, not thread safe, to use after solver update.
		TConstArrayView<Softs::FSolverRigidTransform3> GetOldCollisionTransforms(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType) const;

		// Return current active LOD collision geometries, not thread safe, to use after solver update.
		TConstArrayView<FImplicitObjectPtr> GetCollisionGeometry(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType) const;

		// Return whether the collision has been hit by a particle during CCD.
		TConstArrayView<bool> GetCollisionStatus(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType) const;
		// ---- End of the debugging and visualization functions ----

		// Return the collision particle range ID for the specified type if valid. If ECollisionDataType::LODs is asked, then the offset returned is for the current LOD.
		int32 GetCollisionRangeId(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType) const;

	private:
		int32 GetNumGeometries(int32 InSlotIndex) const;

		// Return the collision particle range ID for the specified slot being LODLess, external, or any of the LODs collision.
		int32 GetCollisionRangeId(const SolverType* Solver, const SimObjectType* Cloth, int32 InSlotIndex) const;

		// Return the collision particle  range ID and number of geometries for the specified type if valid. If ECollisionDataType::LODs is asked, then the offset returned is for the current LOD.
		bool GetCollisionRangeIdAndNumGeometries(const SolverType* Solver, const SimObjectType* Cloth, ECollisionDataType CollisionDataType, int32& OutCollisionRangeId, int32& OutNumGeometries) const;

	private:
		typedef TPair<const SolverType*, const SimObjectType*> FSolverClothPair;

		struct FLODData;

		const UPhysicsAsset* PhysicsAsset = nullptr;
		const FReferenceSkeleton* ReferenceSkeleton = nullptr;
		const FClothCollisionData* CollisionData = nullptr;  // External collision data

		bool bHasExternalCollisionChanged = false;

		// Collision primitives
		TArray<TUniquePtr<FLODData>> LODData;  // Actual LODs start at ECollisionDataType::LODs
		TMap<FSolverClothPair, int32> LODIndices;

		// Initial scale
		FReal Scale = 1.f;
	};

#if !UE_MERGED_MODULES
#if PLATFORM_COMPILER_CLANG
	extern template class CHAOSCLOTH_API TDeformableSimulationCollider<FClothingSimulationSolver, FClothingSimulationCloth>;
#else
	extern template class TDeformableSimulationCollider<FClothingSimulationSolver, FClothingSimulationCloth>;
#endif
#endif

	class FClothingSimulationCollider final : public TDeformableSimulationCollider<FClothingSimulationSolver, FClothingSimulationCloth>
	{
	public:
		using TDeformableSimulationCollider::TDeformableSimulationCollider;
	};
} // namespace Chaos

ENUM_RANGE_BY_COUNT(Chaos::FDeformableSimulationColliderBase::ECollisionDataType, Chaos::FDeformableSimulationColliderBase::ECollisionDataType::Count);
