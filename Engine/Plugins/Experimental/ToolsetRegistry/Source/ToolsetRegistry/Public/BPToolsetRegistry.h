// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Templates/SubclassOf.h"

#include "BPToolsetRegistry.generated.h"

// This is the common base class for Toolsets defined as UObjects.
// UFunctions that define tools in this class should be static functions.
UCLASS(BlueprintType, Abstract)
class TOOLSETREGISTRY_API UToolsetDefinition : public UObject
{
	GENERATED_BODY()
public:
};

// Blueprint-accessible wrapper to allow queries against the AI Toolset Registry.
UCLASS()
class TOOLSETREGISTRY_API UToolsetRegistry : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:

	// Register a Blueprint function library class as a toolset.
	UFUNCTION(BlueprintCallable, Category="ToolsetRegistry")
	static void RegisterToolsetClass(TSubclassOf<UToolsetDefinition> InToolsetClass);

	// Unregister a Blueprint function library class as a toolset.
	UFUNCTION(BlueprintCallable, Category="ToolsetRegistry")
	static void UnregisterToolsetClass(TSubclassOf<UToolsetDefinition> InToolsetClass);

 	// Return whether a toolset class is already registered.
	UFUNCTION(BlueprintPure, Category="ToolsetRegistry")
	static bool IsToolsetClassRegistered(TSubclassOf<UToolsetDefinition> InToolsetClass);

 	// Return whether a toolset is already registered by name.
	UFUNCTION(BlueprintPure, Category="ToolsetRegistry")
	static bool IsToolsetRegistered(const FString& InToolsetName);

	// Execute a registered tool given a toolset and tool name as if it was being executed by an AI assistant.
	// Meant for use while testing.
	UFUNCTION(BlueprintCallable, Category="ToolsetRegistry")
	static void ExecuteTool(
		const FString& ToolsetName, const FString& ToolName, const FString& JsonInput, FString& OutResult, FString& OutError);

	// Get toolset JSON schema for a toolset class.
	// Meant for use while testing.
	UFUNCTION(BlueprintPure, Category="ToolsetRegistry")
	static FString GetToolsetJsonSchema(TSubclassOf<UToolsetDefinition> InToolsetClass);
};
