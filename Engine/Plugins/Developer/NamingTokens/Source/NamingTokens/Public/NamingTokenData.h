// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"

#include "NamingTokenData.generated.h"

class UNamingTokenContext;

/** Evaluated results from a template file string. */
USTRUCT(BlueprintType)
struct NAMINGTOKENS_API FNamingTokenResultData
{
	GENERATED_BODY()
	
	/** Original string without any modifications. */
	UPROPERTY(BlueprintReadWrite, Category = "NamingTokens")
	FString OriginalString;
	/** The full string with evaluated tokens. */
	UPROPERTY(BlueprintReadWrite, Category = "NamingTokens")
	FText EvaluatedText;
	/** The evaluated folder(s) without the first forward slash or filename. */
	UPROPERTY(BlueprintReadWrite, Category = "NamingTokens")
	FString FolderPath;
	/** The evaluated filename. */
	UPROPERTY(BlueprintReadWrite, Category = "NamingTokens")
	FString FileName;
};

DECLARE_DELEGATE_RetVal_OneParam(FText, FTokenProcessorDelegateNative, const TObjectPtr<UNamingTokenContext>&);

USTRUCT(BlueprintType)
struct NAMINGTOKENS_API FNamingTokenData
{
	GENERATED_BODY()

public:
	FNamingTokenData() = default;
	
	FNamingTokenData(const FText& InTokenDisplayName, const FString& InTokenKey, const FTokenProcessorDelegateNative& InTokenProcessor)
	{
		DisplayName = InTokenDisplayName;
		TokenKey = InTokenKey;
		TokenProcessorNative = InTokenProcessor;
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
