// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshBuildData.h"

#if WITH_EDITOR
#include "Algo/NoneOf.h"
#include "Algo/Transform.h"
#include "Animation/MorphTarget.h"
#include "Editor/IEditorMeshBuilderProvider.h"
#include "Engine/SkinnedAssetAsyncCompileUtils.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/SkinnedAssetExtension.h"
#include "IMeshReductionInterfaces.h"
#include "IMeshReductionManagerModule.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Logging/StructuredLog.h"
#include "MeshDescription.h"
#include "MeshUtilities.h"
#include "Misc/App.h"
#include "Misc/UObjectToken.h"
#include "Modules/ModuleManager.h"
#include "RenderAssetsLogs.h"
#include "Rendering/MorphTargetVertexInfoBuffers.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkeletalMeshRenderDataInputs.h"
#include "ScopedTransaction.h"
#include "SkeletalMeshAttributes.h"
#include "SkeletalMeshEngineData.h"
#include "SkeletalMeshLegacyCustomVersions.h"
#include "SkeletalMeshProjectSettings.h"
#include "SkinnedAssetCompiler.h"
#include "SkinnedMeshComponentScopes.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(SkeletalMeshBuildData)

#if WITH_EDITOR

#define LOCTEXT_NAMESPACE "SkeletalMesh"

FSkeletalMeshBuildData::FSkeletalMeshBuildData()
	: ImportedModel(MakeShared<FSkeletalMeshModel>())
{
}

FSkeletalMeshModel* FSkeletalMeshBuildData::GetImportedModel() const
{
	GetOwner().WaitUntilAsyncPropertyReleased(ESkeletalMeshAsyncProperties::ImportedModel);
	return ImportedModel.Get();
}

int32 FSkeletalMeshBuildData::GetNumImportedVertices() const
{
	const FSkeletalMeshModel* SkeletalMeshModel = GetImportedModel();
	if (SkeletalMeshModel && !SkeletalMeshModel->LODModels.IsEmpty())
	{
		const int32 MaxIndex = SkeletalMeshModel->LODModels[0].MaxImportVertex;
		return (MaxIndex > 0) ? (MaxIndex + 1) : 0;
	}

	return 0;
}

void FSkeletalMeshBuildData::SerializeImportedModel(FArchive& Ar)
{
	USkeletalMesh& Mesh = GetOwner();
	FSkeletalMeshModelLegacyLoadInputs LegacyLoadInputs;
	if (Ar.IsLoading())
	{
		LegacyLoadInputs.bHasVertexColors = Mesh.GetHasVertexColors();
		for (int32 LODIndex = 0; LODIndex < Mesh.GetLODNum(); ++LODIndex)
		{
			LegacyLoadInputs.HasLODBeenSimplified.Add(Mesh.GetLODInfo(LODIndex)->bHasBeenSimplified);
		}
	}
	GetImportedModel()->Serialize(Ar, &Mesh, LegacyLoadInputs);
}

void FSkeletalMeshBuildData::SkipLegacySourceModel(FArchive& Ar)
{
	USkeletalMesh& Mesh = GetOwner();
	FSkeletalMeshLODModel DummyLODModel;
	DummyLODModel.Serialize(Ar, &Mesh, Mesh.GetHasVertexColors());
}

void FSkeletalMeshBuildData::InvalidateImportedModel()
{
	// Create new DDC guid
	GetImportedModel()->GenerateNewGUID();
}

void FSkeletalMeshBuildData::CheckRenderDataInSync() const
{
	const USkeletalMesh& Mesh = GetOwner();
	if (GetImportedModel())
	{
		for (int32 LODIndex = 0; LODIndex < Mesh.GetLODNum(); ++LODIndex)
		{
			if (!GetImportedModel()->LODModels.IsValidIndex(LODIndex) || !Mesh.GetSkeletalMeshRenderData()->LODRenderData.IsValidIndex(LODIndex))
			{
				continue;
			}
			const FSkeletalMeshLODModel& ImportLODModel = GetImportedModel()->LODModels[LODIndex];
			FSkeletalMeshLODRenderData& RenderLODModel = Mesh.GetSkeletalMeshRenderData()->LODRenderData[LODIndex];
			checkf(ImportLODModel.Sections.Num() == RenderLODModel.RenderSections.Num(), TEXT("Mismatch between import and render LOD model section count for %s LOD %d. %d vs %d"),
				*Mesh.GetPathName(), LODIndex, ImportLODModel.Sections.Num(), RenderLODModel.RenderSections.Num());
			for (int32 SectionIndex = 0; SectionIndex < ImportLODModel.Sections.Num(); ++SectionIndex)
			{
				const FSkelMeshSection& ImportSection = ImportLODModel.Sections[SectionIndex];

				//In Editor we want to make sure the data is in sync between UserSectionsData and LODModel Sections
				const FSkelMeshSourceSectionUserData& SectionUserData = ImportLODModel.UserSectionsData.FindChecked(ImportSection.OriginalDataSectionIndex);
				bool bImportDataInSync = SectionUserData.bDisabled == ImportSection.bDisabled &&
					SectionUserData.bCastShadow == ImportSection.bCastShadow &&
					SectionUserData.bVisibleInRayTracing == ImportSection.bVisibleInRayTracing &&
					SectionUserData.bRecomputeTangent == ImportSection.bRecomputeTangent &&
					SectionUserData.RecomputeTangentsVertexMaskChannel == ImportSection.RecomputeTangentsVertexMaskChannel;
				//Check the cloth only for parent section, since chunked section should not have cloth
				if (bImportDataInSync && ImportSection.ChunkedParentSectionIndex == INDEX_NONE)
				{
					bImportDataInSync = SectionUserData.CorrespondClothAssetIndex == ImportSection.CorrespondClothAssetIndex &&
						SectionUserData.ClothingData.AssetGuid == ImportSection.ClothingData.AssetGuid &&
						SectionUserData.ClothingData.AssetLodIndex == ImportSection.ClothingData.AssetLodIndex;
				}

				//In Editor we want to make sure the data is in sync between UserSectionsData and RenderSections
				const FSkelMeshRenderSection& RenderSection = RenderLODModel.RenderSections[SectionIndex];
				bool bRenderDataInSync = SectionUserData.bDisabled == RenderSection.bDisabled &&
					SectionUserData.bCastShadow == RenderSection.bCastShadow &&
					SectionUserData.bVisibleInRayTracing == RenderSection.bVisibleInRayTracing &&
					SectionUserData.bRecomputeTangent == RenderSection.bRecomputeTangent &&
					SectionUserData.RecomputeTangentsVertexMaskChannel == RenderSection.RecomputeTangentsVertexMaskChannel &&
					SectionUserData.CorrespondClothAssetIndex == RenderSection.CorrespondClothAssetIndex &&
					SectionUserData.ClothingData.AssetGuid == RenderSection.ClothingData.AssetGuid &&
					SectionUserData.ClothingData.AssetLodIndex == RenderSection.ClothingData.AssetLodIndex;

				if (!bImportDataInSync || !bRenderDataInSync)
				{
					UE_ASSET_LOG(LogSkeletalMesh, Error, &Mesh, TEXT("Data out of sync in lod %d. bImportDataInSync=%d, bRenderDataInSync=%d. This happen when DDC cache has corrupted data (Key has change during the skeletalmesh build)"), LODIndex, bImportDataInSync, bRenderDataInSync);
				}
			}
		}
	}
}

