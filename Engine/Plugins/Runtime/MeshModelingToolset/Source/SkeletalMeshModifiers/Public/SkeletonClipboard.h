// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "UObject/NameTypes.h"
#include "Math/MathFwd.h"

#include "SkeletonClipboard.generated.h"

class USkeletonModifier;

/**
 * The functions below are helper functions that simplify usage of copying/pasting bones on a FReferenceSkeleton
 * using a USkeletonModifier.
 */

namespace SkeletonClipboard
{
	/**
	 * Copies InBonesToCopy data (name, parent, transform) into the clipboard. Also copies children of these bones.
	 * Hierarchy info & transforms are retrieved via the InModifier.
	 */
	SKELETALMESHMODIFIERS_API void CopyToClipboard(const USkeletonModifier& InModifier, const TArray<FName>& InBonesToCopy);

	/**
	 * Paste new bones from the clipboard InBonesToCopy data (name, parent, transform) into the InOutModifier.
	 * InDefaultParent is used as the default parent if a proper parent can't be retrieved from the clipboard data. 
	 */
	UE_DEPRECATED(5.8, "Instead use the overload that offers the bUsingGlobalTransforms argument")
	SKELETALMESHMODIFIERS_API TArray<FName> PasteFromClipboard(USkeletonModifier& InOutModifier, const FName& InDefaultParent);
	
	/**
	 * Paste new bones from the clipboard InBonesToCopy data (name, parent, transform) into the InOutModifier.
	 * InDefaultParent is used as the default parent if a proper parent can't be retrieved from the clipboard data. 
	 */
   SKELETALMESHMODIFIERS_API TArray<FName> PasteFromClipboard(USkeletonModifier& InOutModifier, const FName& InDefaultParent, const bool bUsingGlobalTransforms);
	
	/**
	 * Duplicates InBonesToCopy data (name, parent, transform) using the clipboard. Also duplicates children of these bones.
	 * Hierarchy info & transforms are retrieved via the InModifier.
	 */
	SKELETALMESHMODIFIERS_API TArray<FName> ClipboardDuplicate(USkeletonModifier& InOutModifier, const TArray<FName>& InBonesToDuplicate);
	
	/**
	 * Checks whether the clipboard data is valid. 
	 */
	SKELETALMESHMODIFIERS_API bool IsClipboardValid();
}

USTRUCT()
struct FBoneClipboardData
{
	GENERATED_USTRUCT_BODY()
	
	FBoneClipboardData() = default;
	
	// removing deprecation for default copy operator/constructor to avoid deprecation warnings
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FBoneClipboardData(const FBoneClipboardData&) = default;
	FBoneClipboardData(FBoneClipboardData&&) = default;
	FBoneClipboardData& operator=(const FBoneClipboardData&) = default;
	FBoneClipboardData& operator=(FBoneClipboardData&&) = default;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	UPROPERTY()
	FName BoneName = NAME_None;
	
	UPROPERTY()
	FName ParentBoneName = NAME_None;
	
	UE_DEPRECATED(5.8, "Instead refer to ParentBoneName")
	UPROPERTY()
	int32 ParentIndex_DEPRECATED = INDEX_NONE;
	
	UPROPERTY()
	FTransform Global = FTransform::Identity;
	
	UPROPERTY()
	FTransform Local = FTransform::Identity;
};

USTRUCT()
struct FHierarchyClipboardData
{
	GENERATED_USTRUCT_BODY()
	
	UPROPERTY()
	TArray<FBoneClipboardData> Bones;
};

