// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UBlueprint;

namespace UE::NamingTokens::Utils::Private
{
	/** Return the signature function all blueprint token processing should use. */
	UFunction* GetProcessTokenFunctionSignature();

	/** Validate that a token function can be used for token processing. */
	bool ValidateTokenFunction(const UFunction* InFunction);

	/** Create the default function token name to use, before unique naming adjustments. */
	FString CreateBaseTokenFunctionName(const FString& InTokenKey);

	/** Creates a new k2 graph in a blueprint for a given token key. */
	FName CreateNewTokenGraph(UBlueprint* InBlueprint, const FString& InTokenKey);
}