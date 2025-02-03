// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NamingTokens.h"

#include "LiveLinkHubTemplateTokens.generated.h"

UCLASS(NotBlueprintable)
class ULiveLinkHubNamingTokens final: public UNamingTokens
{
	GENERATED_BODY()

public:
	ULiveLinkHubNamingTokens();

protected:
	// ~Begin UNamingTokens
	virtual void OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens) override;
	virtual void OnPreEvaluate_Implementation(const FNamingTokensEvaluationData& InEvaluationData) override;
	virtual void OnPostEvaluate_Implementation() override;
	// ~End UNamingTokens
	
private:
	/** The current session. */
	FString SessionName;
};
