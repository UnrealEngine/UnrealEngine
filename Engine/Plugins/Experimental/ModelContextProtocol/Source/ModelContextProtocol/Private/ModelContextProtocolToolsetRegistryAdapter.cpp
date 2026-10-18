// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolToolsetRegistryAdapter.h"

#include "IModelContextProtocolModule.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolAnalytics.h"
#include "ModelContextProtocolToolSearch.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolToolResults.h"

#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "JsonUtils/JsonPointer.h"
#include "Misc/Guid.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/ValueOrError.h"
#include "Tasks/Task.h"
#include "ToolsetRegistry/ToolAccessMode.h"
#include "ToolsetRegistry/ToolCallContext.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetImage.h"
#include "ToolsetRegistry/ToolsetRegistry.h"

namespace UE::ModelContextProtocol::Private
{
	UE::ToolsetRegistry::FToolsetRegistry* GetToolsetRegistry()
	{
		return UE::ToolsetRegistry::FToolsetRegistry::Get();
	}

	// Whether this server offers `Toolset` to its clients at all. Some toolsets answer only for the host that dispatched the call, reached through the id of the call that invoked them; our clients dispatch calls of their own carrying no such id, so every tool in one of those could only refuse. Those are left out of registration, of `list_toolsets`, and of `describe_toolset`, rather than offered as tools that cannot work.
	bool IsOfferedToClients(const UE::ToolsetRegistry::FToolset& Toolset)
	{
		return Toolset.AnswersUnattributedCalls();
	}

	// MCP clients read readOnlyHint, not accessMode. A Write tool can remove or overwrite data,
	// so destructiveHint stays absent and clients apply the specification's destructive default.
	TSharedPtr<FJsonObject> AddReadOnlyHint(const TSharedPtr<FJsonObject>& Annotations)
	{
		FString AccessMode;
		if (!Annotations.IsValid() || !Annotations->TryGetStringField(TEXT("accessMode"), AccessMode))
		{
			return Annotations;
		}
		TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->Values = Annotations->Values;
		Result->SetBoolField(TEXT("readOnlyHint"),
			UE::ToolsetRegistry::ParseAccessMode(AccessMode).Get(EToolAccessMode::Execute) == EToolAccessMode::Read);
		return Result;
	}

	// Cap recursive walks. Reflection-generated schemas are well under this; the cap protects the editor stack from arbitrary schemas reaching the API-exported `MakeMcpResultFromToolsetJson`.
	constexpr int32 MaxSchemaWalkDepth = 64;

	struct FWalkError
	{
		FString JsonPointer;  // RFC 6901
		FString Message;      // surfaced verbatim in MakeErrorResult
	};

	// Returns true if `Schema` describes a `FToolsetImage` leaf (gated on `type=="object"` so a stray converter setting the same title on a non-object node is not mistaken for media).
	bool IsImageLeaf(const TSharedPtr<FJsonObject>& Schema)
	{
		static const FString ImageTitle = FJsonSchemaGenerator::MakeSchemaTitle(FToolsetImage::StaticStruct());
		FString Type;
		FString Title;
		Schema->TryGetStringField(TEXT("type"), Type);
		Schema->TryGetStringField(TEXT("title"), Title);
		return Type == TEXT("object") && Title == ImageTitle;
	}

	// Schema fast-path: keeps the transform byte-identical with `MakeTextResult` when there's nothing to extract.
	bool SchemaHasMediaSlots(const TSharedPtr<FJsonObject>& SchemaNode, int32 Depth = 0)
	{
		if (!SchemaNode.IsValid() || Depth > MaxSchemaWalkDepth)
		{
			return false;
		}
		if (IsImageLeaf(SchemaNode))
		{
			return true;
		}
		FString Type;
		SchemaNode->TryGetStringField(TEXT("type"), Type);
		if (Type == TEXT("object"))
		{
			const TSharedPtr<FJsonObject>* Properties = nullptr;
			if (SchemaNode->TryGetObjectField(TEXT("properties"), Properties) && Properties)
			{
				for (const auto& Pair : (*Properties)->Values)
				{
					const TSharedPtr<FJsonObject>* PropertySchema = nullptr;
					if (Pair.Value.IsValid() && Pair.Value->TryGetObject(PropertySchema) && PropertySchema && SchemaHasMediaSlots(*PropertySchema, Depth + 1))
					{
						return true;
					}
				}
			}
			return false;
		}
		if (Type == TEXT("array"))
		{
			const TSharedPtr<FJsonObject>* Items = nullptr;
			if (SchemaNode->TryGetObjectField(TEXT("items"), Items) && Items && SchemaHasMediaSlots(*Items, Depth + 1))
			{
				return true;
			}
			return false;
		}
		return false;
	}

