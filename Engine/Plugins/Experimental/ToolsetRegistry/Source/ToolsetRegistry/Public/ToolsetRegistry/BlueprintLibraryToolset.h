// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Dom/JsonObject.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Templates/SharedPointer.h"

#include "ToolsetRegistry/Toolset.h"

#define UE_API TOOLSETREGISTRY_API

namespace UE::ToolsetRegistry
{
	class UE_API FObjectFunctionToolCall;

	// Wraps a Blueprint Function Library for use as a Toolset.
	class FBlueprintLibraryToolset : public FToolset
	{
	  public:
		UE_API FBlueprintLibraryToolset(UClass* LibraryClass);

		// Executes a tool with the given name and JSON input, returning a future with the JSON
		// output.
		UE_API virtual TFuture<TValueOrError<FString, FString>> ExecuteTool(
			const FString& ToolName, const FString& JsonInput) override;

		// Returns the JSON schema for the toolset
		UE_API virtual FString GetToolsetJsonSchema() const override;

		// Returns the name of the toolset
		virtual FString GetToolsetName() const override
		{
			return ToolsetName;
		}

		// Returns the version of the toolset
		virtual FString GetToolsetVersion() const override
		{
			// TODO: Investigate some way for toolset to provide a version string.
			return FString("1.0");
		}

		// Returns the description of the toolset from the class's metadata.
		FString GetToolsetDescription() const
		{
			return ToolsetClass.Pin() ? ToolsetClass->GetToolTipText().ToString() : FString();
		}

		// Invoke a tool in this toolset by name.
		//
		// Expected to be called by the toolset registry ExecuteTool method, so
		// ToolName should be the unqualified function name.
		//
		// Returns JSON result in OutResult unless there was an error.
		//
		// Returns error message in OutError if there was error in invocation.
		UE_API void InvokeTool(
			const FString& ToolName, const FString& JsonInput,
			FString& OutResult, FString& OutError);

		UE_API TArray<FString> GetToolNames();

		// Whether the toolset has a valid set of tools.
		UE_API bool HasValidTools();

		// Get qualified name for toolset class.
		UE_API static FString GetToolsetClassName(UClass* InClass);

	  private:

		// The wrapped toolset function library
		TWeakObjectPtr<UClass> ToolsetClass;

		// Cached toolset name to allow unregistering even when the wrapped toolset class is no longer
		// available.
		FString ToolsetName;

		// Map of valid tool names to tool call objects.
		TMap<FString, TSharedPtr<FObjectFunctionToolCall>> Tools;

		// Generate schema from reflection data.
		TSharedPtr<FJsonObject> GenerateSchema() const;

		// Generate Tools list.
		void GenerateToolCallObjects();

		// Helper method to generate list of valid tools.
		TArray<TObjectPtr<UFunction>> GetValidToolMethodsList() const;
	};
}

#undef UE_API
