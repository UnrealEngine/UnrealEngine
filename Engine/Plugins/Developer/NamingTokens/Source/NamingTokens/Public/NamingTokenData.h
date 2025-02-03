// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"

#include "NamingTokenData.generated.h"

/** Evaluated results from a template file string. */
USTRUCT(BlueprintType)
struct NAMINGTOKENS_API FNamingTokenResultData
{
	GENERATED_BODY()
	
	/** Original text without any modifications. */
	UPROPERTY(BlueprintReadOnly, Category = "NamingTokens")
	FText OriginalText;
	/** The full text with evaluated tokens. */
	UPROPERTY(BlueprintReadOnly, Category = "NamingTokens")
	FText EvaluatedText;
	/** The evaluated folder(s) without the first forward slash or filename. */
	UPROPERTY(BlueprintReadOnly, Category = "NamingTokens")
	FString FolderPath;
	/** The evaluated filename. */
	UPROPERTY(BlueprintReadOnly, Category = "NamingTokens")
	FString FileName;
};

USTRUCT(BlueprintType)
struct NAMINGTOKENS_API FNamingTokenData
{
	GENERATED_BODY()

public:
	FNamingTokenData() = default;

	DECLARE_DELEGATE_RetVal(FText, FTokenProcessorDelegateNative);
	FNamingTokenData(const FString& InTokenKey, const FText& InTokenDisplayName, const FTokenProcessorDelegateNative& InTokenProcessor)
	{
		DisplayName = InTokenDisplayName;
		TokenKey = InTokenKey;
		TokenProcessorNative = InTokenProcessor;
	}

	FNamingTokenData(const FString& InTokenKey, const FText& InTokenDisplayName,
		const FText& InTokenDescription, const FTokenProcessorDelegateNative& InTokenProcessor)
		: FNamingTokenData(InTokenKey, InTokenDisplayName, InTokenProcessor)
	{
		Description = InTokenDescription;
	}

	/** The key of the token to use. This is what the text must match in order to be evaluated. Brackets are automatically added and do not need to be included. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "NamingTokens")
	FString TokenKey;

	/** The friendly display name of the token. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "NamingTokens")
	FText DisplayName;

	/** A description of the token. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "NamingTokens")
	FText Description;

	/** The function to use to evaluate the token. Only needed for blueprint implementations. */
	UPROPERTY(EditAnywhere, Category = "NamingTokens", meta = (NoResetToDefault))
	FName FunctionName;

	/** The native delegate to execute to evaluate the function. If FunctionName is set then this is not used. */
	FTokenProcessorDelegateNative TokenProcessorNative;
};
