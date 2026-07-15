// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/Function.h"
#include "Templates/SubclassOf.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ToolsetRegistry/ToolCallAsyncResultString.h"
#include "UObject/Object.h"

#include "UToolsetRegistry.generated.h"

#define UE_API TOOLSETREGISTRY_API

// Blueprint-accessible wrapper to allow queries against the AI Toolset Registry.
UCLASS(MinimalAPI)
class UToolsetRegistry : public UObject
{
	GENERATED_BODY()

public:
	UE_API UToolsetRegistry(const FObjectInitializer& ObjectInitializer);

	UE_API virtual int32 GetFunctionCallspace(UFunction* Function, FFrame* Stack) override;

	// Whether the toolset registry is available. Returns false when the ToolsetRegistry
	// module isn't loaded (e.g. very-early-boot or shutdown-late call sites).
	UFUNCTION(BlueprintCallable, Category="ToolsetRegistry")
	static UE_API bool IsAvailable();

	// Register a Blueprint function library class as a toolset.
	UFUNCTION(BlueprintCallable, Category="ToolsetRegistry")
	static UE_API void RegisterToolsetClass(TSubclassOf<UToolsetDefinition> InToolsetClass);

	// Signals that a plugin has finished its RegisterToolsetClass calls for this session.
	// In editor builds this bakes the plugin's toolset manifest to
	// /<PluginName>/Generated/ToolsetManifest so cooked builds can load it back through
	// RegisterToolsetClass's manifest-lookup path. In cooked builds this is a no-op (the
	// manifest is expected to already be present on disk from a prior editor bake or cook).
	// Call this once at the end of your plugin's StartupModule.
	UFUNCTION(BlueprintCallable, Category="ToolsetRegistry")
	static UE_API void FinalizeToolsetsForPlugin(FName PluginName);

	// Unregister a Blueprint function library class as a toolset.
	UFUNCTION(BlueprintCallable, Category="ToolsetRegistry")
	static UE_API void UnregisterToolsetClass(TSubclassOf<UToolsetDefinition> InToolsetClass);

 	// Return whether a toolset class is already registered.
	UFUNCTION(BlueprintPure, Category="ToolsetRegistry")
	static UE_API bool IsToolsetClassRegistered(TSubclassOf<UToolsetDefinition> InToolsetClass);

 	// Return whether a toolset is already registered by name.
	UFUNCTION(BlueprintPure, Category="ToolsetRegistry")
	static UE_API bool IsToolsetRegistered(const FString& InToolsetName);

	// Execute a registered tool given a toolset and tool name as if it was being executed by an 
	// AI assistant. If successful, the result's value is a JSON string containing the tool's
	// return value. If a failure occurs, the result will contain an error.
	UFUNCTION(BlueprintCallable, Category="ToolsetRegistry")
	static UE_API UToolCallAsyncResultString* ExecuteTool(
		const FString& ToolsetName, const FString& ToolName, const FString& JsonInput);

	// Get toolset JSON schema for a toolset class.
	// Meant for use while testing.
	UFUNCTION(BlueprintPure, Category="ToolsetRegistry")
	static UE_API FString GetToolsetJsonSchema(TSubclassOf<UToolsetDefinition> InToolsetClass);

	// Get JSON schemas for all registered toolsets.
	UFUNCTION(BlueprintPure, Category="ToolsetRegistry")
	static UE_API FString GetAllToolsetJsonSchemas();
};

namespace UE::ToolsetRegistry
{
	// Callback slot installed by ToolsetRegistryEditor's StartupModule so
	// UToolsetRegistry::FinalizeToolsetsForPlugin can hand off to the editor-side
	// manifest baker without the runtime module compile-time depending on the editor
	// module. Cooked builds never install a callback; FinalizeToolsetsForPlugin becomes
	// a no-op there.
	TOOLSETREGISTRY_API void SetFinalizeToolsetsForPluginCallback(TFunction<void(FName)> Callback);
}

#undef UE_API