	// Reads `{mimeType, data}` from `Media`, appends an MCP `ImageContent` block to `OutContentBlocks`, and returns the URI that should replace the slot. `Guid` is an opaque per-call correlation id (disambiguates URIs across repeated invocations of the same tool; not a resolvable URL).
	TValueOrError<FString, FWalkError> ExtractImageSlot(const TSharedPtr<FJsonObject>& Media, const FString& Pointer, const FString& ToolName, const FString& Guid, TArray<TSharedRef<FJsonObject>>& OutContentBlocks)
	{
		FString MimeType;
		FString Base64Data;
		Media->TryGetStringField(TEXT("mimeType"), MimeType);
		Media->TryGetStringField(TEXT("data"), Base64Data);
		if (MimeType.IsEmpty() || Base64Data.IsEmpty())
		{
			return MakeError(FWalkError{Pointer, TEXT("media slot 'mimeType' or 'data' is empty")});
		}
		OutContentBlocks.Add(UE::ModelContextProtocol::MakeImageContentObject(MimeType, FString(Base64Data)));
		const FString Uri = FString::Printf(TEXT("urn:toolresult:%s:%s:%s"), *ToolName, *Guid, *Pointer);
		UE_LOGF(LogModelContextProtocol, Verbose, "Extracted image media (tool='%ls', pointer='%ls', uri='%ls', mimeType='%ls', bytes=%d)", *ToolName, *Pointer, *Uri, *MimeType, Base64Data.Len());
		return MakeValue(Uri);
	}

