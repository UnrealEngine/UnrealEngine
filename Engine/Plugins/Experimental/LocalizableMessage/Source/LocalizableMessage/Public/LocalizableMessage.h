// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/UniquePtr.h"

#include "LocalizableMessage.generated.h"

namespace UE::LocalizableMessageTextInterop
{
	/**
	 * Attempt to convert the given FText ID to a string that can be used as a FLocalizableMessage key.
	 * @return True if the conversion was possible, or false if it failed.
	 */
	LOCALIZABLEMESSAGE_API bool TextIdToMessageKey(const FTextId& TextId, FString& OutMessageKey);

	/**
	 * Attempt to convert the given FLocalizableMessage key into a FText ID.
	 * @return True if the conversion was possible, or false if it failed.
	 */
	LOCALIZABLEMESSAGE_API bool MessageKeyToTextId(const FString& MessageKey, FTextId& OutTextId);
}


USTRUCT()
struct LOCALIZABLEMESSAGE_API FLocalizableMessageParameterEntry
{
	GENERATED_BODY()

public:

	FLocalizableMessageParameterEntry();
	FLocalizableMessageParameterEntry(const FString& InKey, const FInstancedStruct& InValue);
	~FLocalizableMessageParameterEntry();

	bool operator==(const FLocalizableMessageParameterEntry& Other) const;
	bool operator!=(const FLocalizableMessageParameterEntry& Other) const
	{
		return !(*this == Other);
	}

	UPROPERTY()
	FString Key;

	UPROPERTY()
	FInstancedStruct Value;
};

USTRUCT(BlueprintType)
struct LOCALIZABLEMESSAGE_API FLocalizableMessage
{
	GENERATED_BODY();

	FLocalizableMessage();
	~FLocalizableMessage();
	bool operator==(const FLocalizableMessage& Other) const;

	void Reset()
	{
		Key.Reset();
		DefaultText.Reset();
		Substitutions.Reset();
	}

	bool operator!=(const FLocalizableMessage& Other) const
	{
		return !(*this == Other);
	}

	bool IsEmpty() const
	{
		return Key.IsEmpty() && DefaultText.IsEmpty();
	}

	UPROPERTY()
	FString Key;

	UPROPERTY()
	FString DefaultText;

	UPROPERTY()
	TArray<FLocalizableMessageParameterEntry> Substitutions;
};
