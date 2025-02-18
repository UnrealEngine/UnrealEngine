// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verification/VerifyMetaHumanGroom.h"

#include "MetaHumanAssetReport.h"

#include "GroomAsset.h"
#include "Misc/RuntimeErrors.h"

#define LOCTEXT_NAMESPACE "VerifyMetaHumanGroom"

void UVerifyMetaHumanGroom::Verify_Implementation(UObject* ToVerify, UMetaHumanAssetReport* Report, const FMetaHumansVerificationOptions& Options) const
{
	if (ensureAsRuntimeWarning(ToVerify) && ensureAsRuntimeWarning(Report))
	{
		FFormatNamedArguments Args;
		Args.Add(TEXT("AssetName"), FText::FromString(ToVerify->GetName()));
		UGroomAsset* GroomAsset = Cast<UGroomAsset>(ToVerify);

		FMetaHumanAssetReportItem Item;
		Item.ProjectItem = ToVerify;
		if (!GroomAsset)
		{
			Item.Message = FText::Format(LOCTEXT("ObjectNotAGroom", "The UObject {AssetName} is not a Groom"), Args);
			Report->AddError(Item);
			return;
		}

		if (!GroomAsset->IsValid())
		{
			Item.Message = FText::Format(LOCTEXT("GroomNotValid", "The UGroomAsset {AssetName} is not a valid Groom"), Args);
			Report->AddError(Item);
			return;
		}

		if (!GroomAsset->AreGroupsValid())
		{
			Item.Message = FText::Format(LOCTEXT("GroomGroupsNotValid", "The UGroomAsset {AssetName} does not have valid Groups"), Args);
			Report->AddError(Item);
		}

		for (const FHairGroupInfoWithVisibility& Info : GroomAsset->GetHairGroupsInfo())
		{
			Args.Add(TEXT("GroupName"), FText::FromName(Info.GroupName));
			if (Info.NumCurves > 4000000)
			{
				Item.Message = FText::Format(LOCTEXT("GroomRiggedSkeletalMeshNotValid", "The Group {GroupName} on UGroomAsset {AssetName} has more than 4 million curves"), Args);
				Report->AddError(Item);
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
