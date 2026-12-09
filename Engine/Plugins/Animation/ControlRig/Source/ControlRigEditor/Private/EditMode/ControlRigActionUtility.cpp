// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditMode/ControlRigActionUtility.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Algo/Transform.h"
#include "ControlRig.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/TopLevelAssetPath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ControlRigActionUtility)

const FName UControlRigActionUtility::SupportedRigsTagName(TEXT("ControlRigSupportedRigs"));

UControlRigActionUtility::UControlRigActionUtility()
{
	// UControlRig covers every rig, including modular and FK rigs
	SupportedClasses = { UControlRig::StaticClass() };
}

void UControlRigActionUtility::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

	// Joined like UActorActionUtility's SupportedClasses tag; object paths contain no commas
	const FString SupportedRigsString = FString::JoinBy(SupportedRigs, TEXT(","), [](const FControlRigAssetSoftReference& InRig)
	{
		return InRig.ToSoftObjectPath().ToString();
	});
	Context.AddTag(FAssetRegistryTag(SupportedRigsTagName, SupportedRigsString, FAssetRegistryTag::TT_Hidden));
}

TArray<FSoftObjectPath> UControlRigActionUtility::GetSupportedRigPaths(const FTopLevelAssetPath& InUtilityClass)
{
	TArray<FSoftObjectPath> SupportedRigPaths;

	// An in-memory utility can be read directly
	if (const UClass* UtilityClass = FindObject<UClass>(InUtilityClass))
	{
		if (const UControlRigActionUtility* UtilityCDO = Cast<UControlRigActionUtility>(UtilityClass->GetDefaultObject()))
		{
			Algo::Transform(UtilityCDO->SupportedRigs, SupportedRigPaths, [](const FControlRigAssetSoftReference& InRig) { return InRig.ToSoftObjectPath(); });
		}
		return SupportedRigPaths;
	}

	// Matches FAssetActionUtilityPrototype::FindUtilityAssetData
	const FAssetData UtilityAssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(InUtilityClass), /*bIncludeOnlyOnDiskAssets*/true, /*bSkipARFilteredAssets*/false);

	FString SupportedRigsString;
	if (UtilityAssetData.IsValid() && UtilityAssetData.GetTagValue(SupportedRigsTagName, SupportedRigsString))
	{
		TArray<FString> RigPaths;
		SupportedRigsString.ParseIntoArray(RigPaths, TEXT(","));
		Algo::Transform(RigPaths, SupportedRigPaths, [](const FString& InRigPath) { return FSoftObjectPath(InRigPath); });
	}

	return SupportedRigPaths;
}
