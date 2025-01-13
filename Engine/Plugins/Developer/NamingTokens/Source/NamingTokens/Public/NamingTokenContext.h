// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "NamingTokenContext.generated.h"

/**
 * Context which gets passed to naming tokens during token evaluation.
 */
UCLASS(Blueprintable)
class NAMINGTOKENS_API UNamingTokenContext : public UObject
{
	GENERATED_BODY()

public:
	/** The current date time. */
	UPROPERTY(BlueprintReadOnly, Category = "NamingTokens")
	FDateTime CurrentDateTime;
};