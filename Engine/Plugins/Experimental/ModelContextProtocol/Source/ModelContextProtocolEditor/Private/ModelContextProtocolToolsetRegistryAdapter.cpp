// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolToolsetRegistryAdapter.h"

#include "IModelContextProtocolModule.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolDeferredToolLoader.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolToolResults.h"

#include "Editor.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"

namespace
{
	UE::ToolsetRegistry::FToolsetRegistry* GetToolsetRegistry()
	{
		UToolsetRegistrySubsystem* Subsystem = GEditor ?
			GEditor->GetEditorSubsystem<UToolsetRegistrySubsystem>() : nullptr;
		return Subsystem ? &Subsystem->ToolsetRegistry : nullptr;
	}
}

FToolsetRegistryToolAdapter::FToolsetRegistryToolAdapter(const FString& InToolName, const FString& InDescription, TSharedPtr<FJsonObject> InInputSchema)
	: ToolName(InToolName)
	, Description(InDescription)
	, InputSchema(MoveTemp(InInputSchema))
{
}

void FToolsetRegistryToolAdapter::RunAsync(const FModelContextProtocolToolRequestId& RequestId, const TSharedPtr<FJsonObject>& Params, const FResultCallback& OnComplete)
{
	UE::ToolsetRegistry::FToolsetRegistry* ToolsetRegistry = GetToolsetRegistry();
	if (!ToolsetRegistry)
	{
		OnComplete(UE::ModelContextProtocol::MakeErrorResult(TEXT("ToolsetRegistry not available")));
		return;
	}

	auto DescriptorResult = UE::ToolsetRegistry::FToolDescriptor::FromString(ToolName);
	if (!DescriptorResult.HasValue())
	{
		OnComplete(UE::ModelContextProtocol::MakeErrorResult(FString::Printf(TEXT("Invalid tool descriptor: %s"), *ToolName)));
		return;
	}

	FString ArgumentsJson;
	if (Params.IsValid())
	{
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&ArgumentsJson);
		FJsonSerializer::Serialize(Params.ToSharedRef(), Writer);
	}
	else
	{
		ArgumentsJson = TEXT("{}");
	}

	UE_LOGF(LogModelContextProtocol, Log, "Running ToolsetRegistry tool: '%ls'", *ToolName);

	ToolsetRegistry->ExecuteTool(DescriptorResult.GetValue(), ArgumentsJson).Then([OnComplete](TFuture<TValueOrError<FString, FString>> Future)
	{
		TValueOrError<FString, FString> Result = Future.Get();

		if (Result.HasError())
		{
			OnComplete(UE::ModelContextProtocol::MakeErrorResult(Result.GetError()));
		}
		else
		{
			OnComplete(UE::ModelContextProtocol::MakeTextResult(Result.GetValue()));
		}
	});
}

int32 FToolsetRegistryToolAdapterManager::RegisterToolsFromSchema(const FString& ToolsetSchemaJson)
{
	IModelContextProtocolModule* const Module = IModelContextProtocolModule::Get();
	if (!Module)
	{
		return 0;
	}

	TSharedPtr<FJsonObject> ToolsetSchema;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ToolsetSchemaJson);
	if (!FJsonSerializer::Deserialize(Reader, ToolsetSchema) || !ToolsetSchema.IsValid())
	{
		return 0;
	}

	const TArray<TSharedPtr<FJsonValue>>* ToolsField = nullptr;
	if (!ToolsetSchema->TryGetArrayField(TEXT("tools"), ToolsField) || !ToolsField)
	{
		return 0;
	}

	int32 RegisteredCount = 0;
	for (const TSharedPtr<FJsonValue>& ToolValue : *ToolsField)
	{
		const TSharedPtr<FJsonObject>& ToolJsonObject = ToolValue->AsObject();
		if (!ToolJsonObject.IsValid())
		{
			continue;
		}

		FString ToolName;
		ToolJsonObject->TryGetStringField(TEXT("name"), ToolName);
		if (ToolName.IsEmpty())
		{
			continue;
		}

		FString ToolDescription;
		ToolJsonObject->TryGetStringField(TEXT("description"), ToolDescription);

		TSharedPtr<FJsonObject> InputSchema;
		const TSharedPtr<FJsonObject>* InputSchemaField = nullptr;
		if (ToolJsonObject->TryGetObjectField(TEXT("inputSchema"), InputSchemaField) && InputSchemaField)
		{
			InputSchema = *InputSchemaField;
		}

		TSharedRef<FToolsetRegistryToolAdapter> Adapter =
			MakeShared<FToolsetRegistryToolAdapter>(ToolName, ToolDescription, InputSchema);
		if (Module->AddTool(Adapter))
		{
			RegisteredAdapters.Add(Adapter);
			RegisteredCount++;
		}
	}

	return RegisteredCount;
}

