// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IModelContextProtocolTool.h"
#include "Templates/ValueOrError.h"

namespace UE::ModelContextProtocol::DeferredToolLoader
{
	inline constexpr TCHAR ListToolsetsName[] = TEXT("list_toolsets");
	inline constexpr TCHAR DescribeToolsetName[] = TEXT("describe_toolset");
	inline constexpr TCHAR LoadToolsetName[] = TEXT("load_toolset");
}

/** Callback: returns a text listing of all available toolsets (name + description). */
using FListToolsetsDelegate = TFunction<FString()>;

/** Callback: returns the full JSON schema for a named toolset, or an error string. */
using FDescribeToolsetDelegate = TFunction<TValueOrError<FString, FString>(const FString& ToolsetName)>;

/** Callback: loads a toolset by name, registering its tools as native MCP tools. Returns true on success. */
using FLoadToolsetDelegate = TFunction<bool(const FString& ToolsetName, FString& OutResultText)>;

/**
 * Lists all available toolsets with their names and descriptions.
 * Use this to discover what toolsets are available before loading them.
 */
struct FListToolsetsTool : IModelContextProtocolTool
{
	explicit FListToolsetsTool(FListToolsetsDelegate InDelegate);

	virtual FString GetName() const override { return UE::ModelContextProtocol::DeferredToolLoader::ListToolsetsName; }
	virtual FString GetDescription() const override { return TEXT("List all available toolsets with names and descriptions."); }
	virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override;
	virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override;

private:
	FListToolsetsDelegate ListDelegate;
};

/**
 * Returns detailed information about a specific toolset including all tool names,
 * descriptions, and input schemas. Use this to inspect a toolset before loading it.
 */
struct FDescribeToolsetTool : IModelContextProtocolTool
{
	explicit FDescribeToolsetTool(FDescribeToolsetDelegate InDelegate);

	virtual FString GetName() const override { return UE::ModelContextProtocol::DeferredToolLoader::DescribeToolsetName; }
	virtual FString GetDescription() const override
	{
		return TEXT("Get detailed information about a toolset including all "
			"tool names, descriptions, and input schemas.");
	}
	virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override;
	virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override;

private:
	FDescribeToolsetDelegate DescribeDelegate;
};

/**
 * Loads a toolset by name, registering its individual tools as native MCP tools.
 * After loading, the tools become available starting from the next client turn
 * (not in the same response as the load call).
 * Use list_toolsets to discover available toolsets.
 */
struct FLoadToolsetTool : IModelContextProtocolTool
{
	explicit FLoadToolsetTool(FLoadToolsetDelegate InDelegate);

	virtual FString GetName() const override { return UE::ModelContextProtocol::DeferredToolLoader::LoadToolsetName; }
	virtual FString GetDescription() const override
	{
		return TEXT("Load a toolset to register its tools as native MCP tools. "
			"Use list_toolsets to discover available toolsets. "
			"IMPORTANT: loaded tools are available starting from the next turn, "
			"not in the same response as this call. Do not attempt to use them "
			"in the same turn. The tool names follow the client's MCP naming "
			"convention, not the names shown in this result.");
	}
	virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override;
	virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override;

private:
	FLoadToolsetDelegate LoadDelegate;
};