	// Traverses `Schema` against the pre-duplicated `Node` and rewrites media slots in place (object fields via `SetField`, array elements via the mutable `TryGetArray` overload). `null` at a media slot is a documented producer signal for "no image this run" -- skipped with a Warning so a drifting producer is loud at runtime.
	TValueOrError<void, FWalkError> ExtractMedia(const TSharedPtr<FJsonObject>& Schema, const TSharedPtr<FJsonValue>& Node, const FString& Pointer, const FString& ToolName, const FString& Guid, TArray<TSharedRef<FJsonObject>>& OutContentBlocks, int32 Depth)
	{
		if (Depth > MaxSchemaWalkDepth)
		{
			return MakeError(FWalkError{Pointer, FString::Printf(TEXT("schema walk exceeded depth %d (possible cyclic or pathological schema)"), MaxSchemaWalkDepth)});
		}
		if (!Schema.IsValid() || !Node.IsValid())
		{
			return MakeValue();
		}

		FString Type;
		Schema->TryGetStringField(TEXT("type"), Type);
		if (Type == TEXT("object"))
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			const TSharedPtr<FJsonObject>* Properties = nullptr;
			if (!Node->TryGetObject(Object) || !Object || !Schema->TryGetObjectField(TEXT("properties"), Properties) || !Properties)
			{
				return MakeValue();
			}
			for (const auto& Pair : (*Properties)->Values)
			{
				const TSharedPtr<FJsonObject>* PropertySchema = nullptr;
				if (!Pair.Value.IsValid() || !Pair.Value->TryGetObject(PropertySchema) || !PropertySchema)
				{
					continue;
				}
				const FStringView Key(*Pair.Key);
				const TSharedPtr<FJsonValue> Child = (*Object)->TryGetField(Key);
				if (!Child.IsValid())
				{
					continue;
				}
				const FString ChildPointer = Pointer + TEXT("/") + UE::Json::FJsonPointer::EscapePart(FString(Key));
				if (IsImageLeaf(*PropertySchema))
				{
					if (Child->Type == EJson::Null)
					{
						UE_LOGF(LogModelContextProtocol, Warning, "Tool '%ls' emitted null at media slot '%ls'; skipping extraction", *ToolName, *ChildPointer);
						continue;
					}
					const TSharedPtr<FJsonObject>* Media = nullptr;
					if (!Child->TryGetObject(Media) || !Media || !Media->IsValid())
					{
						return MakeError(FWalkError{ChildPointer, TEXT("expected object at media slot")});
					}
					TValueOrError<FString, FWalkError> SlotResult = ExtractImageSlot(*Media, ChildPointer, ToolName, Guid, OutContentBlocks);
					if (SlotResult.HasError())
					{
						return MakeError(SlotResult.StealError());
					}
					(*Object)->SetStringField(Key, SlotResult.StealValue());
				}
				else
				{
					TValueOrError<void, FWalkError> ChildResult = ExtractMedia(*PropertySchema, Child, ChildPointer, ToolName, Guid, OutContentBlocks, Depth + 1);
					if (ChildResult.HasError())
					{
						return MakeError(ChildResult.StealError());
					}
				}
			}
			return MakeValue();
		}
		if (Type == TEXT("array"))
		{
			TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
			const TSharedPtr<FJsonObject>* Items = nullptr;
			if (!Node->TryGetArray(Array) || !Array || !Schema->TryGetObjectField(TEXT("items"), Items) || !Items)
			{
				return MakeValue();
			}
			const bool bItemsAreImage = IsImageLeaf(*Items);
			for (int32 Index = 0; Index < Array->Num(); ++Index)
			{
				const FString ChildPointer = Pointer + TEXT("/") + FString::FromInt(Index);
				if (bItemsAreImage)
				{
					if ((*Array)[Index].IsValid() && (*Array)[Index]->Type == EJson::Null)
					{
						UE_LOGF(LogModelContextProtocol, Warning, "Tool '%ls' emitted null at media slot '%ls'; skipping extraction", *ToolName, *ChildPointer);
						continue;
					}
					const TSharedPtr<FJsonObject>* Media = nullptr;
					if (!(*Array)[Index].IsValid() || !(*Array)[Index]->TryGetObject(Media) || !Media || !Media->IsValid())
					{
						return MakeError(FWalkError{ChildPointer, TEXT("expected object at media slot")});
					}
					TValueOrError<FString, FWalkError> SlotResult = ExtractImageSlot(*Media, ChildPointer, ToolName, Guid, OutContentBlocks);
					if (SlotResult.HasError())
					{
						return MakeError(SlotResult.StealError());
					}
					(*Array)[Index] = MakeShared<FJsonValueString>(SlotResult.StealValue());
				}
				else
				{
					TValueOrError<void, FWalkError> ChildResult = ExtractMedia(*Items, (*Array)[Index], ChildPointer, ToolName, Guid, OutContentBlocks, Depth + 1);
					if (ChildResult.HasError())
					{
						return MakeError(ChildResult.StealError());
					}
				}
			}
			return MakeValue();
		}
		return MakeValue();
	}

	FModelContextProtocolToolResult MakeMcpResultFromToolsetJson(const FString& JsonString, const FString& ToolName, const TSharedPtr<FJsonObject>& OutputSchema)
	{
		// Skip the parse entirely when there's nothing to extract, keeping byte-identity with `MakeTextResult`.
		if (!OutputSchema.IsValid() || !SchemaHasMediaSlots(OutputSchema))
		{
			return UE::ModelContextProtocol::MakeTextResult(JsonString);
		}

		TSharedPtr<FJsonObject> RootObject;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
		if (!FJsonSerializer::Deserialize(Reader, RootObject) || !RootObject.IsValid())
		{
			UE_LOGF(LogModelContextProtocol, Verbose, "Toolset result for tool '%ls' is not valid JSON; passing through as plain text", *ToolName);
			return UE::ModelContextProtocol::MakeTextResult(JsonString);
		}

		TSharedPtr<FJsonObject> Duplicated = MakeShared<FJsonObject>();
		FJsonObject::Duplicate(RootObject, Duplicated);

		const FString CallGuid = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
		TArray<TSharedRef<FJsonObject>> ContentBlocks;
		TValueOrError<void, FWalkError> ExtractResult = ExtractMedia(OutputSchema, MakeShared<FJsonValueObject>(Duplicated), FString(), ToolName, CallGuid, ContentBlocks, /*Depth=*/0);
		if (ExtractResult.HasError())
		{
			const FWalkError Err = ExtractResult.StealError();
			UE_LOGF(LogModelContextProtocol, Warning, "Extraction error in tool '%ls' result at pointer '%ls': %ls", *ToolName, *Err.JsonPointer, *Err.Message);
			return UE::ModelContextProtocol::MakeErrorResult(FString::Printf(TEXT("Extraction error in tool '%s' result at pointer '%s': %s"), *ToolName, *Err.JsonPointer, *Err.Message));
		}

		// Schema declared media slots but runtime populated none -- usually a producer bug. Loud, then fall back to text.
		if (ContentBlocks.Num() == 0)
		{
			UE_LOGF(LogModelContextProtocol, Warning, "Tool '%ls' declared media slot(s) in its outputSchema but populated none at runtime; falling back to text result. Possible producer bug.", *ToolName);
			return UE::ModelContextProtocol::MakeTextResult(JsonString);
		}

		const TSharedPtr<FJsonValue> StructuredRoot = MakeShared<FJsonValueObject>(Duplicated);
		FModelContextProtocolToolResult Envelope = UE::ModelContextProtocol::MakeStructuredContentResult(StructuredRoot);
		if (!Envelope.JsonObject.IsValid())
		{
			return Envelope;
		}
		const TArray<TSharedPtr<FJsonValue>>* ExistingContent = nullptr;
		if (Envelope.JsonObject->TryGetArrayField(TEXT("content"), ExistingContent) && ExistingContent)
		{
			TArray<TSharedPtr<FJsonValue>> ContentArray = *ExistingContent;
			for (const TSharedRef<FJsonObject>& Block : ContentBlocks)
			{
				ContentArray.Add(MakeShared<FJsonValueObject>(Block));
			}
			Envelope.JsonObject->SetArrayField(TEXT("content"), ContentArray);
		}
		return Envelope;
	}
}

