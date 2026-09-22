// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"

#include "Misc/EnumClassFlags.h"
#include "Params/PVExportParams.h"

namespace UE::Geometry
{
	class FDynamicMesh3;
}

enum class EPVCollisionGeneration : uint8;

struct FDynamicWindSkeletalImportData;
struct FMeshDescription;

class UPhysicsAsset;

namespace PV::Export
{
	class FPVMeshBuffer;
}

namespace PV::Facades
{
	struct FBoneNode;
}

class USkeletalMesh;
class UStaticMesh;
struct FManagedArrayCollection;
class UMaterialInterface;

namespace PV::Export::Internal
{
	int32 GetMaxMaterialID(const UE::Geometry::FDynamicMesh3& InMesh);

	TArray<FSoftObjectPath> ResolveMaterialSlots(TConstArrayView<FSoftObjectPath> InMaterialPaths, int32 InMaxMaterialID);

	void GetMeshMaterials(TObjectPtr<UObject> InMeshObject, TArray<FSoftObjectPath>& OutMaterials);

	TSharedPtr<FMeshDescription> GetMeshDescriptionFromMesh(TObjectPtr<UObject> MeshObject, TArray<FSoftObjectPath>& Materials);

	bool GetFoliageInstances(
		const FManagedArrayCollection& InRefinedSkeleton,
		const FManagedArrayCollection& InOriginalSkeleton,
		TArray<FSoftObjectPath>& OutFoliagePaths,
		TArray<TArray<FTransform>>& OutInstanceTransforms,
		const TArray<Facades::FBoneNode>* const InBones = nullptr,
		TArray<TArray<int32>>* OutInstancesParentBones = nullptr,
		TArray<TArray<int32>>* OutInstanceIDs = nullptr
	);

	void AppendFoliagePaletteMaterials(const FManagedArrayCollection& InRefinedSkeleton, TArray<FSoftObjectPath>& OutMaterialSlots);

	struct FFoliageBoneTable
	{
		TArray<int32> ParentBones;

		TArray<FTransform> Transforms;

		TMap<int32, int32> BoneByInstanceID;

		bool bAllIdentified = false;

		int32 Num() const { return ParentBones.Num(); }
	};

	FFoliageBoneTable BuildFoliageBoneTable(
		int32 InNumPlantBones,
		const TArray<TArray<FTransform>>& InInstanceTransforms,
		const TArray<TArray<int32>>& InParentBones,
		const TArray<TArray<int32>>& InInstanceIDs
	);

	TArray<FTransform> BuildPlantBoneWorldTransforms(TConstArrayView<PV::Facades::FBoneNode> InBoneNodes);

	void SeedChainBones(
		TConstArrayView<PV::Facades::FBoneNode> InBoneNodes,
		TConstArrayView<FTransform> InPlantBoneTransforms,
		const FFoliageBoneTable& InFoliageBones,
		PV::Export::FPVMeshBuffer& OutBuffer
	);

	int32 ResolveFoliageInstanceBones(
		const FFoliageBoneTable& InTable,
		int32 InNumPlantBones,
		TArray<TArray<FTransform>>& InOutInstanceTransforms,
		const TArray<TArray<int32>>& InInstanceIDs,
		TArray<TArray<int32>>& OutInstanceBones
	);

	int32 ResolveFoliageBindBones(
		const FFoliageBoneTable& InTable,
		int32 InNumPlantBones,
		bool bInCreateDedicatedBones,
		const TArray<TArray<int32>>& InInstanceParentBones,
		const TArray<TArray<int32>>& InInstanceIDs,
		TArray<TArray<FTransform>>& InOutInstanceTransforms,
		TArray<TArray<int32>>& OutBindBones
	);

	enum class EMeshSkinWeightsResult : uint8
	{
		Applied,
		Missing,
		PartiallyApplied,
	};

	EMeshSkinWeightsResult ApplyMeshSkinWeights(
		const UE::Geometry::FDynamicMesh3& InMesh,
		const int32 InVertexOffset,
		const int32 InNumBones,
		PV::Export::FPVMeshBuffer& InOutBuffer,
		int32& OutNumUnskinnedVertices
	);

	void AddCollisionToStaticMesh(const UE::Geometry::FDynamicMesh3& InMesh, const TObjectPtr<UStaticMesh> ExportMesh);

	void SetupPhysicAsset(
		const FManagedArrayCollection& Collection,
		const EPVCollisionGeneration& CollisionGeneration,
		UPhysicsAsset* PhysicsAsset,
		TConstArrayView<Facades::FBoneNode> InBones
	);

	TArray<int32> ComputeBranchSimulationGroups(const FManagedArrayCollection& InSkeleton);

	
	struct FJointRadiusProfile
	{
		float SegmentLengthM = 0.0f;
		TArray<float> SampleDistancesM;
		TArray<float> RadiusSamplesM;
	};
	
	TArray<FJointRadiusProfile> ComputeJointRadiusProfiles(
		const FManagedArrayCollection& InSkeleton,
		TConstArrayView<PV::Facades::FBoneNode> InBones
	);
	
	void BuildWindImportData(
		FDynamicWindSkeletalImportData& OutImportData,
		TConstArrayView<int32> InBranchSimulationGroups,
		TConstArrayView<PV::Facades::FBoneNode> InBones,
		TConstArrayView<FJointRadiusProfile> InJointRadiusProfiles = {}
	);
}

#endif // WITH_EDITOR