bool FSkeletalMeshBuildData::IsInitialBuildDone() const
{
	//We are consider built if we have a valid lod model and a valid inline reduction cache
	return GetImportedModel() != nullptr &&
		GetImportedModel()->LODModels.Num() > 0 &&
		GetImportedModel()->LODModels[0].Sections.Num() > 0 &&
		GetImportedModel()->InlineReductionCacheDatas.Num() > 0;
}

bool FSkeletalMeshBuildData::IsReductionActive(int32 LODIndex) const
{
	const USkeletalMesh& Mesh = GetOwner();

	//Invalid LOD are not reduced
	if(!Mesh.IsValidLODIndex(LODIndex))
	{
		return false;
	}

	bool bReductionActive = false;
	if (IMeshReduction* ReductionModule = FModuleManager::Get().LoadModuleChecked<IMeshReductionManagerModule>("MeshReductionInterface").GetSkeletalMeshReductionInterface())
	{
		FSkeletalMeshOptimizationSettings ReductionSettings = Mesh.GetReductionSettings(LODIndex);
		uint32 LODVertexNumber = MAX_uint32;
		uint32 LODTriNumber = MAX_uint32;
		const FSkeletalMeshLODInfo* LODInfoPtr = Mesh.GetLODInfo(LODIndex);
		const bool bLODHasBeenSimplified = LODInfoPtr && LODInfoPtr->bHasBeenSimplified;
		//If we are not inline reduced, we wont set the LODVertexNumber and LODTriNumber from the LODModel or from the cache.
		const bool bInlineReduction = LODInfoPtr && (LODInfoPtr->ReductionSettings.BaseLOD == LODIndex);
		if (bInlineReduction && GetImportedModel() && GetImportedModel()->LODModels.IsValidIndex(LODIndex))
		{
			if (!bLODHasBeenSimplified)
			{
				LODVertexNumber = 0;
				LODTriNumber = 0;
				const FSkeletalMeshLODModel& LODModel = GetImportedModel()->LODModels[LODIndex];
				//We can take the vertices and triangles count from the source model
				for (int32 SectionIndex = 0; SectionIndex < LODModel.Sections.Num(); ++SectionIndex)
				{
					const FSkelMeshSection& Section = LODModel.Sections[SectionIndex];

					//Make sure the count fit in a uint32
					LODVertexNumber += Section.NumVertices < 0 ? 0 : Section.NumVertices;
					LODTriNumber += Section.NumTriangles;
				}
			}
			else if (GetImportedModel()->InlineReductionCacheDatas.IsValidIndex(LODIndex))
			{
				//In this case we have to use the inline cache reduction data to know how many vertices/triangles we have before the reduction
				GetImportedModel()->InlineReductionCacheDatas[LODIndex].GetCacheGeometryInfo(LODVertexNumber, LODTriNumber);
			}
		}
		bReductionActive = ReductionModule->IsReductionActive(ReductionSettings, LODVertexNumber, LODTriNumber);
	}
	return bReductionActive;
}

void FSkeletalMeshBuildData::PrepareForAsyncCompilation()
{
	// Make sure the target platform is properly initialized before accessing it from multiple threads
	ITargetPlatformManagerModule& TargetPlatformManager = GetTargetPlatformManagerRef();
	ITargetPlatform* RunningPlatform = TargetPlatformManager.GetRunningTargetPlatform();
	check(RunningPlatform);

	// Ensure those modules are loaded on the main thread - we'll need them in async tasks
	FModuleManager::Get().LoadModuleChecked<IMeshUtilities>(TEXT("MeshUtilities"));
	FModuleManager::Get().LoadModuleChecked<IMeshReductionManagerModule>(TEXT("MeshReductionInterface"));
	IEditorMeshBuilderProvider* MeshBuilderProvider = GetEditorMeshBuilderProvider();
	MeshBuilderProvider->LoadForPlatform(nullptr);
	for (const ITargetPlatform* TargetPlatform : TargetPlatformManager.GetActiveTargetPlatforms())
	{
		MeshBuilderProvider->LoadForPlatform(TargetPlatform);
	}
}

void FSkeletalMeshBuildData::SetNumReductionCaches(int32 NumLODs)
{
	GetImportedModel()->InlineReductionCacheDatas.SetNum(NumLODs);
}

void FSkeletalMeshBuildData::RemoveReductionCache(int32 LODIndex)
{
	FSkeletalMeshModel* Model = GetImportedModel();
	if (Model->InlineReductionCacheDatas.IsValidIndex(LODIndex))
	{
		Model->InlineReductionCacheDatas.RemoveAt(LODIndex);
	}
}

