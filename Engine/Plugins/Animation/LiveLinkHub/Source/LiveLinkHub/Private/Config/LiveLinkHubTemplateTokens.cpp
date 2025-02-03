// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkHubTemplateTokens.h"

#include "Session/LiveLinkHubSessionManager.h"

#define LOCTEXT_NAMESPACE "LiveLinkHubNamingTokens"

ULiveLinkHubNamingTokens::ULiveLinkHubNamingTokens()
{
	Namespace = TEXT("llh");
}

void ULiveLinkHubNamingTokens::OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens)
{
	Super::OnCreateDefaultTokens(Tokens);

	Tokens.Add({
		TEXT("session"),
		LOCTEXT("SessionName", "Session Name"),
		FNamingTokenData::FTokenProcessorDelegateNative::CreateLambda([this]() {
			return FText::FromString(FString::Printf(TEXT("%s"), *SessionName));
		})
	});
}

void ULiveLinkHubNamingTokens::OnPreEvaluate_Implementation(const FNamingTokensEvaluationData& InEvaluationData)
{
	Super::OnPreEvaluate_Implementation(InEvaluationData);
	if (const TSharedPtr<ILiveLinkHubSessionManager> SessionManager = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetLiveLinkHub()->GetSessionManager())
	{
		SessionName = FPaths::GetBaseFilename(SessionManager->GetLastConfigPath());
	}
}

void ULiveLinkHubNamingTokens::OnPostEvaluate_Implementation()
{
	Super::OnPostEvaluate_Implementation();
	SessionName.Empty();
}

#undef LOCTEXT_NAMESPACE
