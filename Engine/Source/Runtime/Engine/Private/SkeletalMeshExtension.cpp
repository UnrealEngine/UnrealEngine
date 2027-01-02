// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshExtension.h"

#include "Animation/LegacyMorphTarget.h"
#include "Animation/MeshDeformer.h"
#include "Animation/MeshDeformerCollection.h"
#include "Animation/Skeleton.h"
#include "ClothingAssetBase.h"
#include "EditorFramework/AssetImportData.h"
#include "PhysicsEngine/BodySetup.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Rendering/SkeletalMeshHalfEdgeBufferAccessor.h"
#include "Rendering/SkinWeightProfileDefaults.h"
#include "SkeletalMeshEngineData.h"
#include "SkeletalMeshLegacyCustomVersions.h"
#include "SkinnedAssetEngineFunctions.h"
#include "SkinnedMeshComponentScopes.h"
#include "UObject/ObjectVersion.h"
#include "UObject/UnrealType.h"

#if WITH_EDITORONLY_DATA
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(SkeletalMeshExtension)

#if WITH_EDITOR

TOptional<FSkinnedAssetBuildSettings> FSkeletalMeshExtension::GetBuildSettings(const ITargetPlatform& TargetPlatform) const
{
	return FSkinnedAssetEngineFunctions::MakeBuildSettings(TargetPlatform);
}

#endif // WITH_EDITOR

void FSkeletalMeshExtension::AddPreloadDependencies(TArray<UObject*>& OutDeps)
{
	OutDeps.Add(GetOwner().GetPartial<FSkeletalMeshEngineData>().GetSkeleton());
}

void FSkeletalMeshExtension::SerializeEnd(FArchive& Ar)
{
	FSkeletalMeshEngineData& EngineData = GetOwner().GetPartial<FSkeletalMeshEngineData>();
	if (EngineData.GetEnablePerPolyCollision())
	{
		UBodySetup* BodySetup = EngineData.GetBodySetup();
		Ar << BodySetup;
		EngineData.SetBodySetup(BodySetup);
	}

#if WITH_EDITOR
	// The mesh post loads these objects, which needs their data to be loaded
	if (Ar.IsLoading() && !Ar.IsTransacting())
	{
		for (UClothingAssetBase* ClothingAsset : EngineData.GetMeshClothingAssets())
		{
			if (ClothingAsset)
			{
				Ar.Preload(ClothingAsset);
			}
		}

		for (UMorphTarget* LegacyMorphTarget : EngineData.MorphTargets_DEPRECATED)
		{
			if (LegacyMorphTarget)
			{
				Ar.Preload(LegacyMorphTarget);
			}
		}
	}
#endif
}

void FSkeletalMeshExtension::UpdateReferenceSkeleton()
{
	USkeletalMesh& Mesh = GetOwner();
	if (USkeleton* Skeleton = Mesh.GetPartial<FSkeletalMeshEngineData>().GetSkeleton())
	{
		Skeleton->ConditionalPostLoad();

		constexpr bool bRebuildNameMap = false;
		USkeleton::RebuildRefSkeleton(Mesh.GetRefSkeleton(), Skeleton, bRebuildNameMap);
	}
}

void FSkeletalMeshExtension::OnReferenceSkeletonChanged()
{
	USkeletalMesh& Mesh = GetOwner();
	if (USkeleton* Skeleton = Mesh.GetPartial<FSkeletalMeshEngineData>().GetSkeleton())
	{
		Skeleton->RemoveLinkup(&Mesh);
	}
}

bool FSkeletalMeshExtension::NeedsHalfEdgeBuffer() const
{
	const FSkeletalMeshEngineData& EngineData = GetOwner().GetPartial<FSkeletalMeshEngineData>();
	if (SkeletalMeshHalfEdgeBufferAccessor::IsHalfEdgeRequired(EngineData.GetDefaultMeshDeformer()))
	{
		return true;
	}

	if (const UMeshDeformerCollection* TargetMeshDeformers = EngineData.GetTargetMeshDeformers())
	{
		for (const TSoftObjectPtr<UMeshDeformer>& MeshDeformer : TargetMeshDeformers->GetMeshDeformers())
		{
			if (SkeletalMeshHalfEdgeBufferAccessor::IsHalfEdgeRequired(MeshDeformer))
			{
				return true;
			}
		}
	}

	return false;
}

void FSkeletalMeshExtension::ApplyDefaultSkinWeightProfile(int32 LODIndex, FSkinWeightProfilesData& ProfilesData)
{
#if !WITH_EDITOR
	if (GSkinWeightProfilesLoadByDefaultMode == 1)
	{
		// Only allow overriding the base buffer in non-editor builds as it could otherwise be serialized into the asset
		FSkinWeightProfileDefaults::OverrideBaseBuffer(GetOwner(), ProfilesData, LODIndex);
	}
	else
#endif
	if (GSkinWeightProfilesLoadByDefaultMode == 3)
	{
		FSkinWeightProfileDefaults::SetDynamicProfile(GetOwner(), ProfilesData, LODIndex, true);
	}
}