void FSkeletalMeshBuildData::RebuildMorphTargetNamesFromLODModels(bool bInKeepExistingNames)
{
	USkeletalMesh& Mesh = GetOwner();
	Mesh.WaitUntilAsyncPropertyReleased(ESkeletalMeshAsyncProperties::MorphTargetNames);

	TSet<FName> ValidLODModelNames;
	TArray<FName> DiscoveredNamesInOrder;
	if (const FSkeletalMeshModel* SkelMeshModel = Mesh.GetImportedModel())
	{
		for (int32 LODIndex = 0; LODIndex < SkelMeshModel->LODModels.Num(); ++LODIndex)
		{
			TArray<FName> LodKeys;
			for (const TPair<FName, FMorphTargetLODModel>& Pair : SkelMeshModel->LODModels[LODIndex].MorphTargets)
			{
				if (Pair.Key != NAME_None && (!Pair.Value.Vertices.IsEmpty() || !Pair.Value.SourceFilename.IsEmpty()))
				{
					LodKeys.Add(Pair.Key);
				}
			}
			LodKeys.Sort(FNameLexicalLess());
			for (const FName Key : LodKeys)
			{
				if (!ValidLODModelNames.Contains(Key))
				{
					ValidLODModelNames.Add(Key);
					DiscoveredNamesInOrder.Add(Key);
				}
			}
		}
	}

	if (!bInKeepExistingNames)
	{
		for (const FSkeletalMeshSourceModel& SourceModel : Mesh.GetAllSourceModels())
		{
			ValidLODModelNames.Append(SourceModel.GetMorphTargetNames());
		}
		Mesh.MorphTargetNames.RemoveAll([&ValidLODModelNames](FName InName)
		{
			return !ValidLODModelNames.Contains(InName);
		});
	}

	TSet<FName> ExistingSet(Mesh.MorphTargetNames);
	for (const FName DiscoveredName : DiscoveredNamesInOrder)
	{
		if (!ExistingSet.Contains(DiscoveredName))
		{
			Mesh.MorphTargetNames.Add(DiscoveredName);
			ExistingSet.Add(DiscoveredName);
		}
	}

	Mesh.RebuildMorphTargetIndexMap();
}

void FSkeletalMeshBuildData::SetMorphTargetsForLOD(int32 LODIndex, TMap<FName, FMorphTargetLODModel>&& InMorphTargets)
{
	FSkeletalMeshModel* SkelMeshModel = GetOwner().GetImportedModel();
	if (!ensure(SkelMeshModel && SkelMeshModel->LODModels.IsValidIndex(LODIndex)))
	{
		return;
	}

	SkelMeshModel->LODModels[LODIndex].MorphTargets = MoveTemp(InMorphTargets);
	RebuildMorphTargetNamesFromLODModels();
}

bool FSkeletalMeshBuildData::RemoveMorphTargets(TConstArrayView<FName> InMorphTargetNames, bool bInRebuildRenderMesh)
{
	if (InMorphTargetNames.IsEmpty())
	{
		return false;
	}

	USkeletalMesh& Mesh = GetOwner();
	const TArray<FName, TInlineAllocator<16>> NamesToRemove(InMorphTargetNames);
	FScopedTransaction Transaction(LOCTEXT("DeleteMorphTargets", "Delete Morph Targets"));

	bool bRemoved = false;
	for (const FName MorphTargetName : NamesToRemove)
	{
		if (Mesh.FindMorphTargetIndex(MorphTargetName) != INDEX_NONE)
		{
			Mesh.Modify();

			bool bMorphTargetRemovedFromMesh = false;
			for (int32 LODIndex = 0; LODIndex < Mesh.GetNumSourceModels(); ++LODIndex)
			{
				if (Mesh.HasMeshDescription(LODIndex))
				{
					FMeshDescription* MeshDescription = Mesh.GetMeshDescription(LODIndex);
					if (!MeshDescription)
					{
						continue;
					}
					FSkeletalMeshAttributes MeshAttributes(*MeshDescription);

					if (MeshAttributes.GetMorphTargetNames().Contains(MorphTargetName))
					{
						USkeletalMesh::FCommitMeshDescriptionParams CommitParams;
						CommitParams.bUpdateMorphTargets = true;
						CommitParams.bUpdateSkinWeightProfiles = false;
						CommitParams.bUpdateVertexAttributes = false;
						CommitParams.bUpdateVertexColors = false;

						Mesh.ModifyMeshDescription(LODIndex);
						MeshAttributes.UnregisterMorphTargetAttribute(MorphTargetName);
						Mesh.CommitMeshDescription(LODIndex, CommitParams);
						bMorphTargetRemovedFromMesh = true;
					}
				}
			}

			if (FSkeletalMeshModel* SkelMeshModel = Mesh.GetImportedModel())
			{
				for (int32 LODIndex = 0; LODIndex < SkelMeshModel->LODModels.Num(); ++LODIndex)
				{
					SkelMeshModel->LODModels[LODIndex].MorphTargets.Remove(MorphTargetName);
				}
			}

			Mesh.WaitUntilAsyncPropertyReleased(ESkeletalMeshAsyncProperties::MorphTargetNames);
			Mesh.MorphTargetNames.Remove(MorphTargetName);
			Mesh.RebuildMorphTargetIndexMap();

			if (!bMorphTargetRemovedFromMesh)
			{
				Mesh.InvalidateDeriveDataCacheGUID();
			}

			bRemoved = true;
		}

		for (int32 LODIndex = 0; LODIndex < Mesh.GetLODNum(); ++LODIndex)
		{
			FSkeletalMeshLODInfo& LODInfoEntry = *Mesh.GetLODInfo(LODIndex);
			LODInfoEntry.ImportedMorphTargetSourceFilename.Remove(MorphTargetName.ToString());
		}
	}

	if (bRemoved)
	{
		if (IsInGameThread())
		{
			Mesh.MarkPackageDirty();
			Mesh.GetPartial<FSkeletalMeshEngineData>().RefreshComponentMorphTargets();
		}

		if (bInRebuildRenderMesh)
		{
			Mesh.PostEditChange();
			FSkinnedAssetCompilingManager::Get().FinishCompilation({ &Mesh });
		}
		else if (FSkeletalMeshModel* SkelMeshModel = Mesh.GetImportedModel())
		{
			if (FSkeletalMeshRenderData* CurrentRenderData = Mesh.GetResourceForRendering())
			{
				const TOptional<FSkinnedMeshComponentRecreateRenderStateContext> RecreateContext =
					IsInGameThread() ? TOptional<FSkinnedMeshComponentRecreateRenderStateContext>(InPlace, &Mesh) : NullOpt;

				if (FApp::CanEverRender())
				{
					Mesh.ReleaseResources();
					Mesh.ReleaseResourcesFence.Wait();
				}

				const TConstArrayView<FName> OrderedNames = Mesh.GetMorphTargetNames();
				for (int32 RenderLODIndex = 0; RenderLODIndex < CurrentRenderData->LODRenderData.Num(); ++RenderLODIndex)
				{
					FSkeletalMeshLODRenderData& LODData = CurrentRenderData->LODRenderData[RenderLODIndex];
					UE::SkeletalMeshRenderData::SyncMorphTargetMetadata(LODData, Mesh, RenderLODIndex);
					LODData.MorphTargetVertexInfoBuffers.ResetCPUData();
					LODData.MorphTargetVertexInfoBuffers.SetEmptyMorphCPUDataOnInitRHI(false);

					TArray<const FMorphTargetLODModel*, TInlineAllocator<64>> MorphModelPtrs;
					if (!OrderedNames.IsEmpty() && SkelMeshModel->LODModels.IsValidIndex(RenderLODIndex))
					{
						const TMap<FName, FMorphTargetLODModel>& LodMorphs = SkelMeshModel->LODModels[RenderLODIndex].MorphTargets;
						MorphModelPtrs.Reserve(OrderedNames.Num());
						for (const FName MorphName : OrderedNames)
						{
							const FMorphTargetLODModel* Found = LodMorphs.Find(MorphName);
							MorphModelPtrs.Add((Found && !Found->Vertices.IsEmpty()) ? Found : nullptr);
						}
					}

					const FSkeletalMeshLODInfo* LODInfoEntry = Mesh.GetLODInfo(RenderLODIndex);
					const float ErrorTolerance = LODInfoEntry ? LODInfoEntry->MorphTargetPositionErrorTolerance : 20.0f;
					LODData.MorphTargetVertexInfoBuffers.InitMorphResourcesStreaming(
						GMaxRHIShaderPlatform,
						UE::MorphTargetBuild::GetVertexRanges(LODData.RenderSections),
						MorphModelPtrs,
						LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetNumVertices(),
						ErrorTolerance);
				}

				if (FApp::CanEverRender())
				{
					Mesh.InitResources();
				}
			}
		}
	}

	return bRemoved;
}

