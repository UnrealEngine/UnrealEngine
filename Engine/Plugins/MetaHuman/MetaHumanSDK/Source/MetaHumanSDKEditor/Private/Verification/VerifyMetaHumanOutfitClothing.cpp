// Copyright Epic Games, Inc. All Rights Reserved.


#include "Verification/VerifyMetaHumanOutfitClothing.h"

#include "Verification/MetaHumanCharacterVerification.h"
#include "Verification/VerifyMetaHumanSkeletalClothing.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Misc/Paths.h"
#include "Misc/RuntimeErrors.h"

void UVerifyMetaHumanOutfitClothing::Verify_Implementation(const UObject* ToVerify, UMetaHumanAssetReport* Report, const FMetaHumansVerificationOptions& Options) const
{
	if (!ensureAsRuntimeWarning(ToVerify) || !ensureAsRuntimeWarning(Report))
	{
		return;
	}

	FString RootFolder = FPaths::GetPath(ToVerify->GetPathName());

	TArray<FAssetData> TopLevelItems;
	IAssetRegistry::GetChecked().GetAssetsByPath(FName(RootFolder), TopLevelItems);

	for (const FAssetData& Item : TopLevelItems)
	{
		if (FPaths::GetBaseFilename(Item.PackageName.ToString()).StartsWith(TEXT("WI_")))
		{
			UE::MetaHuman::FMetaHumanCharacterVerification::Get().VerifyOutfitWardrobeItem(Item.GetAsset(), ToVerify, Report);
		}
	}

	// Verify the structure of the OutfitAsset itself (need to defer implementation to another module due to dependencies)
	UE::MetaHuman::FMetaHumanCharacterVerification::Get().VerifyOutfitAsset(ToVerify, Report);

	// Verify that all clothing assets in the package are compatible
	UVerifyMetaHumanSkeletalClothing::VerifyClothingCompatibleAssets(ToVerify, Report);
}
