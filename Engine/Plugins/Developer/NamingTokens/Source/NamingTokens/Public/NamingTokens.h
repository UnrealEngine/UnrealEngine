// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NamingTokenData.h"
#include "NamingTokensEvaluationData.h"

#include "NamingTokens.generated.h"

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
	/** Evaluate token text. Creates EvaluationData. */
	FNamingTokenResultData EvaluateTokenText(const FText& InTokenText);

	/** Evaluate token text for a given EvaluationData. */
	FNamingTokenResultData EvaluateTokenText(const FText& InTokenText, const FNamingTokensEvaluationData& InEvaluationData);
	
	/** Creates a friendly display string of all tokens. */
	FString GetFormattedTokensStringForDisplay() const;

	/** Retrieve the default tokens. */
	const TArray<FNamingTokenData>& GetDefaultTokens() const;
	
	/** Retrieve the custom tokens. */
	const TArray<FNamingTokenData>& GetCustomTokens() const;
	
	/** Retrieve all tokens. */
	TArray<FNamingTokenData> GetAllTokens() const;

	/** Retrieve the naming token's namespace. */
	const FString& GetNamespace() const { return Namespace; }
	/** The name of the namespace property. */
	static FName GetNamespacePropertyName() { return GET_MEMBER_NAME_CHECKED(UNamingTokens, Namespace); }

protected:
	/** Retrieve the current datetime. By default, this uses shared data so results are consistent across runs. */
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = "NamingTokens")
	FDateTime GetCurrentDateTime() const;
	virtual FDateTime GetCurrentDateTime_Implementation() const;
	
#if WITH_EDITOR
public:
	static FName GetProcessTokenTemplateFunctionName() { return GET_FUNCTION_NAME_CHECKED(UNamingTokens, ProcessTokenTemplateFunction); } 
private:
	/** Template function for us to dynamically create subclass graphs from matching this signature. */
	UFUNCTION()
	FText ProcessTokenTemplateFunction() { return FText::GetEmpty(); }
#endif

protected:
	/**
	 * Called prior to token evaluation.
	 * 
	 * @param InEvaluationData Shared information across namespaces.
	 */
	void PreEvaluate(const FNamingTokensEvaluationData& InEvaluationData);
	
	/**
	 * Called after all tokens have evaluated.
	 */
	void PostEvaluate();
	
	/**
	 * Called prior to evaluation. Allows consistent data to be set up for each token evaluation.
	 * 
	 * This is important if the data is temporally sensitive and could change between evaluating
	 * multiple tokens in a string, such as a high resolution timer.
	 * 
	 * @param InEvaluationData Contains generic shared data for this evaluation.
	 */
	UFUNCTION(BlueprintNativeEvent, Category = "NamingTokens")
	void OnPreEvaluate(const FNamingTokensEvaluationData& InEvaluationData);
	virtual void OnPreEvaluate_Implementation(const FNamingTokensEvaluationData& InEvaluationData);
	
	/** Called after evaluation. Used so any cleanup can occur. */
	UFUNCTION(BlueprintNativeEvent, Category = "NamingTokens")
	void OnPostEvaluate();
	virtual void OnPostEvaluate_Implementation();

private:
	/** Process a token if is defined and return evaluated text. */
	bool TryProcessToken(const FNamingTokenData& InToken, FText& InOutFormattedText);

	/** Formats a token key into {key}. */
	FString CreateFormattedToken(const FNamingTokenData& InToken) const;
	
	/** Return a blueprint function for a token processor if it exists. */
	UFunction* FindBlueprintFunctionForToken(const FNamingTokenData& InTokenData) const;

private:
	/** The default tokens defined by this class. */
	TArray<FNamingTokenData> DefaultTokens;

protected:
	/** User defined tokens. */
	UPROPERTY(EditDefaultsOnly, Category = "NamingTokens", meta = (TitleProperty="TokenKey"))
	TArray<FNamingTokenData> CustomTokens;

	/** Cached shared data for this evaluation. */
	UPROPERTY(BlueprintReadOnly, Category = "NamingTokens")
	FNamingTokensEvaluationData CurrentEvaluationData;
	
	/** The namespace to identify this token. */
	UPROPERTY(EditDefaultsOnly, AssetRegistrySearchable, Category = "NamingTokens")
	FString Namespace;
	
#if WITH_EDITORONLY_DATA
private:
	/** Enter a sample string using your tokens to output an evaluated result to TestTokenResult. */
	UPROPERTY(EditDefaultsOnly, Transient, Category = "NamingTokens")
	FText TestTokenInput;

	/** An evaluated text result of your token data. */
	UPROPERTY(VisibleDefaultsOnly, Transient, Category = "NamingTokens")
	FText TestTokenResult;
#endif

	friend class UNamingTokensFactory;
};