bool FSkeletalMeshBuildData::RemoveMorphTarget(const FName InMorphTargetName, bool bInRebuildRenderMesh)
{
	return RemoveMorphTargets({ InMorphTargetName }, bInRebuildRenderMesh);
}

bool FSkeletalMeshBuildData::RenameMorphTarget(FName InOldName, FName InNewName)
{
	if (InOldName.IsNone() || InNewName.IsNone())
	{
		UE_LOGFMT(LogAnimation, Warning, "Could not rename morph target from {OldName} to {NewName}. Morph target name cannot be None.", InOldName, InNewName);
		return false;
	}

	if (InNewName.ToString().Contains(TEXT(";")))
	{
		UE_LOGFMT(LogAnimation, Warning, "Could not rename morph target from {OldName} to {NewName}. Morph target name cannot contain ';'.", InOldName, InNewName);
		return false;
	}

	USkeletalMesh& Mesh = GetOwner();
	if (Mesh.FindMorphTargetIndex(InNewName) != INDEX_NONE)
	{
		UE_LOGFMT(LogAnimation, Warning, "Could not rename morph target from {OldName} to {NewName}. Destination morph target already exists.", InOldName, InNewName);
		return false;
	}

	const int32 ExistingIndex = Mesh.FindMorphTargetIndex(InOldName);
	if (ExistingIndex == INDEX_NONE)
	{
		UE_LOGFMT(LogAnimation, Warning, "Could not rename morph target from {OldName} to {NewName}. Could not find morph target.", InOldName, InNewName);
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("RenameMorphTarget", "Rename Morph Target"));
	FScopedSkeletalMeshPostEditChange ScopedPostEditChange(&Mesh);

	Mesh.Modify();

	if (FSkeletalMeshModel* SkelMeshModel = Mesh.GetImportedModel())
	{
		for (int32 LODIndex = 0; LODIndex < SkelMeshModel->LODModels.Num(); ++LODIndex)
		{
			TMap<FName, FMorphTargetLODModel>& LodMorphs = SkelMeshModel->LODModels[LODIndex].MorphTargets;
			FMorphTargetLODModel MovedModel;
			if (LodMorphs.RemoveAndCopyValue(InOldName, MovedModel))
			{
				LodMorphs.Add(InNewName, MoveTemp(MovedModel));
			}
		}
	}

	Mesh.WaitUntilAsyncPropertyReleased(ESkeletalMeshAsyncProperties::MorphTargetNames);
	Mesh.MorphTargetNames[ExistingIndex] = InNewName;
	Mesh.RebuildMorphTargetIndexMap();

	bool bMorphTargetRenamedOnMesh = false;
	for (int32 LODIndex = 0; LODIndex < Mesh.GetNumSourceModels(); ++LODIndex)
	{
		if (Mesh.HasMeshDescription(LODIndex))
		{
			FMeshDescription* MeshDescription = Mesh.GetMeshDescription(LODIndex);
			if (!MeshDescription)
			{
				continue;
			}
			FSkeletalMeshAttributes MeshAttributes(*MeshDescription);

			if (MeshAttributes.GetMorphTargetNames().Contains(InOldName))
			{
				Mesh.ModifyMeshDescription(LODIndex);

				const bool bNeedNormals = MeshAttributes.GetVertexInstanceMorphNormalDelta(InOldName).IsValid();
				if (MeshAttributes.RegisterMorphTargetAttribute(InNewName, bNeedNormals))
				{
					const TVertexAttributesConstRef<FVector3f> SourcePositionDelta{ MeshAttributes.GetVertexMorphPositionDelta(InOldName) };
					TVertexAttributesRef<FVector3f> TargetPositionDelta{ MeshAttributes.GetVertexMorphPositionDelta(InNewName) };

					TargetPositionDelta.Copy(SourcePositionDelta);

					if (bNeedNormals)
					{
						const TVertexInstanceAttributesConstRef<FVector3f> SourceNormalDelta{ MeshAttributes.GetVertexInstanceMorphNormalDelta(InOldName) };
						TVertexInstanceAttributesRef<FVector3f> TargetNormalDelta{ MeshAttributes.GetVertexInstanceMorphNormalDelta(InNewName) };
						TargetNormalDelta.Copy(SourceNormalDelta);
					}

					MeshAttributes.UnregisterMorphTargetAttribute(InOldName);

					USkeletalMesh::FCommitMeshDescriptionParams CommitParams;
					CommitParams.bUpdateMorphTargets = false;
					CommitParams.bUpdateSkinWeightProfiles = false;
					CommitParams.bUpdateVertexAttributes = false;
					CommitParams.bUpdateVertexColors = false;
					Mesh.CommitMeshDescription(LODIndex, CommitParams);
					bMorphTargetRenamedOnMesh = true;
				}
			}
		}
	}

	if (!bMorphTargetRenamedOnMesh)
	{
		Mesh.InvalidateDeriveDataCacheGUID();
	}

	for (int32 InternalLodIndex = 0; InternalLodIndex < Mesh.GetLODNum(); ++InternalLodIndex)
	{
		FSkeletalMeshLODInfo& LODInfoEntry = *Mesh.GetLODInfo(InternalLodIndex);
		if (const FMorphTargetImportedSourceFileInfo* MorphTargetImportedSourceFileInfo = LODInfoEntry.ImportedMorphTargetSourceFilename.Find(InOldName.ToString()))
		{
			const FString OldFilename = MorphTargetImportedSourceFileInfo->GetSourceFilename();
			const bool bOldIsGeneratedByEngine = MorphTargetImportedSourceFileInfo->IsGeneratedByEngine();
			FMorphTargetImportedSourceFileInfo& NewData = LODInfoEntry.ImportedMorphTargetSourceFilename.FindOrAdd(InNewName.ToString());
			NewData.SetSourceFilename(OldFilename);
			NewData.SetGeneratedByEngine(bOldIsGeneratedByEngine);
			LODInfoEntry.ImportedMorphTargetSourceFilename.Remove(InOldName.ToString());
		}
	}

	if (IsInGameThread())
	{
		Mesh.MarkPackageDirty();
		Mesh.GetPartial<FSkeletalMeshEngineData>().RefreshComponentMorphTargets();
	}

	return true;
}

