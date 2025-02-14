// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

class FMonoVideoDeviceTokenParser
{
public:

	static const FString SlateNameToken;
	static const FString TakeNumberToken;
	static const FString UserIDToken;
	static const FString AnyToken;

	FMonoVideoDeviceTokenParser(const FString& InFormat, const FString& InFormattedValue);

	bool Parse();

	FString GetSlateName() const;
	int32 GetTakeNumber() const;
	FString GetUserId() const;

private:

	using FComponentValueMap = TMap<FString, FString>;

	TOptional<FComponentValueMap> ParseWithDelimiter(FString::ElementType InDelimiter) const;
	TOptional<FComponentValueMap> ParseWithoutDelimiter() const;

	bool DetermineValues(FComponentValueMap InComponentValueMap);

	FString Format;
	FString FormattedValue;

	FString SlateName;
	int32 TakeNumber = INDEX_NONE;
	FString UserId;
};