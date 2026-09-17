// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"

namespace UE::AnimationCore
{
	class FBoneWeights;
}

enum class EPVCollisionGeneration : uint8;

struct FDynamicWindSkeletalImportData;
struct FMeshDescription;

class FGeometryCollection;
class UPhysicsAsset;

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
	// Resolves the parent package path under which a generated companion mesh
	// for FoliageInstancePackagePath should live.
	//   - Non-engine source: original long package path (sibling to the source asset).
	//   - Engine source:     "<ExportMeshParent>/<ExportMeshShortName>_NaniteParts/Engine/<rest of source dir>".
	//                        Engine content is read-only on disk under Perforce, so the companion
	//                        mesh must be rebased into the user's project. The "Engine/" segment is
	//                        preserved so the origin is visible in the Content Browser and so
	//                        same-named assets in different engine folders do not collide.
	FString ResolveGeneratedMeshParentPath(const FString& FoliageInstancePackagePath, const FString& ExportMeshPackageName);

	TArray<FSoftObjectPath> GetMaterialsFromCollection(const FGeometryCollection& Collection);

	TSharedPtr<FMeshDescription> GetMeshDescriptionFromMesh(TObjectPtr<UObject> MeshObject, TArray<FSoftObjectPath>& Materials);

	bool GetFoliageInstances(
		const FManagedArrayCollection& InCollection,
		TArray<FSoftObjectPath>& OutFoliagePaths,
		TArray<TArray<FTransform>>& OutInstanceTransforms,
		const TArray<Facades::FBoneNode>* const InBones = nullptr,
		TArray<TArray<int32>>* OutInstancesParentBones = nullptr
	);

	TArray<UE::AnimationCore::FBoneWeights> GetVertexBoneWeights(
		const FManagedArrayCollection& InCollection,
		const TArray<Facades::FBoneNode>& InBones,
		const float BlendStiffness
	);

	void AddCollisionToStaticMesh(const FManagedArrayCollection& Collection, const TObjectPtr<UStaticMesh> ExportMesh);

	void SetupPhysicAsset(
		const FManagedArrayCollection& Collection,
		const EPVCollisionGeneration& CollisionGeneration,
		UPhysicsAsset* PhysicsAsset,
		TArray<Facades::FBoneNode> InBones
	);

	void BuildWindImportData(
		FDynamicWindSkeletalImportData& OutImportData,
		const FManagedArrayCollection& Collection,
		const TArray<PV::Facades::FBoneNode>& Bones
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
	};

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
}

#endif // WITH_EDITOR