#if WITH_EDITORONLY_DATA

void FSkeletalMeshExtension::SerializeLegacyEditorData(FArchive& Ar)
{
	USkeletalMesh& Mesh = GetOwner();
	FSkeletalMeshEngineData& EngineData = Mesh.GetPartial<FSkeletalMeshEngineData>();

	if (Ar.IsLoading() && Ar.UEVer() < VER_UE4_ASSET_IMPORT_DATA_AS_JSON && !EngineData.GetAssetImportData())
	{
		// AssetImportData should always be valid
		EngineData.SetAssetImportData(NewObject<UAssetImportData>(&Mesh, TEXT("AssetImportData")));
	}

	// SourceFilePath and SourceFileTimestamp were moved into a subobject
	if (Ar.IsLoading() && Ar.UEVer() < VER_UE4_ADDED_FBX_ASSET_IMPORT_DATA && EngineData.GetAssetImportData())
	{
		FAssetImportInfo Info;
		Info.Insert(FAssetImportInfo::FSourceFile(Mesh.SourceFilePath_DEPRECATED));
		EngineData.GetAssetImportData()->SourceData = MoveTemp(Info);

		Mesh.SourceFilePath_DEPRECATED = TEXT("");
		Mesh.SourceFileTimestamp_DEPRECATED = TEXT("");
	}

	if (Ar.UEVer() >= VER_UE4_APEX_CLOTH && Ar.CustomVer(FSkeletalMeshCustomVersion::GUID) < FSkeletalMeshCustomVersion::NewClothingSystemAdded)
	{
		// Serialize non-UPROPERTY ApexClothingAsset data.
		for (FClothingAssetData_Legacy& ClothingAsset : EngineData.GetClothingAssets_DEPRECATED())
		{
			Ar << ClothingAsset;
		}
	}

	if (Ar.UEVer() < VER_UE4_SKELETON_ASSET_PROPERTY_TYPE_CHANGE)
	{
		EngineData.GetPreviewAttachedAssetContainer().SaveAttachedObjectsFromDeprecatedProperties();
	}
}

TArray<FDerivedBoneInfo, TInlineAllocator<8>> FSkeletalMeshExtension::GetDerivedBones() const
{
	return USkeleton::GetDerivedBones(GetOwner().GetPartial<FSkeletalMeshEngineData>().GetSkeleton());
}

#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR

TUniquePtr<ISkinnedAssetBuildScope> FSkeletalMeshExtension::BeginBuild()
{
	constexpr bool bRefreshBounds = false;
	return MakeUnique<FSkinnedMeshComponentRecreateRenderStateContext>(&GetOwner(), bRefreshBounds);
}

void FSkeletalMeshExtension::GetBuildDependencies(TArray<USkinnedAsset*>& OutDependencies) const
{
	for (const UClothingAssetBase* ClothingAsset : GetOwner().GetPartial<FSkeletalMeshEngineData>().GetMeshClothingAssets())
	{
		if (ClothingAsset)
		{
			ClothingAsset->GetSkinnedAssetDependencies(OutDependencies);
		}
	}
}

// Fold each bound section's cloth render data guid into the derived data key in section order
void FSkeletalMeshExtension::AppendDerivedDataKey(FString& KeySuffix) const
{
	const USkeletalMesh& Mesh = GetOwner();

	// Map each clothing asset's binding guid to its render data guid
	TMap<FGuid, FGuid> BindingToRenderDataGuid;
	for (const UClothingAssetBase* ClothingAsset : Mesh.GetPartial<FSkeletalMeshEngineData>().GetMeshClothingAssets())
	{
		if (ClothingAsset)
		{
			if (const FGuid RenderDataKeyGuid = ClothingAsset->GetRenderDataKeyGuid(); RenderDataKeyGuid.IsValid())
			{
				BindingToRenderDataGuid.Add(ClothingAsset->GetAssetGuid(), RenderDataKeyGuid);
			}
		}
	}
	if (BindingToRenderDataGuid.IsEmpty())
	{
		return;
	}

	// Append each bound section's LOD index, imported section index, and render data guid, so moving a cloth to another section re-keys.
	// Bone chunking makes the section order platform dependent, so the imported section index identifies the section.
	const TIndirectArray<FSkeletalMeshLODModel>& LODModels = Mesh.GetImportedModel()->LODModels;
	for (int32 LODIndex = 0; LODIndex < LODModels.Num(); ++LODIndex)
	{
		for (const FSkelMeshSection& Section : LODModels[LODIndex].Sections)
		{
			if (Section.ChunkedParentSectionIndex == INDEX_NONE && Section.ClothingData.AssetGuid.IsValid())  // Only parent sections own a cloth binding
			{
				if (const FGuid* const RenderDataKeyGuid = BindingToRenderDataGuid.Find(Section.ClothingData.AssetGuid))
				{
					KeySuffix += FString::Printf(TEXT("%d_%d_"), LODIndex, Section.OriginalDataSectionIndex);
					KeySuffix += RenderDataKeyGuid->ToString(EGuidFormats::Digits);
				}
			}
		}
	}
}

