// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkHubTemplateTokens.h"

#include "Session/LiveLinkHubSessionManager.h"

#define LOCTEXT_NAMESPACE "LiveLinkHubNamingTokens"

ULiveLinkHubNamingTokens::ULiveLinkHubNamingTokens()
{
	Namespace = TEXT("llh");
	NamingTokenContextClass = ULiveLinkHubNamingTokenContext::StaticClass();
}

void ULiveLinkHubNamingTokens::OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens)
{
	Super::OnCreateDefaultTokens(Tokens);

	Tokens.Add({
		LOCTEXT("SessionName", "Session Name"),
		TEXT("session"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context)
		{
			return FText::FromString(FString::Printf(TEXT("%s"), *CastChecked<ULiveLinkHubNamingTokenContext>(Context)->SessionName));
		})
	});
}

UNamingTokenContext* ULiveLinkHubNamingTokens::CreateContext_Implementation() const
{
	ULiveLinkHubNamingTokenContext* Context = CastChecked<ULiveLinkHubNamingTokenContext>(Super::CreateContext_Implementation());
	if (const TSharedPtr<ILiveLinkHubSessionManager> SessionManager = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetLiveLinkHub()->GetSessionManager())
	{
		Context->SessionName = FPaths::GetBaseFilename(SessionManager->GetLastConfigPath());
	}
	
	return Context;
}

#undef LOCTEXT_NAMESPACE