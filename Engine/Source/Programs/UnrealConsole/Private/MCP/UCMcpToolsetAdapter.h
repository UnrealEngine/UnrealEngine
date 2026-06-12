// Copyright Epic Games, Inc. All Rights Reserved.

// In-tree copy of ModelContextProtocolEditor/Private/ModelContextProtocolToolsetRegistryAdapter.h.
// See .cpp for the GEditor->subsystem swap that makes this work in a headless Program target.

#pragma once

#include "IModelContextProtocolTool.h"

namespace UE::ToolsetRegistry { struct FToolDescriptor; }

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

struct FToolsetRegistryToolAdapterManager
{
	~FToolsetRegistryToolAdapterManager()
	{
		DeregisterTools(false);
	}

	void RegisterTools();
	void DeregisterTools(bool bBroadcast = true);

private:
	int32 RegisterToolsFromSchema(const FString& ToolsetSchemaJson);
	FString GetToolsetCatalogText() const;
	TValueOrError<FString, FString> GetToolsetSchemaText(const FString& ToolsetName) const;
	void DispatchToolCall(const FString& ToolsetName, const FString& ToolName, const TSharedPtr<FJsonObject>& Arguments, const FModelContextProtocolToolRequestId& RequestId, const IModelContextProtocolTool::FResultCallback& OnComplete) const;

	TArray<TSharedRef<FToolsetRegistryToolAdapter>> RegisteredAdapters;
	TArray<TSharedRef<IModelContextProtocolTool>> MetaTools;
};