bool FSkeletalMeshBuildData::RemoveSkinWeightProfiles(TConstArrayView<FName> InProfileNames, bool bInRebuildRenderMesh)
{
	USkeletalMesh& Mesh = GetOwner();
	if (Algo::NoneOf(Mesh.GetSkinWeightProfiles(), [InProfileNames](const FSkinWeightProfileInfo& Profile) { return InProfileNames.Contains(Profile.Name); }))
	{
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("RemoveSkinWeightProfiles", "Remove Skin Weight Profiles"));

	Mesh.Modify();

	// Only update skin weight profile info.
	USkeletalMesh::FCommitMeshDescriptionParams CommitParams;
	CommitParams.bUpdateMorphTargets = false;
	CommitParams.bUpdateVertexAttributes = false;
	CommitParams.bUpdateVertexColors = false;

	bool bSkinWeightProfileRemovedFromMesh = false;
	for (int32 LODIndex = 0; LODIndex < Mesh.GetNumSourceModels(); LODIndex++)
	{
		if (Mesh.HasMeshDescription(LODIndex))
		{
			// Remove the skin weight profile from the editable mesh. The render mesh will be generated from it.
			FMeshDescription* MeshDescription = Mesh.GetMeshDescription(LODIndex);
			FSkeletalMeshAttributes MeshAttributes(*MeshDescription);

			bool bNeedsCommit = false;
			for (const FName ProfileName: InProfileNames)
			{
				if (MeshAttributes.GetSkinWeightProfileNames().Contains(ProfileName))
				{
					if (!bNeedsCommit)
					{
						Mesh.ModifyMeshDescription(LODIndex);
					}
					MeshAttributes.UnregisterSkinWeightAttribute(ProfileName);
					bNeedsCommit = true;
				}
			}

			if (bNeedsCommit)
			{
				Mesh.CommitMeshDescription(LODIndex, CommitParams);
				bSkinWeightProfileRemovedFromMesh = true;
			}
		}
	}

	if (bSkinWeightProfileRemovedFromMesh && bInRebuildRenderMesh)
	{
		Mesh.PostEditChange();
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ &Mesh });
	}

	return bSkinWeightProfileRemovedFromMesh;
}

bool FSkeletalMeshBuildData::RemoveSkinWeightProfile(const FName InProfileName, bool bInRebuildRenderMesh)
{
	return RemoveSkinWeightProfiles({ InProfileName }, bInRebuildRenderMesh);
}

bool FSkeletalMeshBuildData::RenameSkinWeightProfile(FName InOldName, FName InNewName, bool bInRebuildRenderMesh)
{
	if (!FSkeletalMeshAttributes::IsValidSkinWeightProfileName(InOldName) ||
		!FSkeletalMeshAttributes::IsValidSkinWeightProfileName(InNewName))
	{
		return false;
	}

	if (InOldName == InNewName)
	{
		return true;
	}

	USkeletalMesh& Mesh = GetOwner();
	{
		const TArray<FSkinWeightProfileInfo>& Profiles = Mesh.GetSkinWeightProfiles();
		const bool bHasOldName = Profiles.ContainsByPredicate(
			[InOldName](const FSkinWeightProfileInfo& P) { return P.Name == InOldName; });
		const bool bHasNewName = Profiles.ContainsByPredicate(
			[InNewName](const FSkinWeightProfileInfo& P) { return P.Name == InNewName; });
		if (!bHasOldName || bHasNewName)
		{
			return false;
		}
	}

	// Stop before mutating if any LOD already has the new profile, which would half-rename the asset.
	{
		const int32 NumSourceModels = Mesh.GetNumSourceModels();
		for (int32 LODIndex = 0; LODIndex < NumSourceModels; ++LODIndex)
		{
			if (!Mesh.HasMeshDescription(LODIndex))
			{
				continue;
			}
			FMeshDescription* MeshDescription = Mesh.GetMeshDescription(LODIndex);
			if (!MeshDescription)
			{
				continue;
			}
			FSkeletalMeshAttributes Attributes(*MeshDescription);
			const TArray<FName> ProfileNames = Attributes.GetSkinWeightProfileNames(/*bInUserDefinedOnly=*/true);
			if (ProfileNames.Contains(InOldName) && ProfileNames.Contains(InNewName))
			{
				return false;
			}
		}
	}

	const FScopedTransaction Transaction(LOCTEXT("RenameSkinWeightProfile", "Rename Skin Weight Profile"));
	Mesh.Modify();

	{
		const FSkinnedMeshComponentRecreateRenderStateContext RecreateContext(&Mesh);

		for (FSkinWeightProfileInfo& ProfileInfo : Mesh.GetSkinWeightProfiles())
		{
			if (ProfileInfo.Name == InOldName)
			{
				ProfileInfo.Name = InNewName;
			}
		}

		for (FSkeletalMeshLODModel& LODModel : Mesh.GetImportedModel()->LODModels)
		{
			FImportedSkinWeightProfileData ProfileData;
			if (LODModel.SkinWeightProfiles.RemoveAndCopyValue(InOldName, ProfileData))
			{
				LODModel.SkinWeightProfiles.Add(InNewName, ProfileData);
			}
		}

		USkeletalMesh::FCommitMeshDescriptionParams CommitParams;
		{
			CommitParams.bUpdateMorphTargets = false;
			CommitParams.bUpdateVertexAttributes = false;
			CommitParams.bUpdateVertexColors = false;
			CommitParams.bUpdateSkinWeightProfiles = true;
		}

		const int32 NumSourceModels = Mesh.GetNumSourceModels();
		for (int32 LODIndex = 0; LODIndex < NumSourceModels; ++LODIndex)
		{
			if (!Mesh.HasMeshDescription(LODIndex))
			{
				continue;
			}
			FMeshDescription* MeshDescription = Mesh.GetMeshDescription(LODIndex);
			if (!MeshDescription)
			{
				continue;
			}
			FSkeletalMeshAttributes Attributes(*MeshDescription);
			if (!Attributes.GetSkinWeightProfileNames(/*bInUserDefinedOnly=*/true).Contains(InOldName))
			{
				continue;
			}
			Mesh.ModifyMeshDescription(LODIndex);
			if (Attributes.RenameSkinWeightAttribute(InOldName, InNewName))
			{
				Mesh.CommitMeshDescription(LODIndex, CommitParams);
			}
		}
	}

	if (bInRebuildRenderMesh)
	{
		Mesh.PostEditChange();
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ &Mesh });
	}

	return true;
}

