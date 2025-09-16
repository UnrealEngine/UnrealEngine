// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

#define UE_API METAHUMANCAPTURESOURCE_API

class FBaseCommandArgs
{
public:
	UE_API FBaseCommandArgs(const FString& InName);
	virtual ~FBaseCommandArgs() = default;

	UE_API const FString& GetCommandName() const;

private:

	FString CommandName;
};

#undef UE_API
