// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The import data build of a skeletal mesh: LOD by LOD, with LODs reduced as LOD models. Meshes that use direct conversion
// (USkeletalMesh::ShouldUseDirectConversion) build all their LODs from their mesh descriptions instead (FSkeletalMeshBuilder::BuildLODs).

#include "MeshUtilitiesPrivate.h"

#include "ClothPhysicalMeshData.h"
#include "ClothingAsset.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "EngineLogs.h"
#include "Interfaces/ITargetPlatform.h"
#include "LODUtilities.h"
#include "Misc/ScopedSlowTask.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RenderUtils.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalMeshBuildData.h"
#include "SkeletalMeshEngineData.h"
#include "SkeletalMeshLODBuildContext.h"
#include "SkinnedMeshComponentScopes.h"

#define LOCTEXT_NAMESPACE "SkeletalMeshBuilder"

/** Adds the steps that only the import data build has: clothing, morph targets, skin weight profiles and the reduction of the LOD model. */
class FSkeletalMeshImportDataBuildContext : public FSkeletalMeshLODBuildContext
{
public:
	using FSkeletalMeshLODBuildContext::FSkeletalMeshLODBuildContext;

	void UnbindClothingAndBackup()
	{
		//We want to backup in case the LODModel is regenerated, this data is use to validate in the UI if the ddc must be rebuild
		BackupBuildStringID = SkeletalMesh->GetImportedModel()->LODModels[LODIndex].BuildStringID;
		constexpr bool bBackupUnmappedBindings = true;  // Repair the partially bound sections during the rebuild
		FLODUtilities::UnbindClothingAndBackup(SkeletalMesh, ClothingBindings, LODIndex, bBackupUnmappedBindings);

		if (IsNaniteBuildEnabled())
		{
			GatherNaniteClothSections();
		}
	}

	/** Builds the LOD model and records its size, which decides whether the LOD is reduced from itself. */
	void BuildLODModelAndRecordSize()
	{
		BuildLODModel();

		TArray<FInlineReductionCacheData>& InlineReductionCacheDatas = SkeletalMesh->GetImportedModel()->InlineReductionCacheDatas;
		if (!InlineReductionCacheDatas.IsValidIndex(LODIndex))
		{
			InlineReductionCacheDatas.SetNum(LODIndex + 1);
		}
		InlineReductionCacheDatas[LODIndex].SetCacheGeometryInfo(GetLODModel());
	}

	/** Runs the steps that follow the build of the LOD model and the Nanite data. */
	bool Finalize(FScopedSlowTask& SlowTask)
	{
		if (!SkeletalMesh->ShouldUseDirectConversion())
		{
			// Re-apply the morph target
			SlowTask.EnterProgressFrame(1.0f, LOCTEXT("RebuildMorphTarget", "Rebuilding morph targets..."));
			BuildMorphTargets();

			// Re-apply the alternate skinning it must be after the inline reduction
			SlowTask.EnterProgressFrame(1.0f, LOCTEXT("RebuildAlternateSkinning", "Rebuilding alternate skinning..."));
			UpdateAlternateSkinWeights();

			// Copy vertex attribute definitions and their values from the import model.
			UpdateLODInfoVertexAttributes();
		}

		SlowTask.EnterProgressFrame(1.0f, LOCTEXT("RegenerateLOD", "Regenerate LOD..."));
		PerformReductions();

		// Re-apply the clothing using the UserSectionsData, this will ensure we remap correctly the cloth if the reduction has change the number of sections
		SlowTask.EnterProgressFrame(1.0f, LOCTEXT("RebuildClothing", "Rebuilding clothing..."));
		RestoreClothingFromBackup();

		if (!SkeletalMesh->ShouldUseDirectConversion())
		{
			SlowTask.EnterProgressFrame(1.0f, LOCTEXT("RegenerateDependentLODs", "Regenerate Dependent LODs..."));
			RegenerateDependentLODs();
		}

		return true;
	}

