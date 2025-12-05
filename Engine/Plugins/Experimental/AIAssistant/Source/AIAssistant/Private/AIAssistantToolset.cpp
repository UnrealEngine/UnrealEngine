// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantToolset.h"

#include "Async/Future.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/ValueOrError.h"
#include "UObject/Class.h"

#include "AIAssistantLog.h"
#include "AIAssistantSubsystem.h"
#include "AIAssistantToolCall.h"
#include "AIAssistantToolsetHandler.h"


namespace UE::AIAssistant
{

	/**
	 * Implements IToolsetHandler for registration.
	 *
	 * Hands off calls from AI Assistant registry to UAIAssistantToolset.
	 */
	class FToolsetHandlerTrampoline : public UE::AIAssistant::IToolsetHandler
	{
	  public:
		FToolsetHandlerTrampoline(TWeakObjectPtr<UAIAssistantToolset> InToolsetHandler)
			: ToolsetHandler(InToolsetHandler)
		{
			TStrongObjectPtr<UAIAssistantToolset> Handler = ToolsetHandler.Pin();
			if (Handler)
			{
				ToolsetName = Handler->GetToolsetName();
				ToolsetVersion = Handler->GetToolsetVersion();
				ToolsetSchema = Handler->GetToolsetJsonSchema();
			}
		}

		// Executes a tool with the given name and JSON input, returning a future with the JSON
		// output.
		virtual TFuture<TValueOrError<FString, FString>> ExecuteTool(
			const FString& ToolName, const FString& JsonInput) override
		{
			FString ToolResult;
			FString ToolError;
			TStrongObjectPtr<UAIAssistantToolset> Handler = ToolsetHandler.Pin();
			if (Handler)
			{
				Handler->InvokeTool(ToolName, JsonInput, ToolResult, ToolError);
				if (ToolError.IsEmpty())
				{
					return MakeFulfilledPromise<TValueOrError<FString, FString>>(
						MakeValue(ToolResult)).GetFuture();
				}
				else
				{
					return MakeFulfilledPromise<TValueOrError<FString, FString>>(
						MakeError(ToolError)).GetFuture();
				}
			}
			else
			{
				return MakeFulfilledPromise<TValueOrError<FString, FString>>(
					MakeError(FString(TEXT("Invalid Toolset Handler")))).GetFuture();
			}
		}

		// Returns the JSON schema for the toolset
		virtual FString GetToolsetJsonSchema() const override
		{
			return ToolsetSchema;
		}

		// Returns the name of the toolset
		virtual FString GetToolsetName() const override
		{
			return ToolsetName;
		}

		// Returns the version of the toolset
		virtual FString GetToolsetVersion() const override
		{
			return ToolsetVersion;
		}

	  private:
		TWeakObjectPtr<UAIAssistantToolset> ToolsetHandler;

		// Caching the toolset name is required in order to be able to Unregister from the registry when the
		// owning UAIAssistantToolset is garbage collected, because the registry uses the toolset name as keys
		// into its map of handlers.  Cannot ask the owning UAIAssistantToolset for its name at that point, as
		// it's being destroyed.
		FString ToolsetName;

		// Cached version, since caching the name was already necessary, might as well cache this as well.
		FString ToolsetVersion;

		// Cached schema, since caching the name was already necessary, might as well cache this as well.
		FString ToolsetSchema;
	};
}

void UAIAssistantToolset::PostInitProperties()
{
	Super::PostInitProperties();
	// Only actual instances should register.
	if (!HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		Register();
	}
}

void UAIAssistantToolset::BeginDestroy()
{
	// Only actual instances should unregister.
	if (!HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		Unregister();
	}
	Super::BeginDestroy();
}

FString UAIAssistantToolset::GetToolsetName() const
{
	return GetClass()->GetName();
}

FString UAIAssistantToolset::GetToolsetJsonSchema() const
{
	FString ToolsetName = GetToolsetName();
	FString OutputString;
	TSharedPtr<FJsonObject> Schema;

	Schema = MakeShared<FJsonObject>();
	check(Schema);

	Schema->SetStringField(FString(TEXT("name")), ToolsetName);
	Schema->SetStringField(FString(TEXT("version")), GetToolsetVersion());
	Schema->SetStringField(FString(TEXT("description")), GetToolsetDescription());

	TArray<TSharedPtr<FJsonValue>> ToolsArray;
	for (TFieldIterator<UFunction> FuncIt(GetClass(), EFieldIterationFlags::None); FuncIt; ++FuncIt)
	{
		const UFunction* Function = *FuncIt;
        if (Function)
		{
PRAGMA_DISABLE_DEPRECATION_WARNINGS

			TSharedPtr<FJsonObject> ToolEntry = FJsonSchemaGenerator::UStructToJsonSchemaObject(Function);

PRAGMA_ENABLE_DEPRECATION_WARNINGS
			ToolsArray.Add(MakeShared<FJsonValueObject>(ToolEntry));
		}
	}
	Schema->SetArrayField(FString(TEXT("tools")), ToolsArray);

	if (!FJsonSerializer::Serialize(
			Schema.ToSharedRef(),
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&OutputString)))
	{
		UE_LOG(
			LogAIAssistant, Warning,
			TEXT("Failed to generate valid toolset schema for toolset %s"), *ToolsetName);
	}

	return OutputString;
}

