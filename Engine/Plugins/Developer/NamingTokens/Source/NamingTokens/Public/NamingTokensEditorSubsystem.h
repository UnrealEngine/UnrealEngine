// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"

#include "NamingTokenData.h"

#include "NamingTokensEditorSubsystem.generated.h"

class UNamingTokens;

USTRUCT(BlueprintType)
struct FNamingTokenFilterArgs
{
	GENERATED_BODY()
	
	/** Namespaces to include in the search. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=NamingTokens)
	TArray<FString> NamespacesToInclude;
	/** Include global namespaces. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=NamingTokens)
	bool bIncludeGlobal = true;
};

/**
 * An editor subsystem for registering global tokens and evaluating strings across the entire project.
 */
UCLASS()
class NAMINGTOKENS_API UNamingTokensEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Lookup naming tokens given a namespace.
	 * @return The found Naming Tokens object, or nullptr.
	 */
	UFUNCTION(BlueprintCallable, Category = "NamingTokens")
	UNamingTokens* GetNamingTokens(const FString& InNamespace) const;

	/** Parse and evaluate a token string. */
	UFUNCTION(BlueprintCallable, Category = "NamingTokens")
	FNamingTokenResultData EvaluateTokenString(const FString& InTokenString, FNamingTokenFilterArgs InFilter);

	/** Evaluate a token string for a specific token instance. */
	FNamingTokenResultData EvaluateTokenString(const FString& InTokenString, const UNamingTokens* InNamingTokens, bool bIncludeGlobal = true);

	/** Register tokens as a global namespace. */
	UFUNCTION(BlueprintCallable, Category = "NamingTokens")
	void RegisterGlobalNamespace(const FString& InNamespace);

	/** Remove tokens from a global namespace. */
	UFUNCTION(BlueprintCallable, Category = "NamingTokens")
	void UnregisterGlobalNamespace(const FString& InNamespace);
	
	/** Locate all reference naming token namespaces from a given string. */
	TSet<FString> GetNamingTokenNamespacesFromString(const FString& InTokenString, const FNamingTokenFilterArgs& InFilter = FNamingTokenFilterArgs()) const;
	
	/** Creates a friendly display string of all tokens. */
	FString GetFormattedTokensStringForDisplay(const FNamingTokenFilterArgs& InFilter) const;
	
private:
	/** Naming tokens currently loaded from assets. */
	UPROPERTY(Transient)
	mutable TMap<FString, TObjectPtr<UNamingTokens>> LoadedNamingTokens;

	/** Namespaces considered global (don't need to include namespace to access). */
	TSet<FString> GlobalNamespaces;
};
