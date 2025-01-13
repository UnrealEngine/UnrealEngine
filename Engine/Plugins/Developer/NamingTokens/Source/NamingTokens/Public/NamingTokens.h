// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "NamingTokenData.h"

#include "NamingTokens.generated.h"

class UNamingTokenContext;

/**
 * Subclass to define naming tokens to use for a specific tool or project.
 */
UCLASS(Blueprintable, Abstract)
class NAMINGTOKENS_API UNamingTokens : public UObject
{
	GENERATED_BODY()

public:
	UNamingTokens();

	virtual void PostInitProperties() override;

	/** Create any default tokens. */
	void CreateDefaultTokens();

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	/** Evaluate the test token input. */
	void EvaluateTestToken();
#endif

protected:
	/** Define any default tokens. */
	virtual void OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens);

public:
	/** Evaluate a token string. */
	virtual FNamingTokenResultData EvaluateTokenString(const FString& InTokenString);

	/** Formats a token key into {key}. */
	FString CreateFormattedToken(const FNamingTokenData& InToken) const;

	/** Creates a friendly display string of all tokens. */
	FString GetFormattedTokensStringForDisplay() const;

	/** Retrieve the default tokens. */
	const TArray<FNamingTokenData>& GetDefaultTokens() const;
	
	/** Retrieve the naming token's namespace. */
	const FString& GetNamespace() const { return Namespace; }
	/** The name of the namespace property. */
	static FName GetNamespacePropertyName() { return GET_MEMBER_NAME_CHECKED(UNamingTokens, Namespace); }

#if WITH_EDITOR
public:
	static FName GetProcessTokenTemplateFunctionName() { return GET_FUNCTION_NAME_CHECKED(UNamingTokens, ProcessTokenTemplateFunction); } 
private:
	/** Template function for us to dynamically create subclass graphs from matching this signature. */
	UFUNCTION()
	FText ProcessTokenTemplateFunction(UNamingTokenContext* InContext) { return FText::GetEmpty(); }
#endif
	
protected:
	/** Create the context to use for token evaluation. */
	UFUNCTION(BlueprintNativeEvent, Category = "NamingTokens")
	UNamingTokenContext* CreateContext() const;
	virtual UNamingTokenContext* CreateContext_Implementation() const;

	/** Run pre-processing logic on the token string prior to evaluation. */
	virtual FString PreProcessTokenString(const FString& InTokenString) const;

	/** Remove any uses of our namespace from the string. */
	FString RemoveNamespaceFromTokenString(const FString& InTokenString) const;
	
	/** Process a token if is defined and return evaluated text. */
	bool TryProcessToken(const FNamingTokenData& InToken, UNamingTokenContext* InContext, FText& InOutFormattedText);
	
	/** Return a blueprint function for a token processor if it exists. */
	UFunction* FindBlueprintFunctionForToken(const FNamingTokenData& InTokenData) const;
	
private:
	/** The default tokens defined by this class. */
	TArray<FNamingTokenData> DefaultTokens;

protected:
	/** User defined tokens. */
	UPROPERTY(EditDefaultsOnly, Category = "NamingTokens", meta = (TitleProperty="TokenKey"))
	TArray<FNamingTokenData> CustomTokens;
	
	/** The namespace to identify this token. */
	UPROPERTY(EditDefaultsOnly, AssetRegistrySearchable, Category = "NamingTokens")
	FString Namespace;
	
	/** The class to use for the naming token context. */
	UPROPERTY(EditDefaultsOnly, Category = "NamingTokens", NoClear)
	TSoftClassPtr<UNamingTokenContext> NamingTokenContextClass;
	
#if WITH_EDITORONLY_DATA
	/** Enter a sample string using your tokens to output an evaluated result to TestTokenResult. */
	UPROPERTY(EditDefaultsOnly, Transient, Category = "NamingTokens")
	FText TestTokenInput;

	/** An evaluated text result of your token data. */
	UPROPERTY(VisibleDefaultsOnly, Transient, Category = "NamingTokens")
	FText TestTokenResult;
#endif
};