bool FSkeletalMeshExtension::HasClothingAssets() const
{
	return !GetOwner().GetPartial<FSkeletalMeshEngineData>().GetMeshClothingAssets().IsEmpty();
}

int32 FSkeletalMeshExtension::GetClothingAssetIndex(const FGuid& AssetGuid) const
{
	return GetOwner().GetPartial<FSkeletalMeshEngineData>().GetClothingAssetIndex(AssetGuid);
}

void FSkeletalMeshExtension::PostLoadClothing()
{
	// TODO: Remove all UObject PostLoad dependencies.
	//       Even with these ConditionalPostLoad calls, the UObject PostLoads' order of execution cannot be guaranted.
	//       E.g. in some instance it has been found that the SkeletalMesh EndLoad can trigger a ConditionalPostLoad
	//       on the cloth assets even before reaching this point.
	//       In these occurences, the cloth asset's RF_NeedsPostLoad flag is already cleared despite its PostLoad still
	//       being un-executed, making the following block code ineffective.
	for (UClothingAssetBase* ClothingAsset : GetOwner().GetPartial<FSkeletalMeshEngineData>().GetMeshClothingAssets())
	{
		if (ClothingAsset)
		{
			ClothingAsset->ConditionalPostLoad();
		}
	}
}

void FSkeletalMeshExtension::UnbindUnusedClothing()
{
	USkeletalMesh& Mesh = GetOwner();
	FSkeletalMeshEngineData& EngineData = Mesh.GetPartial<FSkeletalMeshEngineData>();
	if (EngineData.GetMeshClothingAssets().IsEmpty())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(UnbindUnusedCloths);

	TArray<UClothingAssetBase*> UsedClothingAssets;
	EngineData.GetClothingAssetsInUse(UsedClothingAssets);
	for (UClothingAssetBase* ClothingAsset : EngineData.GetMeshClothingAssets())
	{
		if (!ClothingAsset)
		{
			continue;
		}

		const bool bUsed = UsedClothingAssets.ContainsByPredicate([ClothingAsset](const UClothingAssetBase* UsedClothingAsset)
		{
			return UsedClothingAsset->GetAssetGuid() == ClothingAsset->GetAssetGuid();
		});
		if (!bUsed)
		{
			//No post edit change and no reregister, we just prevent the inner scope to call postedit change and reregister
			FScopedSkeletalMeshPostEditChange ScopedPostEditChange(&Mesh, false, false);
			//Make sure the asset is unbind, some old code path was allowing to have bind cloth asset not present in the imported model.
			//The old inline reduction code was not rebinding the cloth asset nor unbind it.
			ClothingAsset->UnbindFromSkeletalMesh(&Mesh, INDEX_NONE, INDEX_NONE);
		}
	}
}

void FSkeletalMeshExtension::UpdateClothingLODBias()
{
	USkeletalMesh& Mesh = GetOwner();
	for (UClothingAssetBase* ClothingAsset : Mesh.GetPartial<FSkeletalMeshEngineData>().GetMeshClothingAssets())
	{
		if (ClothingAsset)
		{
			ClothingAsset->UpdateAllLODBiasMappings(&Mesh);
		}
	}
}

bool FSkeletalMeshExtension::OnPropertyChanged(const FPropertyChangedEvent& PropertyChangedEvent)
{
	if (!PropertyChangedEvent.Property)
	{
		return false;
	}

	USkeletalMesh& Mesh = GetOwner();
	const FName PropertyName = PropertyChangedEvent.Property->GetFName();
	if (GIsEditor && PropertyName == FSkeletalMeshEngineData::GetPhysicsAssetMemberName())
	{
		RefreshSkelMeshOnPhysicsAssetChange(&Mesh);
	}
	else if (GIsEditor && PropertyName == FSkeletalMeshEngineData::GetEnablePerPolyCollisionMemberName())
	{
		Mesh.GetPartial<FSkeletalMeshEngineData>().BuildPhysicsData();
	}

	return PropertyName == FSkeletalMeshEngineData::GetPostProcessAnimBlueprintMemberName();
}

void FSkeletalMeshExtension::ReregisterComponents()
{
	FScopedSkeletalMeshReregisterContexts ReregisterContext(&GetOwner());
}

#endif // WITH_EDITOR
