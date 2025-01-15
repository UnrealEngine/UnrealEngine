// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NamingTokenContext.h"
#include "NamingTokens.h"

#include "LiveLinkHubTemplateTokens.generated.h"

UCLASS(NotBlueprintable)
class ULiveLinkHubNamingTokenContext final: public UNamingTokenContext
{
	GENERATED_BODY()

public:
	/** The name of the current Live Link Hub session. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "NamingTokens")
	FString SessionName;
};

UCLASS(NotBlueprintable)
class ULiveLinkHubNamingTokens final: public UNamingTokens
{
	GENERATED_BODY()

public:
	ULiveLinkHubNamingTokens();

protected:
	virtual void OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens) override;
	
	virtual UNamingTokenContext* CreateContext_Implementation() const override;
	
};
