// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/UToolsetRegistry.h"

#include "MockToolsetDefinition.generated.h"

/**
 * Mock UToolsetDefinition subclass for testing ToolsetRegistry integration with MCP.
 */
UCLASS()
class UMockToolsetDefinition : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/** Greets a person by name */
	UFUNCTION()
	static FString Greet(const FString& Name);

	/** Adds two numbers together */
	UFUNCTION()
	static int32 Add(int32 A, int32 B);
};
