// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Rendering/SkeletalMeshLODLoading.h"

#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/SkinnedAssetExtension.h"
#include "HAL/IConsoleManager.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Serialization/Archive.h"

namespace UE::SkeletalMeshRenderData
{

bool ShouldForceKeepCPUResources()
{
#if !WITH_EDITOR
	static const auto CVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.FreeSkeletalMeshBuffers"));
	if (CVar)
	{
		return !CVar->GetValueOnAnyThread();
	}
#endif
	return true;
}

bool NeedsCPUAccess(const USkinnedAsset& Owner, int32 LODIndex)
{
	return ShouldForceKeepCPUResources() || Owner.NeedCPUData(LODIndex);
}

FSkeletalMeshLODSerializeParams GetLODLoadParams(const USkinnedAsset& Owner, int32 LODIndex, bool bNeedsCPUAccess, TOptional<bool> bDerivedDataHasWireframe)
{
	FSkeletalMeshLODSerializeParams Params;
	Params.OwnerName = Owner.GetFName();
	Params.bHasVertexColors = Owner.GetHasVertexColors();
	Params.bNeedsCPUAccess = bNeedsCPUAccess;
	if (const FSkeletalMeshLODInfo* LODInfo = Owner.GetLODInfo(LODIndex))
	{
		Params.MorphTargetPositionErrorTolerance = LODInfo->MorphTargetPositionErrorTolerance;
	}
#if WITH_EDITOR
	Params.Sections.bDerivedDataHasWireframe = bDerivedDataHasWireframe;
#endif
	return Params;
}

void LoadStreamedLOD(FSkeletalMeshLODRenderData& LODRenderData, FArchive& Ar, USkinnedAsset& Owner, int32 LODIndex, bool bNeedsCPUAccess, TOptional<bool> bDerivedDataHasWireframe)
{
	check(Ar.IsLoading());
	LODRenderData.SerializeStreamedData(Ar, GetLODLoadParams(Owner, LODIndex, bNeedsCPUAccess, bDerivedDataHasWireframe),
		[&Owner, LODIndex](FSkinWeightProfilesData& SkinWeightProfilesData)
		{
			Owner.GetPartial<FSkinnedAssetExtension>().ApplyDefaultSkinWeightProfile(LODIndex, SkinWeightProfilesData);
		});
}

} // namespace UE::SkeletalMeshRenderData