FToolsetRegistryToolAdapter::FToolsetRegistryToolAdapter(const FString& InToolName, const FString& InDescription, TSharedPtr<FJsonObject> InInputSchema, TSharedPtr<FJsonObject> InOutputSchema, TSharedPtr<FJsonObject> InAnnotations)
	: ToolName(InToolName)
	, Description(InDescription)
	, InputSchema(MoveTemp(InInputSchema))
	, OutputSchema(MoveTemp(InOutputSchema))
	, Annotations(MoveTemp(InAnnotations))
{
}

void FToolsetRegistryToolAdapter::RunAsync(const FModelContextProtocolToolRequestId& RequestId, const TSharedPtr<FJsonObject>& Params, const FResultCallback& OnComplete)
{
	UE::ToolsetRegistry::FToolsetRegistry* ToolsetRegistry = UE::ModelContextProtocol::Private::GetToolsetRegistry();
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

	FString ArgumentsJson = TEXT("{}");
	if (Params.IsValid())
	{
		ArgumentsJson.Reset();
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&ArgumentsJson);
		if (!FJsonSerializer::Serialize(Params.ToSharedRef(), Writer))
		{
			OnComplete(UE::ModelContextProtocol::MakeErrorResult(FString::Printf(TEXT("Failed to serialize arguments JSON for tool '%s'."), *ToolName)));
			return;
		}
	}

	UE_LOGF(LogModelContextProtocol, Log, "Running ToolsetRegistry tool: '%ls'", *ToolName);

	check(IsInGameThread());
	const TSharedRef<UE::Tasks::FCancellationToken> CancellationSource = MakeShared<UE::Tasks::FCancellationToken>();
	CancellationSources.Add(RequestId, CancellationSource);
	UE::ToolsetRegistry::FToolCallContext Context;
	Context.CancellationToken = CancellationSource;
	const TWeakPtr<FToolsetRegistryToolAdapter> WeakThis = StaticCastSharedRef<FToolsetRegistryToolAdapter>(AsShared());
	ToolsetRegistry->ExecuteTool(DescriptorResult.GetValue(), ArgumentsJson, MoveTemp(Context)).Then([WeakThis, RequestId, OnComplete, ToolNameCopy = ToolName, OutputSchemaCopy = OutputSchema](TFuture<TValueOrError<FString, FString>> Future)
	{
		TValueOrError<FString, FString> Result = Future.Get();
		const FModelContextProtocolToolResult ToolResult = Result.HasError() ? UE::ModelContextProtocol::MakeErrorResult(Result.GetError()) : UE::ModelContextProtocol::Private::MakeMcpResultFromToolsetJson(Result.GetValue(), ToolNameCopy, OutputSchemaCopy);
		auto Complete = [WeakThis, RequestId, OnComplete, ToolResult]()
		{
			if (const TSharedPtr<FToolsetRegistryToolAdapter> Adapter = WeakThis.Pin())
			{
				Adapter->CancellationSources.Remove(RequestId);
			}
			OnComplete(ToolResult);
		};
		if (IsInGameThread())
		{
			Complete();
		}
		else
		{
			AsyncTask(ENamedThreads::GameThread, MoveTemp(Complete));
		}
	});
}

