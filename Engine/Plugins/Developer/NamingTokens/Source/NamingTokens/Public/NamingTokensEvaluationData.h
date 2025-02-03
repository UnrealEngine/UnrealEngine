// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/DateTime.h"

#include "NamingTokensEvaluationData.generated.h"

/**
 * Shared data across token evaluation.
 */
USTRUCT(BlueprintType)
struct FNamingTokensEvaluationData
{
	GENERATED_BODY()

public:
	FNamingTokensEvaluationData();
	
	/** The current date time. */
	UPROPERTY(BlueprintReadOnly, Category = "NamingTokens")
	FDateTime CurrentDateTime;
};