FString UAIAssistantToolset::GetToolsetVersion() const
{
	FString Version = GetStringPropertyByName(TEXT("ToolsetVersion"));
	if (Version.IsEmpty())
	{
		Version = FString(TEXT("1.0"));
	}
	return Version;
}

FString UAIAssistantToolset::GetToolsetDescription() const
{
	FString Description = GetStringPropertyByName(TEXT("ToolsetDescription"));
	return Description;
}

void UAIAssistantToolset::Register()
{
	auto AssistantSubsystem = UAIAssistantSubsystem::Get(TEXT("Register"));
	if (AssistantSubsystem.HasValue())
	{
		FString ToolsetName = GetToolsetName();
		if (AssistantSubsystem.GetValue()->ToolsetRegistry.Find(ToolsetName))
		{
			UE_LOG(LogAIAssistant, Warning,
				   TEXT("Toolset %s is already registered"), *ToolsetName);
			return;
		}

		if (!RegistryHandler.IsValid())
		{
			RegistryHandler = MakeShared<UE::AIAssistant::FToolsetHandlerTrampoline>(
				TWeakObjectPtr<UAIAssistantToolset>(this));
		}

		UE_LOG(LogAIAssistant, Display, TEXT("Registering Toolset %s"), *ToolsetName);
		AssistantSubsystem.GetValue()->ToolsetRegistry.RegisterToolset(RegistryHandler);
	}
}

void UAIAssistantToolset::Unregister()
{
	auto AssistantSubsystem = UAIAssistantSubsystem::Get(TEXT("Unregister"));
	if (AssistantSubsystem.HasValue())
	{
		FString ToolsetName = GetToolsetName();
		TSharedPtr<UE::AIAssistant::IToolsetHandler>* PtrToRegisteredHandler =
			AssistantSubsystem.GetValue()->ToolsetRegistry.Find(ToolsetName);
		TSharedPtr<UE::AIAssistant::IToolsetHandler> RegisteredHandler =
			(PtrToRegisteredHandler) ? *PtrToRegisteredHandler : nullptr;
		if (!RegisteredHandler)
		{
			// Nothing is registered, nothing to do.
			return;
		}

		if (RegistryHandler.IsValid() && RegistryHandler == RegisteredHandler)
		{
			UE_LOG(LogAIAssistant, Display, TEXT("Unregistering Toolset %s"), *ToolsetName);
			AssistantSubsystem.GetValue()->ToolsetRegistry.UnregisterToolset(RegistryHandler);
		}
	}
}

void UAIAssistantToolset::InvokeTool(
	const FString& ToolName, const FString& JsonInput, FString& OutResult, FString& OutError)
{
	OutResult.Empty();
	OutError.Empty();

	if (RegisteredToolNames.IsEmpty())
	{
		RegisterToolNames();
	}

	UFunction* Function = GetClass()->FindFunctionByName(*ToolName);
	if (!Function || !RegisteredToolNames.Contains(ToolName))
	{
		OutError = FString::Printf(TEXT("Unknown tool %s"), *ToolName);
		return;
	}

	TSharedPtr<FJsonObject> ToolCallReturnValue;
	UE::AIAssistant::FObjectFunctionToolCall::FFunctionInputParamsJson JsonParams;
	JsonParams.Set<FString>(JsonInput);
	const UE::AIAssistant::FObjectFunctionToolCall ToolCall =
		UE::AIAssistant::FObjectFunctionToolCall(TNotNull<UObject*>(this), TNotNull<UFunction*>(Function));

	UE::AIAssistant::FObjectFunctionToolCall::FToolCallResult ToolCallResult = ToolCall.Execute(JsonParams);

	if (ToolCallResult.HasError())
	{
		FString Error = ToolCallResult.StealError().ToString();
		OutError = FString::Printf(TEXT("Error executing tool %s: %s"), *ToolName, *Error);
		return;
	}

	if (!ToolCallResult.HasValue())
	{
		OutError = FString::Printf(TEXT("No return value from executing tool %s"), *ToolName);
		return;
	}

	ToolCallReturnValue = ToolCallResult.StealValue();
	if (!ToolCallReturnValue.IsValid())
	{
		OutError = FString::Printf(TEXT("No return value from executing tool %s"), *ToolName);
		return;
	}

	if (!FJsonSerializer::Serialize(
			ToolCallReturnValue.ToSharedRef(),
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&OutResult)))
	{
		OutError = FString::Printf(TEXT("Unable to serialize result from executing tool %s"), *ToolName);
		return;
	}

	return;
}

FString UAIAssistantToolset::GetStringPropertyByName(const FName& PropName) const
{
	FString PropertyValue;
	FProperty* Property = GetClass()->FindPropertyByName(PropName);
	if (Property)
	{
		if (FStrProperty* PropertyAsString = CastField<FStrProperty>(Property))
		{
			const uint8* PropertyAddr = Property->ContainerPtrToValuePtr<uint8>(this);
			PropertyValue = PropertyAsString->GetPropertyValue(PropertyAddr);
		}
	}

	return PropertyValue;
}

void UAIAssistantToolset::RegisterToolNames()
{
	for (TFieldIterator<UFunction> FuncIt(GetClass(), EFieldIterationFlags::None); FuncIt; ++FuncIt)
	{
		const UFunction* Function = *FuncIt;
        if (Function)
		{
			RegisteredToolNames.Add(Function->GetName());
		}
	}
}
