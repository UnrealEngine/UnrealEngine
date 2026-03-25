// Copyright Epic Games, Inc. All Rights Reserved.

#include "ECABridgeToolset.h"

#if WITH_TOOLSET_REGISTRY
#include "Commands/ECACommand.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"
#include "Async/Async.h"

FECABridgeToolset::FECABridgeToolset()
{
}

FECABridgeToolset::~FECABridgeToolset()
{
}

FString FECABridgeToolset::GetToolsetName() const
{
	return TEXT("ECABridge");
}

FString FECABridgeToolset::GetToolsetVersion() const
{
	return TEXT("1.0");
}

TFuture<TValueOrError<FString, FString>> FECABridgeToolset::ExecuteTool(
	const FString& ToolName, const FString& JsonInput)
{
	// ECABridge commands must run on the game thread since they interact with editor subsystems.
	// If we're already on the game thread, execute directly and return a fulfilled future.
	// Otherwise, marshal to the game thread via Async.

	auto DoExecute = [ToolName, JsonInput]() -> TValueOrError<FString, FString>
	{
		// Parse the JSON input into an FJsonObject for the command
		TSharedPtr<FJsonObject> Params;
		if (!JsonInput.IsEmpty() && JsonInput != TEXT("{}"))
		{
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonInput);
			if (!FJsonSerializer::Deserialize(Reader, Params) || !Params.IsValid())
			{
				return MakeError(FString::Printf(TEXT("Failed to parse JSON input for tool '%s'"), *ToolName));
			}
		}
		else
		{
			Params = MakeShared<FJsonObject>();
		}

		// Execute via the ECABridge command registry
		FECACommandResult Result = FECACommandRegistry::Get().ExecuteCommand(ToolName, Params);

		if (Result.bSuccess)
		{
			// Serialize the result data to JSON string
			if (Result.ResultData.IsValid())
			{
				FString OutputString;
				TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);
				FJsonSerializer::Serialize(Result.ResultData.ToSharedRef(), Writer);
				return MakeValue(MoveTemp(OutputString));
			}
			else
			{
				return MakeValue(FString(TEXT("{\"success\": true}")));
			}
		}
		else
		{
			return MakeError(Result.ErrorMessage);
		}
	};

	if (IsInGameThread())
	{
		return MakeFulfilledPromise<TValueOrError<FString, FString>>(DoExecute()).GetFuture();
	}
	else
	{
		return Async(EAsyncExecution::TaskGraphMainThread, MoveTemp(DoExecute));
	}
}

FString FECABridgeToolset::GetToolsetJsonSchema() const
{
	// Build a JSON array of tool definitions from all registered ECABridge commands.
	// The ToolsetRegistry expects a JSON array where each element describes a toolset
	// with a "tools" array inside it.
	//
	// Format:
	// [
	//   {
	//     "name": "ECABridge",
	//     "description": "...",
	//     "tools": [
	//       { "name": "create_actor", "description": "...", "inputSchema": {...} },
	//       ...
	//     ]
	//   }
	// ]

	TArray<TSharedPtr<IECACommand>> Commands = FECACommandRegistry::Get().GetAllCommands();

	TArray<TSharedPtr<FJsonValue>> ToolsArray;
	for (const TSharedPtr<IECACommand>& Command : Commands)
	{
		TSharedPtr<FJsonObject> ToolDef = MakeShared<FJsonObject>();
		ToolDef->SetStringField(TEXT("name"), Command->GetName());
		ToolDef->SetStringField(TEXT("description"), Command->GetDescription());

		// Build inputSchema from command parameters
		TSharedPtr<FJsonObject> InputSchema = MakeShared<FJsonObject>();
		InputSchema->SetStringField(TEXT("type"), TEXT("object"));

		TSharedPtr<FJsonObject> Properties = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Required;

		for (const FECACommandParam& Param : Command->GetParameters())
		{
			TSharedPtr<FJsonObject> PropDef = MakeShared<FJsonObject>();

			// Map ECA param types to JSON Schema types
			FString JsonSchemaType = Param.Type;
			if (Param.Type == TEXT("float") || Param.Type == TEXT("double"))
			{
				JsonSchemaType = TEXT("number");
			}
			else if (Param.Type == TEXT("int") || Param.Type == TEXT("int32") || Param.Type == TEXT("int64"))
			{
				JsonSchemaType = TEXT("integer");
			}
			else if (Param.Type == TEXT("vector") || Param.Type == TEXT("rotator") || Param.Type == TEXT("transform"))
			{
				JsonSchemaType = TEXT("object");
			}
			else if (Param.Type == TEXT("any"))
			{
				JsonSchemaType = TEXT("string");
			}

			PropDef->SetStringField(TEXT("type"), JsonSchemaType);
			PropDef->SetStringField(TEXT("description"), Param.Description);

			if (!Param.DefaultValue.IsEmpty())
			{
				PropDef->SetStringField(TEXT("default"), Param.DefaultValue);
			}

			Properties->SetObjectField(Param.Name, PropDef);

			if (Param.bRequired)
			{
				Required.Add(MakeShared<FJsonValueString>(Param.Name));
			}
		}

		InputSchema->SetObjectField(TEXT("properties"), Properties);
		if (Required.Num() > 0)
		{
			InputSchema->SetArrayField(TEXT("required"), Required);
		}

		ToolDef->SetObjectField(TEXT("inputSchema"), InputSchema);
		ToolsArray.Add(MakeShared<FJsonValueObject>(ToolDef));
	}

	// Build the toolset envelope — a single JSON object (not an array).
	// The registry's GetToolsetJsonSchemas() wraps each toolset's schema into an array.
	TSharedPtr<FJsonObject> ToolsetEnvelope = MakeShared<FJsonObject>();
	ToolsetEnvelope->SetStringField(TEXT("name"), GetToolsetName());
	ToolsetEnvelope->SetStringField(TEXT("version"), GetToolsetVersion());
	ToolsetEnvelope->SetStringField(TEXT("description"), 
		TEXT("ECA Bridge editor commands — 229+ tools for actors, Blueprints, assets, materials, Niagara, MetaSound, UMG, mesh operations, and more"));
	ToolsetEnvelope->SetArrayField(TEXT("tools"), ToolsArray);

	FString OutputString;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&OutputString);
	FJsonSerializer::Serialize(ToolsetEnvelope.ToSharedRef(), Writer);
	return OutputString;
}
#endif // WITH_TOOLSET_REGISTRY
