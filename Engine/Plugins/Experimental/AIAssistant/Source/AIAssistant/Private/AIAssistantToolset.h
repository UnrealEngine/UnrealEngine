// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"

#include "AIAssistantToolCall.h"
#include "AIAssistantToolsetHandler.h"

#include "AIAssistantToolset.generated.h"

namespace UE::AIAssistant
{
	class FToolsetHandlerTrampoline;
}

/**
 * Provide AI Assistant toolset handler implementation.
 *
 */
UCLASS(Blueprintable)
class AIASSISTANT_API UAIAssistantToolset: public UObject
{
	GENERATED_BODY()

public:

	static inline FString DEFAULT_TOOLSET_VERSION = FString("1.0");

	// Returns the JSON schema for the toolset
	UFUNCTION(BlueprintCallable, Category=AssistantToolset)
	FString GetJsonSchema() const;

	// Returns the name of the toolset
	UFUNCTION(BlueprintCallable, Category=AssistantToolset)
	FString GetName() const
	{
		return GetClass()->GetName();
	}

	// Returns the version of the toolset
	UFUNCTION(BlueprintCallable, Category=AssistantToolset)
	FString GetVersion() const
	{
		return ToolsetVersion;
	}

	// Returns the description of the toolset
	UFUNCTION(BlueprintCallable, Category=AssistantToolset)
	FString GetDescription() const
	{
		return GetClass()->GetToolTipText().ToString();
	}

	// Registers the toolset with the AI Assistant.
	UFUNCTION(BlueprintCallable, Category=AssistantToolset)
	void Register();

	// Unregisters the toolset from the AI Assistant.
	UFUNCTION(BlueprintCallable, Category=AssistantToolset)
	void Unregister();

	// Provides toolset version to the AI Assistant.
	// Override this in PostInitProperties.
	UPROPERTY(BlueprintReadOnly, Category=AssistantToolset)
	FString ToolsetVersion = DEFAULT_TOOLSET_VERSION;

	// Invoke a tool in this toolset by name.
	//
	// Expected to be called by the toolset registry ExecuteTool method, so
	// ToolName should be the unqualified function name.
	//
	// Returns JSON result in OutResult unless there was an error.
	//
	// Returns error message in OutError if there was error in invocation.
	UFUNCTION(BlueprintCallable, Category=AssistantToolset)
	void InvokeTool(const FString& ToolName, const FString& JsonInput, FString& OutResult, FString& OutError);

	// Return list of tool names in this toolset.
	UFUNCTION(BlueprintCallable, Category=AssistantToolset)
	TArray<FString> GetToolNames();

	// Overridden to automatically register toolset with AI Assistant subsystem.
	// Subclasses should also override the ToolsetVersion property here.
	virtual void PostInitProperties() override;
	// Overridden to automatically unregister toolset with AI Assistant subsystem.
	virtual void BeginDestroy() override;

private:

	// Handler that implements IToolsetHandler to register with the AI Assistant.
	TSharedPtr<UE::AIAssistant::FToolsetHandlerTrampoline> RegistryHandler;

	// Map of valid tool names to tool call objects.
	TMap<FString, TSharedPtr<UE::AIAssistant::FObjectFunctionToolCall>> Tools;

	// Whether the toolset has a valid set of tools.
	bool HasValidTools();

	// Generate schema from reflection data.
	TSharedPtr<FJsonObject> GenerateSchema() const;

	// Generate Tools list.
	void GenerateToolCallObjects();

	// Helper method to generate list of valid tools.
	TArray<TObjectPtr<UFunction>> GetValidToolMethodsList() const;
};

