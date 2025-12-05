// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Containers/UnrealString.h"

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
	FString GetToolsetJsonSchema() const;

	// Returns the name of the toolset
	UFUNCTION(BlueprintCallable, Category=AssistantToolset)
	FString GetToolsetName() const;

	// Returns the version of the toolset
	UFUNCTION(BlueprintCallable, Category=AssistantToolset)
	FString GetToolsetVersion() const;

	// Returns the description of the toolset
	UFUNCTION(BlueprintCallable, Category=AssistantToolset)
	FString GetToolsetDescription() const;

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

	// Provides toolset description to the AI Assistant.
	// Override this in PostInitProperties.
	UPROPERTY(BlueprintReadOnly, Category=AssistantToolset)
	FString ToolsetDescription;

	// Invoke a tool in this toolset.
	// Successful call puts JSON result in OutResult.
	// Puts error message in OutError if there was error in invocation.
	UFUNCTION(BlueprintCallable, Category=AssistantToolset)
	void InvokeTool(const FString& ToolName, const FString& JsonInput, FString& OutResult, FString& OutError);

	// Overridden to automatically register toolset with AI Assistant subsystem.
	// Subclasses should also override the ToolsetVersion, ToolsetDescription properties here.
	virtual void PostInitProperties() override;
	// Overridden to automatically unregister toolset with AI Assistant subsystem.
	virtual void BeginDestroy() override;

protected:
	// Return the value of a string property given the property's name.
	UFUNCTION()
	FString GetStringPropertyByName(const FName& PropName) const;

private:
	// Generate list of valid tool names.
	void RegisterToolNames();

	// Handler that implements IToolsetHandler to register with the AI Assistant.
	TSharedPtr<UE::AIAssistant::FToolsetHandlerTrampoline> RegistryHandler;

	// Array of valid tool names present in toolset schema.
	TArray<FString> RegisteredToolNames;
};

