// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IModelContextProtocolTool.h"
#include "ModelContextProtocolToolResults.h"

namespace UE::ToolsetRegistry { struct FToolDescriptor; struct FToolsetJsonSchema; }

namespace UE::ModelContextProtocol::Private
{
	MODELCONTEXTPROTOCOL_API FModelContextProtocolToolResult MakeMcpResultFromToolsetJson(const FString& JsonString, const FString& ToolName, const TSharedPtr<FJsonObject>& OutputSchema);
}

/**
 * Adapts a ToolsetRegistry tool to the IModelContextProtocolTool interface.
 * Bridges ToolsetRegistry tools into the MCP server
 */
struct FToolsetRegistryToolAdapter : IModelContextProtocolTool
{
	FToolsetRegistryToolAdapter(const FString& InToolName, const FString& InDescription, TSharedPtr<FJsonObject> InInputSchema, TSharedPtr<FJsonObject> InOutputSchema = nullptr, TSharedPtr<FJsonObject> InAnnotations = nullptr);

	virtual FString GetName() const override { return ToolName; }
	virtual FString GetDescription() const override { return Description; }
	virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override { return InputSchema; }
	virtual TSharedPtr<FJsonObject> GetOutputJsonSchema() const override { return OutputSchema; }
	virtual TSharedPtr<FJsonObject> GetAnnotations() const override { return Annotations; }
	virtual void RunAsync(const FModelContextProtocolToolRequestId& RequestId, const TSharedPtr<FJsonObject>& Params, const FResultCallback& OnComplete) override;

private:
	FString ToolName;
	FString Description;
	TSharedPtr<FJsonObject> InputSchema;
	TSharedPtr<FJsonObject> OutputSchema;
	TSharedPtr<FJsonObject> Annotations;
};

/**
 * Registers and manages ToolsetRegistry tool adapters with the MCP module.
 * In eager mode (bEnableToolSearch = false), every toolset tool is registered as a native MCP tool at startup.
 * In tool-search mode (bEnableToolSearch = true), only list_toolsets, describe_toolset, and call_tool are registered; toolset tools are dispatched through call_tool without being registered.
 */
struct FToolsetRegistryToolAdapterManager
{
	void Initialize();

	void Shutdown();

	/**
	 * Enumerates ToolsetRegistry tools and registers them with the MCP module.
	 * In eager mode, registers all tool adapters directly. In tool-search mode, registers list_toolsets, describe_toolset, and call_tool for on-demand discovery and dispatch.
	 */
	void RegisterTools();

	/** Removes all previously registered adapter tools. Optionally broadcasts tools/list_changed. */
	void DeregisterTools(bool bBroadcast = true);

	/** True iff Initialize() successfully bound the OnToolsetRegistered subscription. If ToolsetRegistry
	 *  isn't loaded when Initialize runs, the subscription silently drops and every future toolset
	 *  registration becomes invisible to MCP -- callers rely on this to guard the load-order invariant. */
	bool IsToolsetRegistrySubscriptionBound() const { return OnToolsetRegisteredHandle.IsValid(); }

private:
	/** Parses a toolset schema, caches each tool's `outputSchema` keyed by qualified name, and (when `bRegisterAsAdapter`) creates + registers an `FToolsetRegistryToolAdapter` per tool. Returns the number of adapters registered. */
	int32 RegisterToolsFromSchema(const FString& ToolsetName, const UE::ToolsetRegistry::FToolsetJsonSchema& Schema, bool bRegisterAsAdapter);

	/** Returns a compact text listing of all toolsets (name + description). */
	FString GetToolsetCatalogText() const;

	/** Returns the full JSON schema for a named toolset, or an error. */
	TValueOrError<FString, FString> GetToolsetSchemaText(const FString& ToolsetName) const;

	/** Dispatches a tool call through ToolsetRegistry (when ToolsetName is non-empty) or through the MCP module's top-level tool table (otherwise). Result is delivered via OnComplete. */
	void DispatchToolCall(const FString& ToolsetName, const FString& ToolName, const TSharedPtr<FJsonObject>& Arguments, const FModelContextProtocolToolRequestId& RequestId, const IModelContextProtocolTool::FResultCallback& OnComplete) const;

	TArray<TSharedRef<FToolsetRegistryToolAdapter>> RegisteredAdapters;
	TArray<TSharedRef<IModelContextProtocolTool>> MetaTools;

	/** `outputSchema` cache keyed by qualified tool name. Drives `DispatchToolCall`'s media extraction in tool-search mode (where toolset tools aren't in the MCP module's table). */
	TMap<FString, TSharedPtr<FJsonObject>> CachedOutputSchemas;

	FDelegateHandle OnRefreshToolsHandle;
	FDelegateHandle OnToolsetRegisteredHandle;
	FDelegateHandle OnToolSearchEnabledChangedHandle;
};