void FSkeletalMeshBuildData::RemoveMeshSection(int32 InLodIndex, int32 InSectionIndex)
{
	USkeletalMesh& Mesh = GetOwner();

	// Need a mesh resource
	if (Mesh.GetImportedModel() == nullptr)
	{
		UE_LOGF(LogSkeletalMesh, Warning, "Failed to remove skeletal mesh section, ImportedResource is invalid.");
		return;
	}

	// Need a valid LOD
	if (!Mesh.GetImportedModel()->LODModels.IsValidIndex(InLodIndex))
	{
		UE_LOGF(LogSkeletalMesh, Warning, "Failed to remove skeletal mesh section, LOD%d does not exist in the mesh", InLodIndex);
		return;
	}

	FSkeletalMeshLODModel& LodModel = Mesh.GetImportedModel()->LODModels[InLodIndex];

	// Need a valid section
	if (!LodModel.Sections.IsValidIndex(InSectionIndex))
	{
		UE_LOGF(LogSkeletalMesh, Warning, "Failed to remove skeletal mesh section, Section %d does not exist in LOD%d.", InSectionIndex, InLodIndex);
		return;
	}

	FSkelMeshSection& SectionToDisable = LodModel.Sections[InSectionIndex];

	//Get the UserSectionData
	FSkelMeshSourceSectionUserData& UserSectionToDisableData = LodModel.UserSectionsData.FindChecked(SectionToDisable.OriginalDataSectionIndex);

	if(UserSectionToDisableData.HasClothingData())
	{
		// Can't remove this, clothing currently relies on it
		UE_LOGF(LogSkeletalMesh, Warning, "Failed to remove skeletal mesh section, clothing is currently bound to Lod%d Section %d, unbind clothing before removal.", InLodIndex, InSectionIndex);
		return;
	}

	if (!UserSectionToDisableData.bDisabled || !SectionToDisable.bDisabled)
	{
		//Scope a post edit change
		FScopedSkeletalMeshPostEditChange ScopedPostEditChange(&Mesh);
		// Valid to disable, dirty the mesh
		Mesh.Modify();
		Mesh.PreEditChange(nullptr);
		//Disable the section
		UserSectionToDisableData.bDisabled = true;
		SectionToDisable.bDisabled = true;
	}
}

void FSkeletalMeshBuildData::ValidateAllLodMaterialIndexes()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSkeletalMeshBuildData::ValidateAllLodMaterialIndexes);

	USkeletalMesh& Mesh = GetOwner();
	for (int32 LodIndex = 0; LodIndex < Mesh.GetLODNum(); LodIndex++)
	{
		FSkeletalMeshLODInfo* LODInfoPtr = Mesh.GetLODInfo(LodIndex);
		if (!LODInfoPtr)
		{
			continue;
		}
		FSkeletalMeshLODModel& LODModel = Mesh.GetImportedModel()->LODModels[LodIndex];
		const int32 SectionNum = LODModel.Sections.Num();
		const TArray<FSkeletalMaterial>& ListOfMaterials = Mesh.GetMaterials();
		//See if more then one section use the same UserSectionData
		for (int32 SectionIndex = 0; SectionIndex < SectionNum; ++SectionIndex)
		{
			int32 LodMaterialMapOverride = INDEX_NONE;
			FSkelMeshSection& Section = LODModel.Sections[SectionIndex];
			//Validate and fix the LODMaterialMap override
			if (LODInfoPtr->LODMaterialMap.IsValidIndex(SectionIndex) && LODInfoPtr->LODMaterialMap[SectionIndex] != INDEX_NONE)
			{
				LodMaterialMapOverride = LODInfoPtr->LODMaterialMap[SectionIndex];
				if (!ListOfMaterials.IsValidIndex(LodMaterialMapOverride))
				{
					UE_ASSET_LOG(LogSkeletalMesh
						, Display
						, &Mesh
						, TEXT("Fix LOD %d Section %d LODMaterialMap override material index from %d to INDEX_NONE. The value is not pointing on a valid Material slot index.")
						, LodIndex
						, SectionIndex
						, LodMaterialMapOverride);
					LODInfoPtr->LODMaterialMap[SectionIndex] = INDEX_NONE;
				}
			}
			//Validate and fix the section material index
			{
				if (!ListOfMaterials.IsValidIndex(Section.MaterialIndex))
				{
					if (LodMaterialMapOverride != INDEX_NONE)
					{
						UE_ASSET_LOG(LogSkeletalMesh
							, Display
							, &Mesh
							, TEXT("Fix LOD %d Section %d Material index from %d to %d. The fallback value is from the LODMaterialMap Override. The value is not pointing on a valid Material slot index.")
							, LodIndex
							, SectionIndex
							, Section.MaterialIndex
							, LodMaterialMapOverride);
						Section.MaterialIndex = LodMaterialMapOverride;
					}
					else
					{
						//Fall back on the original section index
						if (ListOfMaterials.IsValidIndex(Section.OriginalDataSectionIndex))
						{
							UE_ASSET_LOG(LogSkeletalMesh
								, Display
								, &Mesh
								, TEXT("Fix LOD %d Section %d Material index from %d to %d. The fallback value is from the OriginalDataSectionIndex. The value is not pointing on a valid Material slot index.")
								, LodIndex
								, SectionIndex
								, Section.MaterialIndex
								, Section.OriginalDataSectionIndex);
							Section.MaterialIndex = Section.OriginalDataSectionIndex;
						}
						else
						{
							UE_ASSET_LOG(LogSkeletalMesh
								, Display
								, &Mesh
								, TEXT("Fix LOD %d Section %d Material index from %d to 0. The fallback value is 0. The value is not pointing on a valid Material slot index.")
								, LodIndex
								, SectionIndex
								, Section.MaterialIndex);
							//Fallback on material index 0
							Section.MaterialIndex = 0;
						}
					}
				}
			}
		}
	}
}

