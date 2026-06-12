// Copyright Epic Games, Inc. All Rights Reserved.

// In-tree copy of ModelContextProtocolEditor/Private/ModelContextProtocolToolSearch.h (that module is editor-only).

#pragma once

#include "IModelContextProtocolTool.h"
#include "Templates/ValueOrError.h"

namespace UE::ModelContextProtocol
{
	inline constexpr TCHAR ListToolsetsName[] = TEXT("list_toolsets");
	inline constexpr TCHAR DescribeToolsetName[] = TEXT("describe_toolset");
	inline constexpr TCHAR CallToolName[] = TEXT("call_tool");
}

using FListToolsetsDelegate = TFunction<FString()>;
using FDescribeToolsetDelegate = TFunction<TValueOrError<FString, FString>(const FString& ToolsetName)>;
using FCallToolDelegate = TFunction<void(const FString& ToolsetName, const FString& ToolName, const TSharedPtr<FJsonObject>& Arguments, const FModelContextProtocolToolRequestId& RequestId, const IModelContextProtocolTool::FResultCallback& OnComplete)>;

struct FListToolsetsTool : IModelContextProtocolTool
{
	explicit FListToolsetsTool(FListToolsetsDelegate InDelegate);

	virtual FString GetName() const override { return UE::ModelContextProtocol::ListToolsetsName; }
	virtual FString GetDescription() const override { return TEXT("List all available toolsets with names and descriptions."); }
	virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override;
	virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override;

private:
	FListToolsetsDelegate ListDelegate;
};

struct FDescribeToolsetTool : IModelContextProtocolTool
{
	explicit FDescribeToolsetTool(FDescribeToolsetDelegate InDelegate);

	virtual FString GetName() const override { return UE::ModelContextProtocol::DescribeToolsetName; }
	virtual FString GetDescription() const override
	{
		return TEXT("Get detailed information about a toolset including all tool names, descriptions, and input schemas.");
	}
	virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override;
	virtual FModelContextProtocolToolResult Run(const TSharedPtr<FJsonObject>& Params) override;

private:
	FDescribeToolsetDelegate DescribeDelegate;
};

struct FCallTool : IModelContextProtocolTool
{
	explicit FCallTool(FCallToolDelegate InDelegate);

	virtual FString GetName() const override { return UE::ModelContextProtocol::CallToolName; }
	virtual FString GetDescription() const override
	{
		return TEXT("Call a tool by name. Provide toolset_name to call a toolset tool, or omit it to call a top-level MCP tool. Use list_toolsets and describe_toolset to discover available tools and their input schemas.");
	}
	virtual TSharedPtr<FJsonObject> GetInputJsonSchema() const override;
	virtual void RunAsync(const FModelContextProtocolToolRequestId& RequestId, const TSharedPtr<FJsonObject>& Params, const FResultCallback& OnComplete) override;

private:
	FCallToolDelegate CallDelegate;
};
