// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

namespace UE::IoStore
{

struct FAvailableEndPoints
{
	bool HasCurrent() const
	{
		return Current != INDEX_NONE;
	}

	const FString& GetCurrent() const
	{
		if (HasCurrent())
		{
			return Urls[Current];
		}
		else
		{
			static FString EmptyString(TEXT("Disconnected"));
			return EmptyString;
		}
	}

	int32 Current = INDEX_NONE;
	TArray<FString> Urls;
};

} // namespace UE::IoStore