void FSkeletalMeshBuildData::UpdateGenerateUpToData()
{
	USkeletalMesh& Mesh = GetOwner();
	for (int32 LodIndex = 0; LodIndex < Mesh.GetImportedModel()->LODModels.Num(); ++LodIndex)
	{
		FSkeletalMeshLODModel& LodModel = Mesh.GetImportedModel()->LODModels[LodIndex];
		for (int32 SectionIndex = 0; SectionIndex < LodModel.Sections.Num(); ++SectionIndex)
		{
			int32 SpecifiedLodIndex = LodModel.Sections[SectionIndex].GenerateUpToLodIndex;
			if (SpecifiedLodIndex != -1 && SpecifiedLodIndex < LodIndex)
			{
				LodModel.Sections[SectionIndex].GenerateUpToLodIndex = LodIndex;
			}
		}
	}
}

void FSkeletalMeshBuildData::AddBoneToReductionSetting(int32 LODIndex, const TArray<FName>& BoneNames)
{
	if (FSkeletalMeshLODInfo* MeshLODInfo = GetOwner().GetLODInfo(LODIndex))
	{
		for (const FName& BoneName : BoneNames)
		{
			MeshLODInfo->BonesToRemove.AddUnique(BoneName);
		}
	}
}

void FSkeletalMeshBuildData::AddBoneToReductionSetting(int32 LODIndex, FName BoneName)
{
	if (FSkeletalMeshLODInfo* MeshLODInfo = GetOwner().GetLODInfo(LODIndex))
	{
		MeshLODInfo->BonesToRemove.AddUnique(BoneName);
	}
}

void FSkeletalMeshBuildData::RemoveLegacyClothingSections()
{
	USkeletalMesh& Mesh = GetOwner();

	// Remove duplicate skeletal mesh sections previously used for clothing simulation
	if(Mesh.GetLinkerCustomVersion(FSkeletalMeshCustomVersion::GUID) < FSkeletalMeshCustomVersion::RemoveDuplicatedClothingSections)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSkeletalMeshBuildData::RemoveLegacyClothingSections);

		if(FSkeletalMeshModel* Model = Mesh.GetImportedModel())
		{
			for(FSkeletalMeshLODModel& LodModel : Model->LODModels)
			{
				int32 ClothingSectionCount = 0;
				uint32 BaseVertex = MAX_uint32;
				int32 VertexCount = 0;
				uint32 BaseIndex = MAX_uint32;
				int32 IndexCount = 0;

				for(int32 SectionIndex = 0; SectionIndex < LodModel.Sections.Num(); ++SectionIndex)
				{
					FSkelMeshSection& Section = LodModel.Sections[SectionIndex];

					// If the section is disabled, it could be a clothing section
					if(Section.bLegacyClothingSection_DEPRECATED && Section.CorrespondClothSectionIndex_DEPRECATED != INDEX_NONE)
					{
						FSkelMeshSection& DuplicatedSection = LodModel.Sections[Section.CorrespondClothSectionIndex_DEPRECATED];

						// Cache the base index for the first clothing section (will be in correct order)
						BaseVertex = FMath::Min(DuplicatedSection.BaseVertexIndex, BaseVertex);
						BaseIndex = FMath::Min(DuplicatedSection.BaseIndex, BaseIndex);

						VertexCount += DuplicatedSection.SoftVertices.Num();
						IndexCount += DuplicatedSection.NumTriangles * 3;

						// Mapping data for clothing could be built either on the source or the
						// duplicated section and has changed a few times, so check here for
						// where to get our data from
						constexpr int32 ClothLODBias = 0;  // There isn't any cloth LOD bias on legacy sections
						if (DuplicatedSection.ClothMappingDataLODs.Num() && DuplicatedSection.ClothMappingDataLODs[ClothLODBias].Num())
						{
							Section.ClothingData = DuplicatedSection.ClothingData;
							Section.ClothMappingDataLODs = DuplicatedSection.ClothMappingDataLODs;
						}

						Section.CorrespondClothAssetIndex = Mesh.GetPartial<FSkinnedAssetExtension>().GetClothingAssetIndex(Section.ClothingData.AssetGuid);

						Section.BoneMap = DuplicatedSection.BoneMap;
						Section.bLegacyClothingSection_DEPRECATED = false;

						// Remove the reference index
						Section.CorrespondClothSectionIndex_DEPRECATED = INDEX_NONE;

						//Make sure the UserSectionsData is up to date
						if (FSkelMeshSourceSectionUserData* SectionUserData = LodModel.UserSectionsData.Find(Section.OriginalDataSectionIndex))
						{
							SectionUserData->CorrespondClothAssetIndex = Section.CorrespondClothAssetIndex;
							SectionUserData->ClothingData = Section.ClothingData;
						}

						ClothingSectionCount++;
					}
					else
					{
						Section.CorrespondClothAssetIndex = INDEX_NONE;
						Section.ClothingData.AssetGuid = FGuid();
						Section.ClothingData.AssetLodIndex = INDEX_NONE;
						Section.ClothMappingDataLODs.Empty();
					}
				}

				if(BaseVertex != MAX_uint32 && BaseIndex != MAX_uint32)
				{
					// Remove from section list
					LodModel.Sections.RemoveAt(LodModel.Sections.Num() - ClothingSectionCount, ClothingSectionCount);

					// Clean up actual geometry
					LodModel.IndexBuffer.RemoveAt(BaseIndex, IndexCount);
					LodModel.NumVertices -= VertexCount;

					// Clean up index entries above the base we removed.
					// Ideally this shouldn't be unnecessary as clothing was at the end of the buffer
					// but this will always be safe to run to make sure adjacency generates correctly.
					for(uint32& Index : LodModel.IndexBuffer)
					{
						if(Index >= BaseVertex)
						{
							Index -= VertexCount;
						}
					}
				}
			}
		}
	}
}

