// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/SkinnedAssetExtension.h"

#include "Serialization/Archive.h"
#include "UObject/UObjectSerializeContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SkinnedAssetExtension)

FSkinnedAssetExtension::~FSkinnedAssetExtension() = default;

#if WITH_EDITOR

TOptional<FSkinnedAssetBuildSettings> FSkinnedAssetExtension::GetBuildSettings(const ITargetPlatform& TargetPlatform) const
{
	return {};
}

#endif // WITH_EDITOR

void FSkinnedAssetExtension::AddPreloadDependencies(TArray<UObject*>& OutDeps)
{
}

void FSkinnedAssetExtension::SerializeEnd(FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		UE::CoreUObject::SkipToEndOfExport(Ar, &GetOwner());
	}
}

void FSkinnedAssetExtension::UpdateReferenceSkeleton()
{
}

void FSkinnedAssetExtension::OnReferenceSkeletonChanged()
{
}

bool FSkinnedAssetExtension::NeedsHalfEdgeBuffer() const
{
	return false;
}

void FSkinnedAssetExtension::ApplyDefaultSkinWeightProfile(int32 LODIndex, FSkinWeightProfilesData& ProfilesData)
{
}

#if WITH_EDITORONLY_DATA

void FSkinnedAssetExtension::SerializeLegacyEditorData(FArchive& Ar)
{
}

TArray<FDerivedBoneInfo, TInlineAllocator<8>> FSkinnedAssetExtension::GetDerivedBones() const
{
	return {};
}

#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR

TUniquePtr<ISkinnedAssetBuildScope> FSkinnedAssetExtension::BeginBuild()
{
	return nullptr;
}

void FSkinnedAssetExtension::GetBuildDependencies(TArray<USkinnedAsset*>& OutDependencies) const
{
}

void FSkinnedAssetExtension::AppendDerivedDataKey(FString& KeySuffix) const
{
}

bool FSkinnedAssetExtension::HasClothingAssets() const
{
	return false;
}

int32 FSkinnedAssetExtension::GetClothingAssetIndex(const FGuid& AssetGuid) const
{
	return INDEX_NONE;
}

void FSkinnedAssetExtension::PostLoadClothing()
{
}

void FSkinnedAssetExtension::UnbindUnusedClothing()
{
}

void FSkinnedAssetExtension::UpdateClothingLODBias()
{
}

bool FSkinnedAssetExtension::OnPropertyChanged(const FPropertyChangedEvent& PropertyChangedEvent)
{
	return false;
}

void FSkinnedAssetExtension::ReregisterComponents()
{
}

#endif // WITH_EDITOR
