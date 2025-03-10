// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UBlueprint;
struct FNamingTokenData;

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

	/** Formats a token key into {key}. */
	FString CreateFormattedToken(const FNamingTokenData& InToken);

	/** Extract all token keys from a string. */
	TArray<FString> GetTokenKeysFromString(const FString& InTokenString);

	/**
	 * Return the namespace from a token key, or an empty string.
	 * @param InTokenKey The token key shouldn't have any additional formatting beyond the namespace, eg "namespace.token"
	 * @return The namespace, or an empty string.
	 */
	FString GetNamespaceFromTokenKey(const FString& InTokenKey);
	
	/**
	 * Remove the namespace from the given token key.
	 * @param InTokenKey The token key shouldn't have any additional formatting beyond the namespace, eg "namespace.token"
	 * @return The token key without the namespace, or the InTokenKey if there was no namespace.
	 */
	FString RemoveNamespaceFromTokenKey(const FString& InTokenKey);
}