TMap<FVector3f, FColor> FSkeletalMeshBuildData::GetVertexColorData(uint32 PaintingMeshLODIndex) const
{
	const USkeletalMesh& Mesh = GetOwner();
	TMap<FVector3f, FColor> VertexColorData;
	const FSkeletalMeshModel* SkeletalMeshModel = Mesh.GetImportedModel();
	if (Mesh.GetHasVertexColors() && SkeletalMeshModel && SkeletalMeshModel->LODModels.IsValidIndex(PaintingMeshLODIndex))
	{
		const TArray<FSkelMeshSection>& Sections = SkeletalMeshModel->LODModels[PaintingMeshLODIndex].Sections;

		for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); ++SectionIndex)
		{
			const TArray<FSoftSkinVertex>& SoftVertices = Sections[SectionIndex].SoftVertices;

			for (int32 VertexIndex = 0; VertexIndex < SoftVertices.Num(); ++VertexIndex)
			{
				const FVector3f& Position(SoftVertices[VertexIndex].Position);
				FColor& Color = VertexColorData.FindOrAdd(Position);
				Color = SoftVertices[VertexIndex].Color;
			}
		}
	}

	return VertexColorData;
}

void FSkeletalMeshBuildData::GetMeshDescriptionFromLODModel(int32 LODIndex, FMeshDescription& OutMeshDescription) const
{
	const USkeletalMesh& Mesh = GetOwner();

	TArray<FName> MaterialSlotNames;
	Algo::Transform(Mesh.GetMaterials(), MaterialSlotNames, &FSkeletalMaterial::ImportedMaterialSlotName);

	Mesh.GetImportedModel()->LODModels[LODIndex].GetMeshDescription(Mesh.GetMorphTargetNames(), Mesh.GetRefSkeleton(), MaterialSlotNames, Mesh.GetHasVertexColors(), OutMeshDescription);
}

#undef LOCTEXT_NAMESPACE

////////////////////////////////////////////////////////////////////////////////////////////////////
// FSkeletalMeshBuildFunctions

FString FSkeletalMeshBuildFunctions::BuildDerivedDataKey(const ITargetPlatform* TargetPlatform, int32 DirectConversionOverride)
{
	return GetOwner().GetPartial<FSkeletalMeshBuildData>().BuildDerivedDataKey(TargetPlatform, DirectConversionOverride);
}

bool FSkeletalMeshBuildFunctions::IsInitialBuildDone() const
{
	return GetOwner().GetPartial<FSkeletalMeshBuildData>().IsInitialBuildDone();
}

void FSkeletalMeshBuildFunctions::PrepareForAsyncCompilation()
{
	GetOwner().GetPartial<FSkeletalMeshBuildData>().PrepareForAsyncCompilation();
}

void FSkeletalMeshBuildFunctions::CacheDerivedData(FSkinnedAssetCompilationContext& Context)
{
	GetOwner().GetPartial<FSkeletalMeshBuildData>().CacheDerivedData(Context);
}

void FSkeletalMeshBuildFunctions::PrepareDerivedDataForActiveTargetPlatforms()
{
	GetOwner().GetPartial<FSkeletalMeshBuildData>().PrepareDerivedDataForActiveTargetPlatforms();
}

FSkeletalMeshRenderData* FSkeletalMeshBuildFunctions::GetPlatformRenderData(const ITargetPlatform* TargetPlatform, bool bIsSerializeSaving)
{
	return &GetOwner().GetPartial<FSkeletalMeshBuildData>().GetPlatformRenderData(TargetPlatform, bIsSerializeSaving);
}

void FSkeletalMeshBuildFunctions::CheckRenderDataInSync() const
{
	GetOwner().GetPartial<FSkeletalMeshBuildData>().CheckRenderDataInSync();
}

void FSkeletalMeshBuildFunctions::SerializeImportedModel(FArchive& Ar)
{
	GetOwner().GetPartial<FSkeletalMeshBuildData>().SerializeImportedModel(Ar);
}

void FSkeletalMeshBuildFunctions::SkipLegacySourceModel(FArchive& Ar)
{
	GetOwner().GetPartial<FSkeletalMeshBuildData>().SkipLegacySourceModel(Ar);
}

void FSkeletalMeshBuildFunctions::InvalidateImportedModel()
{
	GetOwner().GetPartial<FSkeletalMeshBuildData>().InvalidateImportedModel();
}

void FSkeletalMeshBuildFunctions::SetNumReductionCaches(int32 NumLODs)
{
	GetOwner().GetPartial<FSkeletalMeshBuildData>().SetNumReductionCaches(NumLODs);
}

void FSkeletalMeshBuildFunctions::RemoveReductionCache(int32 LODIndex)
{
	GetOwner().GetPartial<FSkeletalMeshBuildData>().RemoveReductionCache(LODIndex);
}

bool FSkeletalMeshBuildFunctions::StreamsLODsByDefault(const ITargetPlatform& TargetPlatform) const
{
	return FSkeletalMeshProjectSettings::StreamsLODs(*TargetPlatform.IniPlatformName());
}

bool FSkeletalMeshBuildFunctions::DiscardsOptionalLODsByDefault(const ITargetPlatform& TargetPlatform) const
{
	return FSkeletalMeshProjectSettings::DiscardsOptionalLODs(*TargetPlatform.IniPlatformName());
}

#endif // WITH_EDITOR