void FToolsetRegistryToolAdapter::CancelAsync(const FModelContextProtocolToolRequestId& RequestId)
{
	check(IsInGameThread());
	TSharedPtr<UE::Tasks::FCancellationToken> CancellationSource;
	if (CancellationSources.RemoveAndCopyValue(RequestId, CancellationSource) && CancellationSource.IsValid())
	{
		CancellationSource->Cancel();
	}
}

int32 FToolsetRegistryToolAdapterManager::RegisterToolsFromSchema(const FString& ToolsetName, const UE::ToolsetRegistry::FToolsetJsonSchema& Schema, bool bRegisterAsAdapter)
{
	IModelContextProtocolModule* const Module = bRegisterAsAdapter ? IModelContextProtocolModule::Get() : nullptr;
	if (bRegisterAsAdapter && !Module)
	{
		return 0;
	}

	const TSharedPtr<FJsonObject>& ToolsetSchema = Schema.GetJsonObject();
	if (!ToolsetSchema.IsValid())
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

		TSharedPtr<FJsonObject> OutputSchema;
		const TSharedPtr<FJsonObject>* OutputSchemaField = nullptr;
		if (ToolJsonObject->TryGetObjectField(TEXT("outputSchema"), OutputSchemaField) && OutputSchemaField)
		{
			OutputSchema = *OutputSchemaField;
		}

		// Cache under the canonical qualified name regardless of whether the manifest's `name` is bare or already qualified.
		const FString QualifiedName = ToolName.Contains(TEXT(".")) ? ToolName : (ToolsetName + TEXT(".") + ToolName);
		CachedOutputSchemas.Add(QualifiedName, OutputSchema);

		if (!bRegisterAsAdapter)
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

		TSharedPtr<FJsonObject> Annotations;
		const TSharedPtr<FJsonObject>* AnnotationsField = nullptr;
		if (ToolJsonObject->TryGetObjectField(TEXT("annotations"), AnnotationsField) && AnnotationsField)
		{
			Annotations = UE::ModelContextProtocol::Private::AddReadOnlyHint(*AnnotationsField);
		}

		TSharedRef<FToolsetRegistryToolAdapter> Adapter = MakeShared<FToolsetRegistryToolAdapter>(ToolName, ToolDescription, InputSchema, OutputSchema, Annotations);
		if (Module->AddTool(Adapter))
		{
			RegisteredAdapters.Add(Adapter);
			RegisteredCount++;
		}
	}

	return RegisteredCount;
}

void FToolsetRegistryToolAdapterManager::Initialize()
{
	FModuleManager::Get().LoadModule(TEXT("ToolsetRegistry"));

	//build bridge for any tools already in the toolset registry
	RegisterTools();

	//rebuild bridge when mcp refreshes
	if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
	{
		OnRefreshToolsHandle = Module->OnRefreshTools().AddLambda([this]()
		{
			RegisterTools();
		});

		//forward toolset registry instructions to mcp initialize
		OnGatherInstructionsHandle = Module->OnGatherInstructions().AddLambda([](TArray<FString>& OutInstructions)
		{
			if (const UE::ToolsetRegistry::FToolsetRegistry* ToolsetRegistry = UE::ModelContextProtocol::Private::GetToolsetRegistry())
			{
				OutInstructions.Append(ToolsetRegistry->GatherInstructions());
			}
		});
	}

	//when new tools are added to toolset registry, rebuild bridge
	if (UE::ToolsetRegistry::FToolsetRegistry* Registry = UE::ToolsetRegistry::FToolsetRegistry::Get())
	{
		OnToolsetRegisteredHandle = Registry->OnToolsetRegistered().AddLambda([this]()
		{
			RegisterTools();
			NotifyClientsToolsListChanged();
		});
	}
	else
	{
		UE_LOGF(LogModelContextProtocol, Warning,
			"ToolsetRegistry unavailable during MCP adapter initialization; OnToolsetRegistered subscription not bound, toolset tools will not surface to MCP.");
	}

	//when tool-search mode flips, rebuild bridge
	OnToolSearchEnabledChangedHandle = UE::ModelContextProtocol::OnToolSearchEnabledChanged().AddLambda([this]()
	{
		RegisterTools();
	});
}

