// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantToolset.h"

#include "Async/Future.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"

#include "AIAssistantLog.h"
#include "AIAssistantSubsystem.h"
#include "AIAssistantToolCall.h"

namespace UE::AIAssistant
{
	TFuture<TValueOrError<FString, FString>> FToolsetLibraryWrapper::ExecuteTool(
		const FString& ToolName, const FString& JsonInput)
	{
		FString ToolResult;
		FString ToolError;
		InvokeTool(ToolName, JsonInput, ToolResult, ToolError);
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

	FString FToolsetLibraryWrapper::GetToolsetJsonSchema() const
	{
		FString OutputString;
		TSharedPtr<FJsonObject> Schema = GenerateSchema();

		if (!FJsonSerializer::Serialize(
				Schema.ToSharedRef(),
				TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&OutputString)))
		{
			UE_LOG(
				LogAIAssistant, Warning,
				TEXT("Failed to generate valid toolset schema for toolset %s"), *GetToolsetName());
		}

		return OutputString;
	}

	TSharedPtr<FJsonObject> FToolsetLibraryWrapper::GenerateSchema() const
	{
		TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
		check(Schema);
		Schema->SetStringField(FString(TEXT("name")), GetToolsetName());
		Schema->SetStringField(FString(TEXT("version")), GetToolsetVersion());
		Schema->SetStringField(FString(TEXT("description")), GetToolsetDescription());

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

	void FToolsetLibraryWrapper::GenerateToolCallObjects()
	{
		if (!Tools.IsEmpty())
		{
			Tools.Empty();
		}
		TStrongObjectPtr<UClass> Toolset = ToolsetClass.Pin();
		if (!Toolset)
		{
			return;
		}

		TArray<TObjectPtr<UFunction>> ValidTools = GetValidToolMethodsList();
		for (UFunction* Function : ValidTools)
		{
			check(Function);
			const FObjectFunctionToolCall ToolCall =
				FObjectFunctionToolCall(TNotNull<UObject*>(Toolset.Get()), TNotNull<UFunction*>(Function));
			Tools.Add(
				Function->GetName(), MakeShared<FObjectFunctionToolCall>(ToolCall));
		}
	}

	void FToolsetLibraryWrapper::InvokeTool(const FString& ToolName, const FString& JsonInput, FString& OutResult, FString& OutError)
	{
		OutResult.Empty();
		OutError.Empty();
		TStrongObjectPtr<UClass> Toolset = ToolsetClass.Pin();
		if (!Toolset)
		{
			OutError = FString(TEXT("Invalid Toolset Class"));
			return;
		}

		TSharedPtr<FObjectFunctionToolCall>* ToolCallPtr = Tools.Find(ToolName);
		if (!ToolCallPtr)
		{
			OutError = FString::Printf(TEXT("Unknown tool %s"), *ToolName);
			return;
		}
		TSharedPtr<FObjectFunctionToolCall> ToolCall = *ToolCallPtr;
		check(ToolCall);

		TSharedPtr<FJsonObject> ToolCallReturnValue;
		FObjectFunctionToolCall::FFunctionInputParamsJson JsonParams;
		JsonParams.Set<FString>(JsonInput);

		FObjectFunctionToolCall::FToolCallResult ToolCallResult = ToolCall->Execute(JsonParams);

		if (ToolCallResult.HasError())
		{
			FString Error = ToolCallResult.StealError();
			OutError = FString::Printf(TEXT("Error executing tool %s: %s"), *ToolName, *Error);
			return;
		}

		if (ToolCallResult.HasValue())
		{
			ToolCallReturnValue = ToolCallResult.StealValue();
		}
		else
		{
			OutError = FString::Printf(TEXT("Invalid return value from executing tool %s"), *ToolName);
			return;
		}

		if (!ToolCallReturnValue.IsValid())
		{
			// There was a returned value, but it was null.
			ToolCallReturnValue = MakeShared<FJsonObject>();
			ToolCallReturnValue->SetStringField(FString("returnValue"), FString("null"));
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

	TArray<FString> FToolsetLibraryWrapper::GetToolNames()
	{
		TArray<TObjectPtr<UFunction>> ValidTools = GetValidToolMethodsList();
		TArray<FString> ToolNames;
		for (TObjectPtr<UFunction> FuncPtr : ValidTools)
		{
			ToolNames.Add(FuncPtr->GetName());
		}
		return ToolNames;
	}

	bool FToolsetLibraryWrapper::HasValidTools()
	{
		return !Tools.IsEmpty();
	}

	TArray<TObjectPtr<UFunction>> FToolsetLibraryWrapper::GetValidToolMethodsList() const
	{
		TArray<TObjectPtr<UFunction>> ValidTools;
		TStrongObjectPtr<UClass> Toolset = ToolsetClass.Pin();
		if (!Toolset)
		{
			return ValidTools;
		}

		for (TFieldIterator<UFunction> FuncIt(Toolset.Get(), EFieldIterationFlags::None); FuncIt; ++FuncIt)
		{
			TObjectPtr<UFunction> Function = *FuncIt;
			if (Function)
			{
				bool bValidFunction = true;

				// Skip functions marked as for internal use only.
				if (Function->HasMetaData(TEXT("BlueprintInternalUseOnly")))
				{
					bValidFunction = false;
				}

				// Skip functions unless they are public and static.
				if (!Function->HasAllFunctionFlags(FUNC_Public | FUNC_Static))
				{
					bValidFunction = false;
				}

				if (bValidFunction)
				{
					ValidTools.Add(Function);
				}
			}
		}
		return ValidTools;
	}
}