void FToolsetRegistryToolAdapterManager::RegisterTools()
{
	DeregisterTools(false);

	UE::ToolsetRegistry::FToolsetRegistry* ToolsetRegistry = GetToolsetRegistry();
	if (!ToolsetRegistry)
	{
		return;
	}

	IModelContextProtocolModule* Module = IModelContextProtocolModule::Get();
	if (!Module)
	{
		return;
	}

	if (UE::ModelContextProtocol::bDeferredToolLoading)
	{
		// Deferred mode: register discovery and loading tools
		// instead of all tool schemas.
		auto RegisterDeferredTool =
			[Module, this](const TSharedRef<IModelContextProtocolTool>& Tool)
		{
			if (Module->AddTool(Tool))
			{
				DeferredTools.Add(Tool);
			}
		};

		RegisterDeferredTool(MakeShared<FListToolsetsTool>(
			FListToolsetsDelegate([this]()
			{
				return GetToolsetCatalogText();
			})));

		RegisterDeferredTool(MakeShared<FDescribeToolsetTool>(
			FDescribeToolsetDelegate([this](const FString& ToolsetName)
			{
				return GetToolsetSchemaText(ToolsetName);
			})));

		RegisterDeferredTool(MakeShared<FLoadToolsetTool>(
			FLoadToolsetDelegate(
				[this](const FString& ToolsetName, FString& OutResultText)
			{
				return RegisterToolset(ToolsetName, OutResultText);
			})));

		int32 ToolsetCount = 0;
		ToolsetRegistry->ForEachToolset(
			[&ToolsetCount](const FString&, const UE::ToolsetRegistry::FToolset&)
		{
			ToolsetCount++;
		});

		UE_LOGF(LogModelContextProtocol, Log,
			"Deferred tool loading: registered %d deferred tools "
			"with %d toolsets in catalog",
			DeferredTools.Num(), ToolsetCount);
	}
	else
	{
		// Eager mode: register all tools from all toolsets.
		ToolsetRegistry->ForEachToolset(
			[this](const FString&, const UE::ToolsetRegistry::FToolset& Toolset)
		{
			RegisterToolsFromSchema(Toolset.GetToolsetJsonSchema());
		});

		UE_LOGF(LogModelContextProtocol, Log,
			"Registered %d ToolsetRegistry tool adapters",
			RegisteredAdapters.Num());
	}
}

void FToolsetRegistryToolAdapterManager::DeregisterTools(bool bBroadcast)
{
	if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
	{
		for (const TSharedRef<FToolsetRegistryToolAdapter>& Adapter : RegisteredAdapters)
		{
			Module->RemoveTool(Adapter);
		}

		for (const TSharedRef<IModelContextProtocolTool>& Tool : DeferredTools)
		{
			Module->RemoveTool(Tool);
		}
	}

	RegisteredAdapters.Reset();
	DeferredTools.Reset();
	LoadedToolsetNames.Reset();

	if (bBroadcast)
	{
		if (IModelContextProtocolModule* const Module = IModelContextProtocolModule::Get())
		{
			if (FModelContextProtocolServer* const Server = Module->GetServer())
			{
				Server->BroadcastToolsListChanged();
			}
		}
	}
}