void FToolsetRegistryToolAdapterManager::Shutdown()
{
	if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
	{
		Module->OnRefreshTools().Remove(OnRefreshToolsHandle);
		Module->OnGatherInstructions().Remove(OnGatherInstructionsHandle);
	}
	OnRefreshToolsHandle.Reset();
	OnGatherInstructionsHandle.Reset();

	if (UE::ToolsetRegistry::FToolsetRegistry* Registry = UE::ToolsetRegistry::FToolsetRegistry::Get())
	{
		Registry->OnToolsetRegistered().Remove(OnToolsetRegisteredHandle);
	}
	OnToolsetRegisteredHandle.Reset();

	UE::ModelContextProtocol::OnToolSearchEnabledChanged().Remove(OnToolSearchEnabledChangedHandle);
	OnToolSearchEnabledChangedHandle.Reset();

	DeregisterTools(/*bBroadcast=*/false);
}

void FToolsetRegistryToolAdapterManager::RegisterTools()
{
	DeregisterTools(false);

	UE::ToolsetRegistry::FToolsetRegistry* ToolsetRegistry = UE::ModelContextProtocol::Private::GetToolsetRegistry();
	if (!ToolsetRegistry)
	{
		return;
	}

	IModelContextProtocolModule* Module = IModelContextProtocolModule::Get();
	if (!Module)
	{
		return;
	}

	const bool bToolSearch = UE::ModelContextProtocol::IsToolSearchEnabled();

	// Walk every toolset schema once: cache per-tool `outputSchema` under its qualified name; in eager mode also create + register an MCP adapter per tool.
	ToolsetRegistry->ForEachToolset([this, bToolSearch](const FString& ToolsetName, const UE::ToolsetRegistry::FToolset& Toolset)
	{
		if (!UE::ModelContextProtocol::Private::IsOfferedToClients(Toolset))
		{
			return;
		}
		RegisterToolsFromSchema(ToolsetName, Toolset.GetJsonSchema(), /*bRegisterAsAdapter=*/!bToolSearch);
	});

	if (bToolSearch)
	{
		// Tool-search mode: register only the discovery and dispatch meta-tools; toolset tools are never registered as native MCP tools.
		auto RegisterMetaTool = [Module, this](const TSharedRef<IModelContextProtocolTool>& Tool)
		{
			if (Module->AddTool(Tool))
			{
				MetaTools.Add(Tool);
			}
		};

		RegisterMetaTool(MakeShared<FListToolsetsTool>(FListToolsetsDelegate([this]()
		{
			return GetToolsetCatalogText();
		})));

		RegisterMetaTool(MakeShared<FDescribeToolsetTool>(FDescribeToolsetDelegate([this](const FString& ToolsetName)
		{
			return GetToolsetSchemaText(ToolsetName);
		})));

		RegisterMetaTool(MakeShared<FCallTool>(FResolveToolsetToolDelegate([this](const FString& ToolsetName, const FString& ToolName)
		{
			return ResolveToolsetTool(ToolsetName, ToolName);
		})));

		int32 ToolsetCount = 0;
		ToolsetRegistry->ForEachToolset([&ToolsetCount](const FString&, const UE::ToolsetRegistry::FToolset& Toolset)
		{
			if (UE::ModelContextProtocol::Private::IsOfferedToClients(Toolset))
			{
				ToolsetCount++;
			}
		});

		UE_LOGF(LogModelContextProtocol, Log, "Tool search enabled: registered %d meta-tools (%d toolsets discoverable via list_toolsets)", MetaTools.Num(), ToolsetCount);
	}
	else
	{
		UE_LOGF(LogModelContextProtocol, Log, "Tool search disabled: registered %d ToolsetRegistry tool adapters", RegisteredAdapters.Num());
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

		for (const TSharedRef<IModelContextProtocolTool>& Tool : MetaTools)
		{
			Module->RemoveTool(Tool);
		}
	}

	RegisteredAdapters.Reset();
	MetaTools.Reset();
	CachedOutputSchemas.Reset();

	if (bBroadcast)
	{
		NotifyClientsToolsListChanged();
	}
}

