// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ISurveyTokenProvider.h"

/**
 * Default engine (UE editor) token provider. STUB: returns no token, so FSurveyManager never calls Polaris
 * from plain UE yet - the survey system initializes but stays a safe no-op.
 * TODO: Polaris currently only accepts EG1 user tokens; UE editor features sign in via EOS (EAS tokens).
 * Implement once Polaris supports EAS tokens (or a UE EG1 source is agreed).
 */
class FEngineSurveyTokenProvider : public ISurveyTokenProvider
{
public:
	virtual FString GetUserToken() const override { return FString(); }
	virtual FOnSurveyTokenReady& OnTokenReady() override { return TokenReadyDelegate; }

private:
	FOnSurveyTokenReady TokenReadyDelegate; // never broadcast until a real token source exists
};