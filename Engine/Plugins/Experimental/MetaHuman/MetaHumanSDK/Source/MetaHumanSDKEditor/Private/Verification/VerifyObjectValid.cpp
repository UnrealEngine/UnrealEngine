// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verification/VerifyObjectValid.h"

#include "Verification/MetaHumanVerificationReport.h"

#define LOCTEXT_NAMESPACE "MetaHumanVerification"

void UVerifyObjectValid::Verify_Implementation(UObject* ToVerify, UMetaHumanVerificationReport* OutReport) const
{
	check(ToVerify);
	check(OutReport);

	FFormatNamedArguments Args;
	Args.Add(TEXT("AssetName"), FText::FromString(ToVerify->GetName()));
	if (!ToVerify->IsAsset())
	{
		OutReport->AddError(FText::Format(LOCTEXT("ObjectNotAnAsset", "The UObject {AssetName} is not an asset"), Args));
	}
	OutReport->AddInfo(FText::Format(LOCTEXT("ObjectIsAnAsset", "The UObject {AssetName} seems to be an asset!"), Args));
}

#undef LOCTEXT_NAMESPACE
