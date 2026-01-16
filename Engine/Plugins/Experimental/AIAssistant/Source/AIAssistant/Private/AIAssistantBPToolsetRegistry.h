// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "AIAssistantBPToolsetRegistry.generated.h"

// Blueprint-accessible wrapper to allow queries against the AI Assistant Toolset Registry.
UCLASS()
class AIASSISTANT_API UAIAssistantToolsetRegistry : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:

	// Register a Blueprint function library class as a toolset.
	UFUNCTION(BlueprintCallable, Category="ToolsetRegistry")
	static void RegisterToolsetClass(UClass* InToolsetClass);

	// Unregister a Blueprint function library class as a toolset.
	UFUNCTION(BlueprintCallable, Category="ToolsetRegistry")
	static void UnregisterToolsetClass(UClass* InToolsetClass);

 	// Return whether a toolset class is already registered.
	UFUNCTION(BlueprintPure, Category="ToolsetRegistry")
	static bool IsToolsetClassRegistered(UClass* InToolsetClass);

 	// Return whether a toolset is already registered by name.
	UFUNCTION(BlueprintPure, Category="ToolsetRegistry")
	static bool IsToolsetRegistered(const FString& InToolsetName);

	// Execute a registered tool given a toolset and tool name as if it was being executed by the Assistant.
	// Meant for use while testing.
	UFUNCTION(BlueprintCallable, Category="ToolsetRegistry")
	static void ExecuteTool(
		const FString& ToolsetName, const FString& ToolName, const FString& JsonInput, FString& OutResult, FString& OutError);

	// Get toolset JSON schema for a toolset class.
	// Meant for use while testing.
	UFUNCTION(BlueprintPure, Category="ToolsetRegistry")
	static FString GetToolsetJsonSchema(UClass* InToolsetClass);
};
