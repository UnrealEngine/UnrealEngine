// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"

#include "Misc/EnumClassFlags.h"
#include "Misc/OutputDevice.h"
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
class UPCGDefaultExecutionSource;
class UPCGNode;
class UProceduralVegetationGraph;
class UPVMeshData;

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

/** For exports run without the PVE editor (UProceduralVegetationEditorSubsystem): finding Export nodes, checking destinations, and messages. */
namespace PV::Export::Internal
{
	struct FExportTarget
	{
		FString NodeName;
		FPVExportParams Params;
	};

	/** The Export nodes of the main graph only, in graph order, like the editor's Export. */
	PROCEDURALVEGETATION_API TArray<UPCGNode*> GetExportNodes(const UProceduralVegetationGraph& Graph);

	/** Lists the Export nodes for error messages, or says there are none. */
	PROCEDURALVEGETATION_API FString DescribeExportNodes(const TArray<UPCGNode*>& ExportNodes);

	/** The packages an export writes: the mesh, and for a skeletal mesh its skeleton and, with collision, its physics asset. */
	TArray<FString> GetExportPackageNames(const FPVExportParams& Params);

	/** The packages an export will write: GetExportPackageNames, with the names Append gives destinations that already exist. */
	TArray<FString> PredictWrittenPackageNames(const FPVExportParams& Params);

	/** Refuses engine content, engine plugins, and folders this editor may not write to. Project content and project plugins pass. */
	PROCEDURALVEGETATION_API bool CanExportTo(const FString& FolderPath, FString& OutReason);

	/** The packages that already exist, in memory or on disk. */
	TArray<FString> FindExistingPackages(const TArray<FString>& PackageNames);

	/** Stands in for the editor's overwrite dialog: refuses to replace existing assets unless bOverwriteExisting is set. */
	PROCEDURALVEGETATION_API bool CheckOverwrite(const FExportTarget& Target, bool bOverwriteExisting, FString& OutError);

	/**
	 * The checks to pass before anything is written: folder guard, valid destination, existing assets, and two targets
	 * writing the same asset. Returns false with OutError at the first failure.
	 */
	PROCEDURALVEGETATION_API bool CheckExportTargets(const TArray<FExportTarget>& Targets, bool bOverwriteExisting, FString& OutError);

	/** The mesh on an Export node's input in an execution's inspection data, or null when it has none. */
	PROCEDURALVEGETATION_API const UPVMeshData* FindExportNodeMesh(UPCGDefaultExecutionSource& ExecutionSource, UPCGNode& Node);

	/** Which Nanite features this project's exports can use. Each needs the editor restarted to change. */
	struct FNaniteExportSupport
	{
		bool bNaniteSupported = false;
		bool bNaniteFoliageSupported = false;
		bool bNaniteVoxelsSupported = false;
	};

	PROCEDURALVEGETATION_API FNaniteExportSupport GetNaniteExportSupport();

	/**
	 * Warnings for where an export differs from its settings: written without Nanite, with merged foliage, or built
	 * without Voxelize shape preservation because the project can't use them (the rules ExportVegetationAsMesh and the
	 * mesh builders apply), or only LOD 0 written because Nanite is on.
	 */
	PROCEDURALVEGETATION_API TArray<FString> GatherNaniteWarnings(const FPVExportParams& Params, const FNaniteExportSupport& Support, int32 NumLODs, bool bHasFoliage);

	/** Collects the errors logged on the creating thread while it exists: ExportVegetationAsMesh logs why a node failed instead of returning it. */
	class PROCEDURALVEGETATION_API FExportErrorCapture : public FOutputDevice
	{
	public:
		FExportErrorCapture();
		virtual ~FExportErrorCapture() override;

		virtual bool CanBeUsedOnMultipleThreads() const override;
		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override;

		TArray<FString> Errors;

	private:
		static constexpr int32 MaxErrors = 10;
		const uint32 ThreadId;
	};
}

#endif // WITH_EDITOR
