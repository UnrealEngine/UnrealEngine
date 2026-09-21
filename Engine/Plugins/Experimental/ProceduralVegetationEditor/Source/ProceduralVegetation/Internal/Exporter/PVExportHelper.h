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

namespace PV::Export
{
	enum class EExportMeshStageMask
	{
		None = 0,
		BuildNaniteAssemblies = 1 << 0,
		ExportSkeletalMesh = 1 << 1,
		AddCollision = 1 << 2,
		ImportDynamicWind = 1 << 3,
	};

	ENUM_CLASS_FLAGS(EExportMeshStageMask)

	enum class EExportMeshStage : int32
	{
		InitializingExportMesh,
		CreatingSkeleton,
		AddingCollision,
		CombiningMeshes,
		CopyingMeshDataToOutputMesh,
		BuildingNaniteAssemblies,
		ImportingDynamicWind,
		BuildingMesh,
		Complete,

		Max
	};

	class FExportProgressHandler
	{
	public:
		void Initialize();

		void UpdateStage(const EExportMeshStage InStage, const float InitialStageProgress = 0.0f);
		bool UpdateStageProgress(float InStageProgress);

		EExportMeshStage GetCurrentStage() const
		{
			return CurrentStage;
		}

		DECLARE_DELEGATE_RetVal_TwoParams(bool, FOnExportProgressUpdate, const FText&, float);
		FOnExportProgressUpdate OnExportProgressUpdate;

		EExportMeshStageMask ExportMeshStageMask = EExportMeshStageMask::None;

	private:
		float GetStageWeight(const EExportMeshStage InStage);
		FText GetStageInfoText(const EExportMeshStage InStage);

		bool IsValidStage(const EExportMeshStage InStage);

		EExportMeshStage CurrentStage = EExportMeshStage::Max;
		float TotalProgress = 0.0f;
		float CurrentProgress = 0.0f;
	};

	struct FPVExportOptions
	{
		bool bShouldExportFoliage = true;

		bool bCreateFoliageBones = true;

		struct
		{
			bool bEnable = true;
			ENaniteShapePreservation ShapePreservation = ENaniteShapePreservation::None;
			bool bBuildAssemblies = true;
		} Nanite;

		bool bEnableCollision = true;
		EPVCollisionGeneration CollisionGeneration = EPVCollisionGeneration::AllGenerations;

		// Clear when the mesh is regenerated rather than authored, so writing it stays out of the undo buffer.
		bool bTransactional = true;

		bool bAddDynamicWind = true;

		TObjectPtr<const UPVWindSettings> WindSettings = nullptr;

		TObjectPtr<UPhysicsAsset> PhysicsAsset = nullptr;
	};
}

#endif // WITH_EDITOR