bool FToolsetRegistryToolAdapterManager::RegisterToolset(
	const FString& ToolsetName, FString& OutResultText)
{
	if (LoadedToolsetNames.Contains(ToolsetName))
	{
		OutResultText = FString::Printf(
			TEXT("Toolset '%s' is already loaded."), *ToolsetName);
		return true;
	}

	UE::ToolsetRegistry::FToolsetRegistry* ToolsetRegistry = GetToolsetRegistry();
	if (!ToolsetRegistry)
	{
		OutResultText = TEXT("ToolsetRegistry not available.");
		return false;
	}

	TSharedPtr<UE::ToolsetRegistry::FToolset> Toolset = ToolsetRegistry->Find(ToolsetName);
	if (!Toolset.IsValid())
	{
		TArray<FString> Names;
		ToolsetRegistry->ForEachToolset(
			[&Names](const FString& Name, const UE::ToolsetRegistry::FToolset&)
		{
			Names.Add(Name);
		});
		OutResultText = FString::Printf(
			TEXT("Toolset '%s' not found. Available toolsets: %s"),
			*ToolsetName, *FString::Join(Names, TEXT(", ")));
		return false;
	}

	const FString SchemaJson = Toolset->GetToolsetJsonSchema();
	int32 ToolCount = RegisterToolsFromSchema(SchemaJson);
	if (ToolCount == 0)
	{
		OutResultText = FString::Printf(
			TEXT("Toolset '%s' found but contains no tools."),
			*ToolsetName);
		return false;
	}

	LoadedToolsetNames.Add(ToolsetName);

	// Broadcast tools/list_changed so clients re-fetch the tool list.
	if (IModelContextProtocolModule* const Module = IModelContextProtocolModule::Get())
	{
		if (FModelContextProtocolServer* const Server = Module->GetServer())
		{
			Server->BroadcastToolsListChanged();
		}
	}

	// Build a lightweight summary. Full schemas are redundant here
	// because the tools are now registered as native MCP tools and
	// the client will re-fetch them via tools/list_changed.
	OutResultText = FString::Printf(
		TEXT("Loaded %d tools from '%s':\n"), ToolCount, *ToolsetName);

	// Reuse SchemaJson from above to list tool names in the summary.
	TSharedPtr<FJsonObject> Schema;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(SchemaJson);
	if (FJsonSerializer::Deserialize(Reader, Schema) && Schema.IsValid())
	{
		const TArray<TSharedPtr<FJsonValue>>* ToolsField = nullptr;
		if (Schema->TryGetArrayField(TEXT("tools"), ToolsField) && ToolsField)
		{
			for (const TSharedPtr<FJsonValue>& ToolValue : *ToolsField)
			{
				const TSharedPtr<FJsonObject>& ToolObj = ToolValue->AsObject();
				if (!ToolObj.IsValid())
				{
					continue;
				}

				FString ToolName;
				ToolObj->TryGetStringField(TEXT("name"), ToolName);

				FString ToolDescription;
				ToolObj->TryGetStringField(TEXT("description"), ToolDescription);
				if (ToolDescription.Len() > 80)
				{
					ToolDescription.LeftInline(77);
					ToolDescription += TEXT("...");
				}

				OutResultText += FString::Printf(
					TEXT("- %s -- %s\n"), *ToolName, *ToolDescription);
			}
		}
	}

	UE_LOGF(
		LogModelContextProtocol, Log, "Deferred tool loading: loaded toolset '%ls' (%d tools)",
		*ToolsetName, ToolCount);

	return true;
}

FString FToolsetRegistryToolAdapterManager::GetToolsetCatalogText() const
{
	UE::ToolsetRegistry::FToolsetRegistry* ToolsetRegistry = GetToolsetRegistry();
	if (!ToolsetRegistry)
	{
		return FString();
	}

	FString Result;
	ToolsetRegistry->ForEachToolset(
		[&Result](const FString& Name, const UE::ToolsetRegistry::FToolset& Toolset)
		{
			Result += FString::Printf(TEXT("- %s"), *Name);
			FString Description = Toolset.GetToolsetDescription();
			if (!Description.IsEmpty())
			{
				Result += FString::Printf(TEXT(": %s"), *Description);
			}
			Result += TEXT("\n");
		});
	return Result;
}

TValueOrError<FString, FString> FToolsetRegistryToolAdapterManager::GetToolsetSchemaText(
	const FString& ToolsetName) const
{
	UE::ToolsetRegistry::FToolsetRegistry* ToolsetRegistry = GetToolsetRegistry();
	if (!ToolsetRegistry)
	{
		return MakeError(TEXT("ToolsetRegistry not available."));
	}

	TSharedPtr<UE::ToolsetRegistry::FToolset> Toolset = ToolsetRegistry->Find(ToolsetName);
	if (!Toolset.IsValid())
	{
		TArray<FString> Names;
		ToolsetRegistry->ForEachToolset(
			[&Names](const FString& Name, const UE::ToolsetRegistry::FToolset&)
			{
				Names.Add(Name);
			});
		return MakeError(FString::Printf(
			TEXT("Toolset '%s' not found. Available toolsets: %s"),
			*ToolsetName, *FString::Join(Names, TEXT(", "))));
	}

	return MakeValue(Toolset->GetToolsetJsonSchema());
}
