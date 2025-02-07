// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verification/VerifyObjectValid.h"

#include "MetaHumanAssetReport.h"

#define LOCTEXT_NAMESPACE "VerifyObjectValid"

void UVerifyObjectValid::Verify_Implementation(UObject* ToVerify, UMetaHumanAssetReport* OutReport) const
{
	check(ToVerify);
	check(OutReport);

	FFormatNamedArguments Args;
	Args.Add(TEXT("AssetName"), FText::FromString(ToVerify->GetName()));
	FMetaHumanAssetReportItem Item;
	Item.ProjectItem = ToVerify;
	if (!ToVerify->IsAsset())
	{
		Item.Message = FText::Format(LOCTEXT("ObjectNotAnAsset", "The UObject {AssetName} is not an asset"), Args);
		OutReport->AddError(Item);
	}
	else
	{
		Item.Message = FText::Format(LOCTEXT("ObjectIsAnAsset", "Verifying the asset {AssetName}"), Args);
		OutReport->AddVerbose(Item);
	}
}

#undef LOCTEXT_NAMESPACE
