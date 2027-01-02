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
