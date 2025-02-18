// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verification/VerifyObjectValid.h"

#include "MetaHumanAssetReport.h"

#include "Misc/RuntimeErrors.h"

#define LOCTEXT_NAMESPACE "VerifyObjectValid"

void UVerifyObjectValid::Verify_Implementation(UObject* ToVerify, UMetaHumanAssetReport* Report, const FMetaHumansVerificationOptions& Options) const
{
	if (ensureAsRuntimeWarning(ToVerify) && ensureAsRuntimeWarning(Report))
	{
		FFormatNamedArguments Args;
		Args.Add(TEXT("AssetName"), FText::FromString(ToVerify->GetName()));
		FMetaHumanAssetReportItem Item;
		Item.ProjectItem = ToVerify;
		if (!ToVerify->IsAsset())
		{
			Item.Message = FText::Format(LOCTEXT("ObjectNotAnAsset", "The UObject {AssetName} is not an asset"), Args);
			Report->AddError(Item);
		}
		else
		{
			Item.Message = FText::Format(LOCTEXT("ObjectIsAnAsset", "Verifying the asset {AssetName}"), Args);
			Report->AddVerbose(Item);
		}
	}
}

#undef LOCTEXT_NAMESPACE
