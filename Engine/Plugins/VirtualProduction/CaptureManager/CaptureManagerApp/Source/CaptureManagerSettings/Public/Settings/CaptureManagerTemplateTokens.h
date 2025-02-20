// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NamingTokens.h"

#include "CaptureManagerTemplateTokens.generated.h"

namespace UE::CaptureManager
{

static constexpr FStringView GuidKey = TEXTVIEW("guid");
static constexpr FStringView DeviceKey = TEXTVIEW("device");
static constexpr FStringView SlateKey = TEXTVIEW("slate");
static constexpr FStringView TakeKey = TEXTVIEW("take");

struct FArchiveToken
{
	FString Name;
	FText Description;
};
}

UCLASS(NotBlueprintable)
class CAPTUREMANAGERSETTINGS_API UCaptureManagerNamingTokens final : public UNamingTokens
{
	GENERATED_BODY()

public:
	UCaptureManagerNamingTokens();

	static TMap<FString, UE::CaptureManager::FArchiveToken> ArchiveTokens;

protected:
	// ~Begin UNamingTokens
	virtual void OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens) override;
	virtual void OnPreEvaluate_Implementation(const FNamingTokensEvaluationData& InEvaluationData) override;
	virtual void OnPostEvaluate_Implementation() override;
	// ~End UNamingTokens
};
