// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Dom/JsonObject.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Templates/SharedPointer.h"

#include "ToolsetRegistryToolsetHandler.h"


namespace UE::ToolsetRegistry
{
	class TOOLSETREGISTRY_API FObjectFunctionToolCall;

	// Wraps a Blueprint Function Library for use as a Toolset.
	class TOOLSETREGISTRY_API FToolsetLibraryWrapper : public IToolsetHandler
	{
	  public:
		FToolsetLibraryWrapper(UClass* LibraryClass) : ToolsetClass(LibraryClass)
		{
			GenerateToolCallObjects();
			ToolsetName = ToolsetClass.Pin() ? ToolsetClass->GetName() : FString();
		}

		// Executes a tool with the given name and JSON input, returning a future with the JSON
		// output.
		virtual TFuture<TValueOrError<FString, FString>> ExecuteTool(
			const FString& ToolName, const FString& JsonInput) override;

		// Returns the JSON schema for the toolset
		virtual FString GetToolsetJsonSchema() const override;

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
		void InvokeTool(const FString& ToolName, const FString& JsonInput, FString& OutResult, FString& OutError);

		TArray<FString> GetToolNames();

		// Whether the toolset has a valid set of tools.
		bool HasValidTools();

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
