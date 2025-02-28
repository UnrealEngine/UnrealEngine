// Copyright Epic Games, Inc. All Rights Reserved.

#include "Settings/CaptureManagerTemplateTokens.h"

#define LOCTEXT_NAMESPACE "CaptureManagerNamingTokens"

TMap<FString, UE::CaptureManager::FArchiveToken> UCaptureManagerGeneralTokens::GeneralTokens = {
	{FString(UE::CaptureManager::IdKey), {TEXT("id"), LOCTEXT("ArchiveId", "Archive Unique Id")}},
	{FString(UE::CaptureManager::DeviceKey), {TEXT("device"), LOCTEXT("ArchiveDeviceId", "Archive Device User Id")}},
	{FString(UE::CaptureManager::SlateKey), {TEXT("slate"), LOCTEXT("ArchiveSlate", "Archive Slate")}},
	{FString(UE::CaptureManager::TakeKey), {TEXT("take"), LOCTEXT("ArchiveTake", "Archive Take")}}
};

UCaptureManagerGeneralTokens::UCaptureManagerGeneralTokens()
{
	Namespace = TEXT("cpman");
}

void UCaptureManagerGeneralTokens::OnCreateDefaultTokens(TArray<FNamingTokenData>& OutTokens)
{
	Super::OnCreateDefaultTokens(OutTokens);

	for (const TPair<FString, UE::CaptureManager::FArchiveToken>& Token : GeneralTokens)
	{
		OutTokens.Emplace(
			Token.Value.Name,
			Token.Value.Description,
			FNamingTokenData::FTokenProcessorDelegateNative::CreateLambda(
				[Name = Token.Value.Name] {
					return FText::FromString(Name);
				}
			)
		);
	}

}

void UCaptureManagerGeneralTokens::OnPreEvaluate_Implementation(const FNamingTokensEvaluationData& InEvaluationData)
{
	Super::OnPreEvaluate_Implementation(InEvaluationData);
}

void UCaptureManagerGeneralTokens::OnPostEvaluate_Implementation()
{
	Super::OnPostEvaluate_Implementation();
}

#undef LOCTEXT_NAMESPACE
