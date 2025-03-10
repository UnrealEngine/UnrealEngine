// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "TakeRecorderNamingTokensWidgetData.generated.h"

class UNamingTokens;

USTRUCT()
struct FTakeRecorderNamingTokensFieldMapping
{
	GENERATED_BODY()

	/** Name of the property field. */
	UPROPERTY()
	FString FieldName;
	
	/** All undefined keys with this field. */
	UPROPERTY()
	TArray<FString> UndefinedKeys;
};

/**
 * Data container object for the Take Recorder widget. Kept as UObject to assist with transactions.
 */
UCLASS()
class UTakeRecorderNamingTokensWidgetData : public UObject
{
	GENERATED_BODY()
public:
	/** Guid to our managed tokens. */
	FGuid NamingTokensExternalGuid;
	
	/** Custom tokens entered in by the user, mapped to a user defined value. */
	UPROPERTY()
	TMap<FString, FText> UserDefinedTokens;

	/**
	 * User tokens that are currently visible. Kept as a separate property from UsedDefinedTokens we can persist user values
	 * between selected sources that have different token entries in their fields.
	 */
	UPROPERTY(Transient)
	TSet<FString> VisibleUserTokens;
	
	/** Ordered array of FieldName to undefined token keys. These are present if a token evaluation failed to identify them. */
	UPROPERTY(NonTransactional)
	TArray<FTakeRecorderNamingTokensFieldMapping> FieldToUndefinedKeys;

	/** Evaluated text to serve as an example. */
	UPROPERTY()
	FText EvaluatedTextValue;
	
	/** Pointer to our naming tokens object. */
	TWeakObjectPtr<UNamingTokens> TakeRecorderNamingTokens;

	/** Find or add an array given a field name. The array will be a list of token keys for this specific field. */
	TArray<FString>& FindOrAddTokenKeysForField(const FString& InFieldName);

	/** Checks if a token key is in our undefined list. */
	bool IsTokenKeyUndefined(const FString& InTokenKey) const;
};