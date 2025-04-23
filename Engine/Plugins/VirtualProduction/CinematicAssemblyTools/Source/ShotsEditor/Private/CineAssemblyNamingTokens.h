// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NamingTokens.h"
#include "CineAssembly.h"

#include "CineAssemblyNamingTokens.generated.h"

/** Context object that lets callers supply an assembly asset when evaluating tokens */
UCLASS()
class UCineAssemblyNamingTokensContext : public UObject
{
	GENERATED_BODY()

public:
	/** The sssembly asset to use when evaluating tokens */
	TWeakObjectPtr<UCineAssembly> Assembly;
};

/* Naming Tokens related to Cinematic Assemblies */
UCLASS(NotBlueprintable)
class UCineAssemblyNamingTokens : public UNamingTokens
{
	GENERATED_BODY()

protected:
	// ~Begin UNamingTokens
	virtual void OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens) override;
	virtual void OnPreEvaluate_Implementation(const FNamingTokensEvaluationData& InEvaluationData) override;
	virtual void OnPostEvaluate_Implementation() override;
	// ~End UNamingTokens

public:

	UCineAssemblyNamingTokens();

	static FString TokenNamespace;

	/** Adds a metadata token with the same name as the input key which will return the result of value of that metadata if found in the Cine Assembly */
	void AddMetadataToken(const FString& InTokenKey);

	/** Sets a default assembly asset to use (useful when there is only ever one assembly needed in a given context to skip passing a context) */
	void SetDefaultCineAssembly(UCineAssembly* InAssembly);

private:
	/** Runs the input Token evaluation function, which takes a Cine Assembly as input and outputs FText */
	FText ExecuteTokenFunc(TFunction<FText(TWeakObjectPtr<UCineAssembly>)> TokenFunc);

private:
	/** The assembly asset to use when evaluating tokens if no context is provided */
	TWeakObjectPtr<UCineAssembly> DefaultAssembly;

	/** The current context to use when evaluating tokens */
	TObjectPtr<UCineAssemblyNamingTokensContext> Context;
};
