// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolToolsetRegistryAdapter.h"
#include "IModelContextProtocolModule.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolToolResults.h"

#include "Editor.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"

FToolsetRegistryToolAdapter::FToolsetRegistryToolAdapter(const FString& InToolName, const FString& InDescription, TSharedPtr<FJsonObject> InInputSchema)
	: ToolName(InToolName)
	, Description(InDescription)
	, InputSchema(MoveTemp(InInputSchema))
{
}

void FToolsetRegistryToolAdapter::RunAsync(const FModelContextProtocolToolRequestId& RequestId, const TSharedPtr<FJsonObject>& Params, const FResultCallback& OnComplete)
{
	UToolsetRegistrySubsystem* ToolsetRegistrySubsystem = GEditor ? GEditor->GetEditorSubsystem<UToolsetRegistrySubsystem>() : nullptr;
	if (!ToolsetRegistrySubsystem)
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

	UE_LOG(LogModelContextProtocol, Log, TEXT("Running ToolsetRegistry tool: '%s'"), *ToolName);

	UE::ToolsetRegistry::FToolsetRegistry& ToolsetRegistry = ToolsetRegistrySubsystem->ToolsetRegistry;
	ToolsetRegistry.ExecuteTool(DescriptorResult.GetValue(), ArgumentsJson).Then([OnComplete](TFuture<TValueOrError<FString, FString>> Future)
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

void FToolsetRegistryToolAdapterManager::RegisterTools()
{
	DeregisterTools();

	UToolsetRegistrySubsystem* ToolsetRegistrySubsystem = GEditor ? GEditor->GetEditorSubsystem<UToolsetRegistrySubsystem>() : nullptr;
	if (!ToolsetRegistrySubsystem)
	{
		return;
	}

	IModelContextProtocolModule* Module = IModelContextProtocolModule::Get();
	if (!Module)
	{
		return;
	}

	UE::ToolsetRegistry::FToolsetRegistry& ToolsetRegistry = ToolsetRegistrySubsystem->ToolsetRegistry;
	const FString SchemasJson = ToolsetRegistry.GetToolsetJsonSchemas();

	TArray<TSharedPtr<FJsonValue>> ToolsetArray;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(SchemasJson);
	if (!FJsonSerializer::Deserialize(Reader, ToolsetArray))
	{
		return;
	}

	for (const TSharedPtr<FJsonValue>& ToolsetValue : ToolsetArray)
	{
		const TSharedPtr<FJsonObject>& ToolsetObject = ToolsetValue->AsObject();
		if (!ToolsetObject.IsValid())
		{
			continue;
		}

		const TArray<TSharedPtr<FJsonValue>>* ToolsField = nullptr;
		if (!ToolsetObject->TryGetArrayField(TEXT("tools"), ToolsField) || !ToolsField)
		{
			continue;
		}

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

			TSharedRef<FToolsetRegistryToolAdapter> Adapter = MakeShared<FToolsetRegistryToolAdapter>(ToolName, ToolDescription, InputSchema);
			if (Module->AddTool(Adapter))
			{
				RegisteredAdapters.Add(Adapter);
			}
		}
	}

	UE_LOG(LogModelContextProtocol, Log, TEXT("Registered %d ToolsetRegistry tool adapters"), RegisteredAdapters.Num());
}

void FToolsetRegistryToolAdapterManager::DeregisterTools()
{
	if (RegisteredAdapters.IsEmpty())
	{
		return;
	}

	if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
	{
		for (const TSharedRef<FToolsetRegistryToolAdapter>& Adapter : RegisteredAdapters)
		{
			Module->RemoveTool(Adapter);
		}
	}
	RegisteredAdapters.Reset();
}
