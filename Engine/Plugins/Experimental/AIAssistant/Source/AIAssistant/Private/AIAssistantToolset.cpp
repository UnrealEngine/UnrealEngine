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
			ToolsetName = Handler ? Handler->GetName() : FString();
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
			TStrongObjectPtr<UAIAssistantToolset> Handler = ToolsetHandler.Pin();
			return Handler ? Handler->GetJsonSchema() : FString();
		}

		// Returns the name of the toolset
		virtual FString GetToolsetName() const override
		{
			return ToolsetName;
		}

		// Returns the version of the toolset
		virtual FString GetToolsetVersion() const override
		{
			TStrongObjectPtr<UAIAssistantToolset> Handler = ToolsetHandler.Pin();
			return Handler ? Handler->GetVersion(): FString();
		}

	  private:
		TWeakObjectPtr<UAIAssistantToolset> ToolsetHandler;

		// Caching the toolset name is required in order to be able to Unregister from the registry when the
		// owning UAIAssistantToolset is garbage collected, because the registry uses the toolset name as keys
		// into its map of handlers.  Cannot ask the owning UAIAssistantToolset for its name at that point, as
		// it's being destroyed.
		FString ToolsetName;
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

FString UAIAssistantToolset::GetJsonSchema() const
{
	FString OutputString;
	TSharedPtr<FJsonObject> Schema = GenerateSchema();

	if (!FJsonSerializer::Serialize(
			Schema.ToSharedRef(),
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&OutputString)))
	{
		UE_LOG(
			LogAIAssistant, Warning,
			TEXT("Failed to generate valid toolset schema for toolset %s"), *GetName());
	}

	return OutputString;
}

TSharedPtr<FJsonObject> UAIAssistantToolset::GenerateSchema() const
{
	TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
	check(Schema);
	Schema->SetStringField(FString(TEXT("name")), GetName());
	Schema->SetStringField(FString(TEXT("version")), GetVersion());
	Schema->SetStringField(FString(TEXT("description")), GetDescription());

	TArray<TSharedPtr<FJsonValue>> ToolsArray;
	TArray<TObjectPtr<UFunction>> ValidTools = GetValidToolMethodsList();
	for (UFunction* Function : ValidTools)
	{
        check(Function);

PRAGMA_DISABLE_DEPRECATION_WARNINGS
		TSharedPtr<FJsonObject> ToolEntry = FJsonSchemaGenerator::UStructToJsonSchemaObject(Function);
PRAGMA_ENABLE_DEPRECATION_WARNINGS

		ToolsArray.Add(MakeShared<FJsonValueObject>(ToolEntry));
	}
	Schema->SetArrayField(FString(TEXT("tools")), ToolsArray);
	return Schema;
}

void UAIAssistantToolset::GenerateToolCallObjects()
{
	Tools.Empty();
	TArray<TObjectPtr<UFunction>> ValidTools = GetValidToolMethodsList();
	for (UFunction* Function : ValidTools)
	{
		check(Function);
		const UE::AIAssistant::FObjectFunctionToolCall ToolCall =
			UE::AIAssistant::FObjectFunctionToolCall(
				TNotNull<UObject*>(this), TNotNull<UFunction*>(Function));
		Tools.Add(
			Function->GetName(), MakeShared<UE::AIAssistant::FObjectFunctionToolCall>(ToolCall));
	}
}

void UAIAssistantToolset::Register()
{
	auto AssistantSubsystem = UAIAssistantSubsystem::Get(TEXT("Register"));
	if (AssistantSubsystem.HasValue())
	{
		FString ToolsetName = GetName();
		if (AssistantSubsystem.GetValue()->ToolsetRegistry.Find(ToolsetName))
		{
			UE_LOG(LogAIAssistant, Warning,
				   TEXT("Toolset %s is already registered"), *ToolsetName);
			return;
		}

		if (!HasValidTools())
		{
			UE_LOG(LogAIAssistant, Warning,
				   TEXT("Unable to register Toolset %s: invalid tool list"), *ToolsetName);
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
		FString ToolsetName = GetName();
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

	// Ensure valid tool list is up to date
	if (Tools.IsEmpty())
	{
		GenerateToolCallObjects();
	}

	TSharedPtr<UE::AIAssistant::FObjectFunctionToolCall>* ToolCallPtr = Tools.Find(ToolName);
	if (!ToolCallPtr)
	{
		OutError = FString::Printf(TEXT("Unknown tool %s"), *ToolName);
		return;
	}
	TSharedPtr<UE::AIAssistant::FObjectFunctionToolCall> ToolCall = *ToolCallPtr;
	check(ToolCall);

	TSharedPtr<FJsonObject> ToolCallReturnValue;
	UE::AIAssistant::FObjectFunctionToolCall::FFunctionInputParamsJson JsonParams;
	JsonParams.Set<FString>(JsonInput);

	UE::AIAssistant::FObjectFunctionToolCall::FToolCallResult ToolCallResult = ToolCall->Execute(JsonParams);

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

TArray<FString> UAIAssistantToolset::GetToolNames()
{
	TArray<TObjectPtr<UFunction>> ValidTools = GetValidToolMethodsList();
	TArray<FString> ToolNames;
	for (TObjectPtr<UFunction> FuncPtr : ValidTools)
	{
		ToolNames.Add(FuncPtr->GetName());
	}
	return ToolNames;
}

bool UAIAssistantToolset::HasValidTools()
{
	GenerateToolCallObjects();
	if (Tools.IsEmpty())
	{
		return false;
	}
	// TODO: when we have validation methods for tool schemas we can check them.
	return true;
}

TArray<TObjectPtr<UFunction>> UAIAssistantToolset::GetValidToolMethodsList() const
{
	TArray<TObjectPtr<UFunction>> ValidTools;
	for (TFieldIterator<UFunction> FuncIt(GetClass(), EFieldIterationFlags::None); FuncIt; ++FuncIt)
	{
		TObjectPtr<UFunction> Function = *FuncIt;
        if (Function)
		{
			// Skip functions marked as for internal use only.
			if (Function->HasMetaData(TEXT("BlueprintInternalUseOnly")))
			{
				continue;
			}
			ValidTools.Add(Function);
		}
	}
	return ValidTools;
}