	/**
	 * Runs the same steps after the Nanite data couldn't be built, so that the mesh is complete without it and keeps its clothing.
	 * Returns whether the build counts as successful: for a project without support for Nanite assemblies, this is the right build of one.
	 */
	bool FinalizeWithoutNanite(FScopedSlowTask& SlowTask)
	{
		return Finalize(SlowTask) && IsNaniteAssemblyBuild() && !NaniteAssembliesSupported();
	}

private:
	/** Finds the sim meshes of the sections that were unbound. The bindings are gone by the time Nanite is built. */
	void GatherNaniteClothSections()
	{
		// Cloth domains (clothing asset indices) are build-time int8 vertex attributes
		constexpr int32 MaxClothDomains = MAX_int8;

		const TArray<TObjectPtr<UClothingAssetBase>>& MeshClothingAssets = SkeletalMesh->GetPartial<FSkeletalMeshEngineData>().GetMeshClothingAssets();
		for (const ClothingAssetUtils::FClothingAssetMeshBinding& Binding : ClothingBindings)
		{
			if (Binding.LODIndex != LODIndex || !Binding.Asset)
			{
				continue;
			}

			const int32 Domain = MeshClothingAssets.IndexOfByKey(Binding.Asset);
			const UClothingAssetCommon* ClothingAsset = Cast<UClothingAssetCommon>(Binding.Asset);
			if (Domain == INDEX_NONE || Domain >= MaxClothDomains || !ClothingAsset || ClothingAsset->LodData.IsEmpty())
			{
				UE_LOGF(LogSkeletalMesh, Warning, "Nanite cloth: '%ls' clothing asset '%ls' can't be used by Nanite (index %d, max %d); it renders skinned.",
					*SkeletalMesh->GetPathName(), *GetNameSafe(Binding.Asset), Domain, MaxClothDomains);
				continue;
			}

			// Nanite always maps onto the finest sim LOD; coarser sim LODs are upsampled to it at runtime
			const FClothPhysicalMeshData& PhysicalMesh = ClothingAsset->LodData[0].PhysicalMeshData;
			FSkeletalMeshNaniteClothSection& ClothSection = NaniteClothSections.AddDefaulted_GetRef();
			ClothSection.OriginalSectionIndex = Binding.SectionIndex;
			ClothSection.Domain = Domain;
			ClothSection.Positions = PhysicalMesh.Vertices;
			ClothSection.Indices = PhysicalMesh.Indices;
		}
	}

	void RestoreClothingFromBackup()
	{
		FLODUtilities::RestoreClothingFromBackup(SkeletalMesh, ClothingBindings, LODIndex);

		FSkeletalMeshLODModel& LODModel = GetLODModel();
		LODModel.SyncronizeUserSectionsDataArray();
		LODModel.NumTexCoords = GetNumTexCoords();
		LODModel.BuildStringID = BackupBuildStringID;
	}

	void BuildMorphTargets()
	{
		if (ImportData.MorphTargetNames.Num() > 0)
		{
			FLODUtilities::BuildMorphTargets(SkeletalMesh, *SourceMeshDescription, ImportData, LODIndex, !Options.bComputeNormals, !Options.bComputeTangents, Options.bUseMikkTSpace, Options.OverlappingThresholds);
		}
	}

	void UpdateAlternateSkinWeights()
	{
		// Clear out any existing alternate skin weights from the working LOD model. We will be fully rebuilding them below.
		GetLODModel().SkinWeightProfiles.Reset();

		for (const FSkinWeightProfileInfo& ProfileInfo : SkeletalMesh->GetSkinWeightProfiles())
		{
			FLODUtilities::UpdateAlternateSkinWeights(SkeletalMesh, ProfileInfo.Name, LODIndex, Options);
		}
	}

	void UpdateLODInfoVertexAttributes()
	{
		FLODUtilities::UpdateLODInfoVertexAttributes(SkeletalMesh, LODIndex, LODIndex, /*CopyAttributeValues*/true);
	}

