// Copyright Epic Games, Inc. All Rights Reserved.

#include "Nanite/NaniteEngineUtilities.h"

#include "Engine/SkeletalMesh.h"

namespace Nanite
{

#if WITH_EDITORONLY_DATA

bool IsFallbackPotentiallyReduced(USkeletalMesh* SkeletalMesh)
{
	const bool bIsNaniteEnabled = SkeletalMesh->IsNaniteEnabled();
	const bool bHasClothing = SkeletalMesh->GetMeshClothingAssets().Num() > 0;
	const bool bHasMorphTargets = SkeletalMesh->GetMorphTargets().Num() > 0;
	const bool bIsAssembly = SkeletalMesh->IsNaniteAssembly();

	const bool bFallbackAllowed = bIsAssembly || (!bHasClothing && !bHasMorphTargets);
	return bIsNaniteEnabled && bFallbackAllowed && SkeletalMesh->NaniteSettings.IsFallbackPotentiallyReduced();
}

#endif

}

