// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "Verification/VerifyMetaHumanOutfitClothing.h"

#include "MetaHumanAssetReport.h"
#include "Verification/MetaHumanCharacterVerification.h"
#include "Verification/VerifyMetaHumanSkeletalClothing.h"

#include "Misc/RuntimeErrors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerifyMetaHumanOutfitClothing)

#define LOCTEXT_NAMESPACE "VerifyMetaHumanOutfitClothing"

void UVerifyMetaHumanOutfitClothing::Verify_Implementation(const UObject* ToVerify, UMetaHumanAssetReport* Report, const FMetaHumanVerificationOptions& Options) const
{
	using namespace UE::MetaHuman;
	if (!ensureAsRuntimeWarning(ToVerify) || !ensureAsRuntimeWarning(Report))
	{
		return;
	}

	// Verify the structure of the OutfitAsset itself (need to defer implementation to another module due to dependencies)
	FMetaHumanCharacterVerification::Get().VerifyOutfitAsset(ToVerify, Report);

	if (Options.bVerifyPackagingRules)
	{
		VerifyWardrobeItemForMainAsset(ToVerify, Report,
			[ToVerify, Report](const UObject* WardrobeItem)
			{
				FMetaHumanCharacterVerification::Get().VerifyOutfitWardrobeItem(WardrobeItem, ToVerify, Report);
			});

		// Verify that all clothing assets in the package are compatible
		UVerifyMetaHumanSkeletalClothing::VerifyClothingCompatibleAssets(ToVerify, Report);
	}
}

#undef LOCTEXT_NAMESPACE
