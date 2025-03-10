// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkHubTemplateTokens.h"

#include "ILiveLinkHubModule.h"
#include "Session/LiveLinkHubSessionManager.h"

#define LOCTEXT_NAMESPACE "LiveLinkHubNamingTokens"

ULiveLinkHubNamingTokens::ULiveLinkHubNamingTokens()
{
	Namespace = ILiveLinkHubModule::GetLiveLinkHubNamingTokensNamespace();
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
	if (const FLiveLinkHubModule* LiveLinkHubModule = FModuleManager::Get().GetModulePtr<FLiveLinkHubModule>("LiveLinkHub"))
	{
		if (const TSharedPtr<FLiveLinkHub> LiveLinkHub = LiveLinkHubModule->GetLiveLinkHub())
		{
			if (const TSharedPtr<ILiveLinkHubSessionManager> SessionManager = LiveLinkHub->GetSessionManager())
			{
				SessionName = FPaths::GetBaseFilename(SessionManager->GetLastConfigPath());
			}
		}
	}
}

void ULiveLinkHubNamingTokens::OnPostEvaluate_Implementation()
{
	Super::OnPostEvaluate_Implementation();
	SessionName.Empty();
}

#undef LOCTEXT_NAMESPACE