void FToolsetRegistryToolAdapterManager::NotifyClientsToolsListChanged()
{
	if (IModelContextProtocolModule* const Module = IModelContextProtocolModule::Get())
	{
		if (FModelContextProtocolServer* const Server = Module->GetServer())
		{
			Server->ScheduleToolsListChangedBroadcast();
		}
	}
}

TSharedPtr<IModelContextProtocolTool> FToolsetRegistryToolAdapterManager::ResolveToolsetTool(const FString& ToolsetName, const FString& ToolName) const
{
	// Resolved as absent when it is not ours to offer, which is also how it reads in the
	// catalog: a name reached by guessing rather than by listing gets the same answer.
	if (UE::ToolsetRegistry::FToolsetRegistry* ToolsetRegistry = UE::ModelContextProtocol::Private::GetToolsetRegistry())
	{
		const TSharedPtr<UE::ToolsetRegistry::FToolset> Toolset = ToolsetRegistry->Find(ToolsetName);
		if (Toolset.IsValid() && !UE::ModelContextProtocol::Private::IsOfferedToClients(*Toolset))
		{
			return nullptr;
		}
	}

	const FString QualifiedName = UE::ModelContextProtocol::Analytics::MakeQualifiedToolName(ToolsetName, ToolName);
	// Tool-search mode does not register toolset tools with the MCP module, so the dispatched tool's `outputSchema` is not reachable via `Module->FindTool`. Use the cache populated at `RegisterTools` time.
	const TSharedPtr<FJsonObject> DispatchedOutputSchema = CachedOutputSchemas.FindRef(QualifiedName);
	return MakeShared<FToolsetRegistryToolAdapter>(QualifiedName, FString(), nullptr, DispatchedOutputSchema);
}

FString FToolsetRegistryToolAdapterManager::GetToolsetCatalogText() const
{
	UE::ToolsetRegistry::FToolsetRegistry* ToolsetRegistry = UE::ModelContextProtocol::Private::GetToolsetRegistry();
	if (!ToolsetRegistry)
	{
		return FString();
	}

	FString Result;
	ToolsetRegistry->ForEachToolset(
		[&Result](const FString& Name, const UE::ToolsetRegistry::FToolset& Toolset)
		{
			if (!UE::ModelContextProtocol::Private::IsOfferedToClients(Toolset))
			{
				return;
			}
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
	UE::ToolsetRegistry::FToolsetRegistry* ToolsetRegistry = UE::ModelContextProtocol::Private::GetToolsetRegistry();
	if (!ToolsetRegistry)
	{
		return MakeError(TEXT("ToolsetRegistry not available."));
	}

	// Answered as absent when it is not ours to offer, which is also how it reads in the
	// catalog: a name reached by guessing rather than by listing gets the same answer.
	TSharedPtr<UE::ToolsetRegistry::FToolset> Toolset = ToolsetRegistry->Find(ToolsetName);
	if (!Toolset.IsValid() || !UE::ModelContextProtocol::Private::IsOfferedToClients(*Toolset))
	{
		TArray<FString> Names;
		ToolsetRegistry->ForEachToolset(
			[&Names](const FString& Name, const UE::ToolsetRegistry::FToolset& Candidate)
			{
				if (UE::ModelContextProtocol::Private::IsOfferedToClients(Candidate))
				{
					Names.Add(Name);
				}
			});
		return MakeError(FString::Printf(
			TEXT("Toolset '%s' not found. Available toolsets: %s"),
			*ToolsetName, *FString::Join(Names, TEXT(", "))));
	}

	return MakeValue(Toolset->GetJsonSchema().ToJsonString());
}
