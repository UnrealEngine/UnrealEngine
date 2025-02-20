// Copyright Epic Games, Inc. All Rights Reserved.

#include "Settings/CaptureManagerTemplateTokens.h"

#define LOCTEXT_NAMESPACE "CaptureManagerNamingTokens"

TMap<FString, UE::CaptureManager::FArchiveToken> UCaptureManagerNamingTokens::ArchiveTokens = {
	{FString(UE::CaptureManager::GuidKey), {TEXT("guid"), LOCTEXT("ArchiveGuid", "Archive Unique Id")}},
	{FString(UE::CaptureManager::DeviceKey), {TEXT("device"), LOCTEXT("ArchiveDeviceId", "Archive Device User Id")}},
	{FString(UE::CaptureManager::SlateKey), {TEXT("slate"), LOCTEXT("ArchiveSlate", "Archive Slate")}},
	{FString(UE::CaptureManager::TakeKey), {TEXT("take"), LOCTEXT("ArchiveTake", "Archive Take")}}
};

UCaptureManagerNamingTokens::UCaptureManagerNamingTokens()
{
	Namespace = TEXT("cpman");
}

void UCaptureManagerNamingTokens::OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens)
{
	Super::OnCreateDefaultTokens(Tokens);

	for (const TPair<FString, UE::CaptureManager::FArchiveToken>& Token : ArchiveTokens)
	{
		Tokens.Add({
			Token.Value.Name,
			Token.Value.Description,
			FNamingTokenData::FTokenProcessorDelegateNative::CreateLambda([Token] {
					return FText::FromString(Token.Value.Name);
				})
			});
	}

}

void UCaptureManagerNamingTokens::OnPreEvaluate_Implementation(const FNamingTokensEvaluationData& InEvaluationData)
{
	Super::OnPreEvaluate_Implementation(InEvaluationData);
}

void UCaptureManagerNamingTokens::OnPostEvaluate_Implementation()
{
	Super::OnPostEvaluate_Implementation();
}

#undef LOCTEXT_NAMESPACE
