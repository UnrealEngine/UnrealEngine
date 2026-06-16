// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CoreMiscDefines.h"
UE_DEPRECATED_HEADER(5.7, "Apex clothing is no longer supported, remove this file from your header inclusions.")


class USkeletalMesh;

namespace ApexClothingUtils
{
	UE_DEPRECATED(5.7, "Apex clothing is no longer supported, this implementation will be removed.")
	UNREALED_API void RemoveAssetFromSkeletalMesh(USkeletalMesh* SkelMesh, uint32 AssetIndex, bool bReleaseAsset = true, bool bRecreateSkelMeshComponent = false);
}
