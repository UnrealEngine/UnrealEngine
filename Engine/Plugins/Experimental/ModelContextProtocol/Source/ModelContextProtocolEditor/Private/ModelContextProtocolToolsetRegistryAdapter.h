// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IModelContextProtocolTool.h"

namespace UE::ToolsetRegistry { struct FToolDescriptor; class FToolsetRegistry; }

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
 */
struct FToolsetRegistryToolAdapterManager
{
	/** Enumerates ToolsetRegistry tools and registers IModelContextProtocolTool adapters via AddTool(). */
	void RegisterTools();

	/** Removes all previously registered adapter tools. */
	void DeregisterTools();

private:
	TArray<TSharedRef<FToolsetRegistryToolAdapter>> RegisteredAdapters;
};
