// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NamingTokens.h"

#include "TakeRecorderNamingTokens.generated.h"

class UTakeMetaData;

/**
 * Naming Tokens for Take Recorder.
 */
UCLASS(NotBlueprintable)
class UTakeRecorderNamingTokens final: public UNamingTokens
{
	GENERATED_BODY()

public:
	UTakeRecorderNamingTokens();
	virtual ~UTakeRecorderNamingTokens() override;

protected:
	// ~Begin UNamingTokens
	virtual void OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens) override;
	virtual void OnPreEvaluate_Implementation(const FNamingTokensEvaluationData& InEvaluationData) override;
	virtual void OnPostEvaluate_Implementation() override;
	virtual FDateTime GetCurrentDateTime_Implementation() const override;
	// ~End UNamingTokens
	
private:
	/** Cached metadata for this run. */
	UPROPERTY(Transient)
	TObjectPtr<UTakeMetaData> TakeMetaData;
};
