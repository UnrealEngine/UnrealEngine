// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkinnedAssetBuildFunctions.h"

#if WITH_EDITOR
#include "Serialization/Archive.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(SkinnedAssetBuildFunctions)

#if WITH_EDITOR

FSkinnedAssetBuildFunctions::~FSkinnedAssetBuildFunctions() = default;

FString FSkinnedAssetBuildFunctions::BuildDerivedDataKey(const ITargetPlatform* TargetPlatform, int32 DirectConversionOverride)
{
	UE_LOGF(LogSkinnedAsset, Error, "%ls has no derived data key: no partial of its class builds it.", *GetOwner().GetPathName());
	return FString();
}

bool FSkinnedAssetBuildFunctions::IsInitialBuildDone() const
{
	return false;
}

void FSkinnedAssetBuildFunctions::PrepareForAsyncCompilation()
{
}

void FSkinnedAssetBuildFunctions::CacheDerivedData(FSkinnedAssetCompilationContext& Context)
{
	UE_LOGF(LogSkinnedAsset, Error, "%ls gets no render data: no partial of its class builds it.", *GetOwner().GetPathName());
}

void FSkinnedAssetBuildFunctions::PrepareDerivedDataForActiveTargetPlatforms()
{
}

FSkeletalMeshRenderData* FSkinnedAssetBuildFunctions::GetPlatformRenderData(const ITargetPlatform* TargetPlatform, bool bIsSerializeSaving)
{
	UE_LOGF(LogSkinnedAsset, Error, "%ls has no render data for the platform: no partial of its class builds it.", *GetOwner().GetPathName());
	return nullptr;
}

void FSkinnedAssetBuildFunctions::CheckRenderDataInSync() const
{
}

void FSkinnedAssetBuildFunctions::SerializeImportedModel(FArchive& Ar)
{
	// The bytes after the model can't be found without reading it, and a saved asset without it couldn't be built again
	if (Ar.IsLoading() || Ar.IsSaving())
	{
		UE_LOGF(LogSkinnedAsset, Error, "%ls can't be loaded or saved with its editor data: no partial of its class has the imported model.", *GetOwner().GetPathName());
		Ar.SetError();
	}
}

void FSkinnedAssetBuildFunctions::SkipLegacySourceModel(FArchive& Ar)
{
	UE_LOGF(LogSkinnedAsset, Error, "%ls can't be loaded with its editor data: no partial of its class can read the source model.", *GetOwner().GetPathName());
	Ar.SetError();
}

void FSkinnedAssetBuildFunctions::InvalidateImportedModel()
{
}

void FSkinnedAssetBuildFunctions::SetNumReductionCaches(int32 NumLODs)
{
}

void FSkinnedAssetBuildFunctions::RemoveReductionCache(int32 LODIndex)
{
}

bool FSkinnedAssetBuildFunctions::StreamsLODsByDefault(const ITargetPlatform& TargetPlatform) const
{
	UE_LOGF(LogSkinnedAsset, Error, "%ls doesn't stream its LODs: no partial of its class reads the project's setting.", *GetOwner().GetPathName());
	return false;
}

bool FSkinnedAssetBuildFunctions::DiscardsOptionalLODsByDefault(const ITargetPlatform& TargetPlatform) const
{
	UE_LOGF(LogSkinnedAsset, Error, "%ls keeps its optional LODs: no partial of its class reads the project's setting.", *GetOwner().GetPathName());
	return false;
}

#endif // WITH_EDITOR
