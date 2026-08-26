// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Future.h"
#include "Containers/Map.h"
#include "Dom/JsonObject.h"
#include "Templates/SharedPointer.h"
#include "Templates/SubclassOf.h"
#include "Templates/ValueOrError.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "ToolsetRegistry/ToolCallAsyncResult.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"

#define UE_API TOOLSETREGISTRY_API

namespace UE::ToolsetRegistry
{
	class FObjectFunctionToolCall;

	// FToolset implementation driven by a baked FToolsetManifestEntry. The entry supplies
	// description, JSON schema, and per-param metadata; the wrapped UToolsetDefinition
	// subclass is resolved from Entry.ToolsetClass only to look up UFunctions for dispatch.
	class FFunctionLibraryToolset : public FToolset
	{
	public:

		UE_API explicit FFunctionLibraryToolset(FToolsetManifestEntry&& InEntry);

		//~ Begin FToolset API
		// Returns the name of the toolset
		virtual FString GetToolsetName() const override
		{
			return ToolsetName;
		}

		// Returns the version of the toolset
		UE_API virtual FString GetToolsetVersion() const override;
		//~End FToolset API

		// Returns the description of the toolset from the baked entry.
		virtual FString GetToolsetDescription() const override
		{
			return Entry.Description;
		}

		UE_API TArray<FString> GetToolNames() const;

		// Get qualified name for toolset class.
		static UE_API FString GetToolsetClassName(const UClass* InClass);

	protected:
		// Executes a tool with the given name and JSON input, returning a future with the JSON
		// output.
		UE_API virtual TFuture<TValueOrError<FString, FString>> ExecuteToolInternal(
			const FString& ToolName, const FString& JsonInput,
			FToolCancellationToken CancellationToken) override;

		// Returns the schema for the toolset, minus any tools the definition withholds.
		UE_API virtual FToolsetJsonSchema GetJsonSchemaInternal() const override;

		virtual const FToolsetManifestEntry* GetManifestEntry() const override
		{
			return &Entry;
		}

	private:
		// Baked metadata for this toolset. Drives description, schema, and per-tool atoms.
		FToolsetManifestEntry Entry;

		// Entry.JsonSchema parsed on first use. The baked entry is immutable, so this is parsed once
		// and shared by every reader.
		mutable FToolsetJsonSchema ParsedEntrySchema;

		// Resolved from Entry.ToolsetClass at construction. Pin'd via TWeakObjectPtr so we
		// notice when live-coding reloads the class out from under us.
		TWeakObjectPtr<UClass> ToolsetClass;

		// Cached toolset name to allow unregistering even when the wrapped toolset class is no longer
		// available.
		FString ToolsetName;

		// Map of valid tool names to tool call objects.
		TMap<FString, TSharedPtr<FObjectFunctionToolCall>> Tools;

		// Tools the wrapped definition currently withholds, unioned across every registered
		// permission provider. The answer depends on live host state, so it is asked for fresh
		// on every call rather than cached.
		UE_API TArray<FName> GetToolsToHide() const;

		// Build the Tools map from Entry.Tools, resolving each FName key to a UFunction* via
		// the toolset class.
		UE_API void GenerateToolCallObjects();
	};
}

#undef UE_API
