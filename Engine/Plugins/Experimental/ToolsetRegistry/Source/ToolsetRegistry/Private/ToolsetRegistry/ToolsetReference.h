// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "UObject/ObjectMacros.h"

#include "ToolsetReference.generated.h"

/// Represents a reference to a UObject or UClass.
USTRUCT(BlueprintType)
struct FToolsetReference
{
	GENERATED_BODY()
public:
	/// The reference stored as a soft path string.
	UPROPERTY(BlueprintReadWrite, Category = "Toolset")
	FString RefPath;
};
