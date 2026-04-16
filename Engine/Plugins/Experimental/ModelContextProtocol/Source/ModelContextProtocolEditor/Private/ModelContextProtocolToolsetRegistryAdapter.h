// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IModelContextProtocolTool.h"

namespace UE::ToolsetRegistry { struct FToolDescriptor; }

/**
 * Adapts a ToolsetRegistry tool to the IModelContextProtocolTool interface.
 * Created by the Editor module to bridge ToolsetRegistry tools into the MCP server.
 */
struct FToolsetRegistryToolAdapter : IModelContextProtocolTool
{
	FToolsetRegistryToolAdapter(const FString& InToolName, const FString& InDescription, TSharedPtr<FJsonObject> InInputSchema);

	virtual FString GetName() const override { return ToolName; }
	virtual FString GetDescription() const override { return Description; }
	virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override { return InputSchema; }
	virtual void RunAsync(const FModelContextProtocolToolRequestId& RequestId, const TSharedPtr<FJsonObject>& Params, const FResultCallback& OnComplete) override;

private:
	FString ToolName;
	FString Description;
	TSharedPtr<FJsonObject> InputSchema;
};

/**
 * Registers and manages ToolsetRegistry tool adapters with the MCP module.
 * Supports eager mode (all tools registered upfront) and deferred mode
 * (list_toolsets, describe_toolset, and load_toolset registered for
 * on-demand discovery and loading).
 */
struct FToolsetRegistryToolAdapterManager
{
	~FToolsetRegistryToolAdapterManager()
	{
		DeregisterTools(false);
	}

	/**
	 * Enumerates ToolsetRegistry tools and registers them with the MCP module.
	 * In eager mode, registers all tool adapters directly. In deferred mode,
	 * registers list_toolsets, describe_toolset, and load_toolset for
	 * on-demand discovery and loading.
	 */
	void RegisterTools();

	/** Removes all previously registered adapter tools. Optionally broadcasts tools/list_changed. */
	void DeregisterTools(bool bBroadcast = true);

	/**
	 * Load a specific toolset on demand (deferred mode).
	 * If the toolset is not yet loaded, registers its individual tool adapters
	 * and broadcasts tools/list_changed. If already loaded, returns true immediately.
	 * @param ToolsetName The toolset to load.
	 * @param OutResultText Output message describing what was loaded or error details.
	 * @return true if the toolset was loaded successfully or was already loaded.
	 *         False if not found or contains no tools.
	 */
	bool RegisterToolset(const FString& ToolsetName, FString& OutResultText);

private:
	/** Register all tools from a toolset's JSON schema string. Returns the number of tools registered. */
	int32 RegisterToolsFromSchema(const FString& ToolsetSchemaJson);

	/** Returns a compact text listing of all toolsets (name + description). */
	FString GetToolsetCatalogText() const;

	/** Returns the full JSON schema for a named toolset, or an error. */
	TValueOrError<FString, FString> GetToolsetSchemaText(const FString& ToolsetName) const;

	TArray<TSharedRef<FToolsetRegistryToolAdapter>> RegisteredAdapters;
	TArray<TSharedRef<IModelContextProtocolTool>> DeferredTools;
	TSet<FString> LoadedToolsetNames;
};
