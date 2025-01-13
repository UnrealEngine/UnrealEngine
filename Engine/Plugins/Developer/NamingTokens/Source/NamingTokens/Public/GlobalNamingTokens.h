// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NamingTokens.h"

#include "GlobalNamingTokens.generated.h"

class UNamingTokenContext;

/**
 * Default global tokens accessed project wide.
 */
UCLASS()
class NAMINGTOKENS_API UGlobalNamingTokens final : public UNamingTokens
{
	GENERATED_BODY()

public:
	UGlobalNamingTokens();

	static const FString& GetGlobalNamespace() { return GlobalNamespace; }
	
protected:
	/** Define any default tokens. */
	virtual void OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens) override;

private:
	/** The global namespace to register this naming token as. */
	static FString GlobalNamespace;
};