	void PerformReductions()
	{
		FSkeletalMeshUpdateContext UpdateContext;
		UpdateContext.SkeletalMesh = SkeletalMesh;

		// We are reduce ourself in this case we reduce ourself from the original data and return true.
		if (SkeletalMesh->GetPartial<FSkeletalMeshBuildData>().IsReductionActive(LODIndex))
		{
			// Update the original reduction data since we just build a new LODModel.
			if (LODInfo->ReductionSettings.BaseLOD == LODIndex && SkeletalMesh->HasMeshDescription(LODIndex))
			{
#if WITH_EDITORONLY_DATA
				if (LODIndex == 0)
				{
					if (const UAssetImportData* AssetImportData = SkeletalMesh->GetPartial<FSkeletalMeshEngineData>().GetAssetImportData())
					{
						SkeletalMesh->GetLODInfo(LODIndex)->SourceImportFilename = AssetImportData->GetFirstFilename();
					}
				}
#endif
			}
			FLODUtilities::SimplifySkeletalMeshLOD(UpdateContext, LODIndex, TargetPlatform, false);
		}
		else
		{
			if (LODInfo->BonesToRemove.Num() > 0 && SkeletalMesh->GetPartial<FSkeletalMeshEngineData>().GetSkeleton())
			{
				TArray<FName> BonesToRemove;
				BonesToRemove.Reserve(LODInfo->BonesToRemove.Num());
				for (const FBoneReference& BoneReference : LODInfo->BonesToRemove)
				{
					BonesToRemove.Add(BoneReference.BoneName);
				}
				FModuleManager::Get().LoadModuleChecked<IMeshUtilities>("MeshUtilities").RemoveBonesFromMesh(SkeletalMesh, LODIndex, &BonesToRemove);
			}
		}
	}

	void RegenerateDependentLODs()
	{
		if (bRegenDepLODs)
		{
			FLODUtilities::RegenerateDependentLODs(SkeletalMesh, LODIndex, TargetPlatform);
		}
	}

	/** The clothing that was bound to the mesh before the build. */
	TArray<ClothingAssetUtils::FClothingAssetMeshBinding> ClothingBindings;

	FString BackupBuildStringID;
};

