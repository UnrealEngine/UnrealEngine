// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IModelContextProtocolTool.h"
#include "ModelContextProtocolSession.h"
#include "Containers/Map.h"
#include "Templates/ValueOrError.h"

#include <atomic>

namespace UE::ModelContextProtocol
{
	inline constexpr TCHAR ListToolsetsName[] = TEXT("list_toolsets");
	inline constexpr TCHAR DescribeToolsetsName[] = TEXT("describe_toolsets");
	inline constexpr TCHAR CallToolName[] = TEXT("call_tool");
}

/** Callback: returns a text listing of all available toolsets (name + description). */
using FListToolsetsDelegate = TFunction<FString()>;

/** Callback: returns the full JSON schema for a named toolset, or an error string. */
using FDescribeToolsetDelegate = TFunction<TValueOrError<FString, FString>(const FString& ToolsetName)>;

/** Toolset dispatch stays with the adapter because these tools are not registered in the MCP module. */
using FResolveToolsetToolDelegate = TFunction<TSharedPtr<IModelContextProtocolTool>(const FString& ToolsetName, const FString& ToolName)>;

/**
 * Lists all available toolsets with their names and descriptions.
 * Use this to discover what toolsets are available before describing or calling their tools.
 */
struct FListToolsetsTool : IModelContextProtocolTool
{
	explicit FListToolsetsTool(FListToolsetsDelegate InDelegate);

	virtual FString GetName() const override { return UE::ModelContextProtocol::ListToolsetsName; }
	virtual FString GetDescription() const override { return TEXT("List all available toolsets with names and descriptions."); }
	virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override;
	virtual TSharedPtr<FJsonObject> GetAnnotations() const override;
	virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override;

private:
	FListToolsetsDelegate ListDelegate;
};

/**
 * Returns detailed information about one or more toolsets, including all tool names,
 * descriptions, and input schemas. Use this to inspect toolsets before calling their tools.
 */
struct FDescribeToolsetsTool : IModelContextProtocolTool
{
	explicit FDescribeToolsetsTool(FDescribeToolsetDelegate InDelegate);

	virtual FString GetName() const override { return UE::ModelContextProtocol::DescribeToolsetsName; }
	virtual FString GetDescription() const override
	{
		return TEXT("Get detailed information about one or more toolsets, including all tool names, descriptions, and input schemas. Returns {\"toolsets\": {name: schema}, \"errors\": {name: message}}.");
	}
	virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override;
	virtual TSharedPtr<FJsonObject> GetAnnotations() const override;
	virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override;

private:
	FDescribeToolsetDelegate DescribeDelegate;
};

/**
 * Calls a single tool by name without registering it as a native MCP tool.
 * Provide toolset_name to call a tool inside a toolset; omit it to call a top-level MCP tool.
 * Use list_toolsets and describe_toolsets to discover available tools and their input schemas.
 */
struct FCallTool : IModelContextProtocolTool
{
	explicit FCallTool(FResolveToolsetToolDelegate InDelegate);

	virtual FString GetName() const override { return UE::ModelContextProtocol::CallToolName; }
	virtual FString GetDescription() const override
	{
		return TEXT("Call a tool by name. Provide toolset_name to call a toolset tool, or omit it to call a top-level MCP tool. Use list_toolsets and describe_toolsets to discover available tools and their input schemas.");
	}
	virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override;
	virtual void RunAsync(const FModelContextProtocolToolRequestId& RequestId, const TSharedPtr<FJsonObject>& Params, const FResultCallback& OnComplete) override;
	virtual void RunAsync(const FModelContextProtocolToolRequestId& RequestId, const TSharedPtr<FJsonObject>& Params, UE::ModelContextProtocol::EProtocolVersion Version, const FResultCallback& OnComplete) override;
	virtual void CancelAsync(const FModelContextProtocolToolRequestId& RequestId) override;
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;

private:
	void DispatchToolAsync(const FModelContextProtocolToolRequestId& RequestId, const TSharedPtr<FJsonObject>& Params, TOptional<UE::ModelContextProtocol::EProtocolVersion> Version, const FResultCallback& OnComplete);

	FResolveToolsetToolDelegate ResolveToolsetTool;
	struct FActiveTool
	{
		explicit FActiveTool(const TSharedPtr<IModelContextProtocolTool>& InTool) : Tool(InTool) {}

		TSharedPtr<IModelContextProtocolTool> Tool;
		std::atomic<bool> CancellationAllowed{true};
	};
	TMap<FModelContextProtocolToolRequestId, TSharedRef<FActiveTool, ESPMode::ThreadSafe>> ActiveTools;
};
