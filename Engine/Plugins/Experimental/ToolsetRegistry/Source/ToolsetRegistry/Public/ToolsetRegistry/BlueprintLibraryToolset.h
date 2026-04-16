// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Async/Future.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "ToolsetRegistry/Toolset.h"

#define UE_API TOOLSETREGISTRY_API

namespace UE::ToolsetRegistry
{
	class FObjectFunctionToolCall;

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

		// Returns the UClass that backs this toolset.
		virtual UClass* GetToolsetClass() const override { return ToolsetClass.Get(); }

		// Returns the description of the toolset from the class's metadata.
		virtual FString GetToolsetDescription() const override
		{
			const TStrongObjectPtr<UClass> Pinned = ToolsetClass.Pin();
			if (Pinned)
			{
				return Pinned->GetToolTipText().ToString();
			}
			return FString();
		}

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