bool FMeshUtilities::BuildSkeletalMeshLOD(FSkeletalMeshRenderData& OutRenderData, const FSkeletalMeshBuildParameters& SkeletalMeshBuildParameters)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FMeshUtilities::BuildSkeletalMeshLOD);

	FMeshDescription* MeshDescriptionPtr = SkeletalMeshBuildParameters.SkeletalMesh->GetMeshDescription(SkeletalMeshBuildParameters.LODIndex);
	if (!MeshDescriptionPtr)
	{
		UE_LOGF(LogSkeletalMesh, Error, "Failed to build skeletal mesh %ls. Invalid Mesh Description at LODIndex %d", *SkeletalMeshBuildParameters.SkeletalMesh->GetPathName(), SkeletalMeshBuildParameters.LODIndex);
		return false;
	}

	const bool bIsAssembly = SkeletalMeshBuildParameters.SkeletalMesh->IsNaniteAssembly();
	const bool bTargetSupportsNanite = DoesTargetPlatformSupportNanite(SkeletalMeshBuildParameters.TargetPlatform);
	const bool bFallbackPotentiallyReduced = SkeletalMeshBuildParameters.SkeletalMesh->GetPartial<FSkeletalMeshBuildData>().IsNaniteFallbackPotentiallyReduced();
	const bool bBuildNanite = SkeletalMeshBuildParameters.SkeletalMesh->IsNaniteEnabled() && SkeletalMeshBuildParameters.LODIndex == 0;

	if (bIsAssembly)
	{
		// The assembly data needs the composed ref pose
		SkeletalMeshBuildParameters.SkeletalMesh->CalculateInvRefMatrices();
	}

	// Optimization: We know that Nanite platforms do not share DDC cache with non-Nanite platforms for skeletal meshes
	// that have unreduced fallbacks (see USkeletalMesh::BuildDerivedDataKey), so building Nanite for this mesh is
	// unnecessary. It's not used to generate the non-Nanite mesh and the Nanite resources would be stripped at cook
	// time and remain unused by any consumer of the built cache.
	const bool bBuildNaniteResources = bBuildNanite && (bTargetSupportsNanite || bFallbackPotentiallyReduced);
	const bool bBuildNaniteFallback = bBuildNanite && bFallbackPotentiallyReduced;

	const float TaskTotal =
		5.01f /* Finalize */ +
		1.0f /* BuildLODModel */ +
		(bBuildNanite ? 1.0f : 0.0f) +
		(bBuildNanite && bIsAssembly ? 1.0f : 0.0f);

	FScopedSlowTask SlowTask(TaskTotal, LOCTEXT("BuildingSkeletalMeshLOD", "Building skeletal mesh LOD"));
	SlowTask.MakeDialog();

	// Prevent any PostEdit change during the build
	FScopedSkeletalMeshPostEditChange ScopedPostEditChange(SkeletalMeshBuildParameters.SkeletalMesh, false, false);

	if (bBuildNaniteFallback)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FMeshUtilities::BuildSkeletalMeshNaniteFallback);

		FMeshDescription FallbackMeshDescription;
		Nanite::FMeshDataSectionArray NaniteFallbackMeshSections;
		{
			FSkeletalMeshImportDataBuildContext NaniteContext(
				SkeletalMeshBuildParameters,
				MeshDescriptionPtr,
				&FallbackMeshDescription,
				bBuildNaniteResources,
				bBuildNaniteFallback,
				{},
				OutRenderData.GetUnifiedBoneMap()
			);
			check(NaniteContext.IsNaniteBuildEnabled());

			// Unbind any existing clothing assets before we reimport the geometry
			NaniteContext.UnbindClothingAndBackup();

			NaniteContext.BuildLODModelAndRecordSize();

			if (!NaniteContext.BuildNanite(SlowTask, OutRenderData))
			{
				// There is no fallback mesh either, so LOD 0 stays the mesh that Nanite was given
				return NaniteContext.FinalizeWithoutNanite(SlowTask);
			}

			NaniteFallbackMeshSections = MoveTemp(NaniteContext.NaniteFallbackMeshSections);
		}

		FSkeletalMeshImportDataBuildContext Context(
			SkeletalMeshBuildParameters,
			&FallbackMeshDescription,
			nullptr /* FallbackMeshDescription */,
			false /* bBuildNanite */,
			false /* bBuildNaniteFallback */,
			MoveTemp(NaniteFallbackMeshSections),
			OutRenderData.GetUnifiedBoneMap()
		);

		SlowTask.EnterProgressFrame(1.0f);
		Context.BuildLODModelAndRecordSize();

		return Context.Finalize(SlowTask);
	}
	else
	{
		FSkeletalMeshImportDataBuildContext Context(
			SkeletalMeshBuildParameters,
			MeshDescriptionPtr,
			nullptr /* FallbackMeshDescription */,
			bBuildNaniteResources,
			false /* bBuildNaniteFallback */,
			{},
			OutRenderData.GetUnifiedBoneMap()
		);

		// Unbind any existing clothing assets before we reimport the geometry
		Context.UnbindClothingAndBackup();

		SlowTask.EnterProgressFrame(1.0f);
		Context.BuildLODModelAndRecordSize();

		if (bBuildNaniteResources)
		{
			if (!Context.BuildNanite(SlowTask, OutRenderData))
			{
				return Context.FinalizeWithoutNanite(SlowTask);
			}
		}

		return Context.Finalize(SlowTask);
	}
}

#undef LOCTEXT_NAMESPACE
