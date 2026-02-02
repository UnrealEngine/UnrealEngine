// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistryToolset.h"

#include "Async/Future.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "JsonSchema/JsonSchemaGenerator.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"
#include "Blueprint/BlueprintExceptionInfo.h" 
#include "ToolsetRegistryDelegateHandle.h"

#include "ToolsetRegistryToolCall.h"
#include "ToolsetRegistryModule.h"

namespace UE::ToolsetRegistry
{
	namespace
	{
		// Register for tracking of script exceptions for the lifetime of this object.
		class FToolCallScriptExceptionHandler
		{
		  public:
			FToolCallScriptExceptionHandler()
				: ScriptExceptionHandle(
					FDelegateHandleRaii::Create(
						FBlueprintCoreDelegates::OnScriptException,
						FBlueprintCoreDelegates::OnScriptException.AddRaw(
							this, &FToolCallScriptExceptionHandler::OnScriptException)))
			{}
			~FToolCallScriptExceptionHandler() = default;

			// Track script exceptions and copy into local storage.
			void OnScriptException(
				const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info)
			{
				if (Info.GetType() == EBlueprintExceptionType::UserRaisedError)
				{
					ScriptException = Info.GetDescription().ToString();
				}
			}

			FString GetException() const
			{
				return ScriptException;
			}

		  private:
			FDelegateHandleRaii ScriptExceptionHandle;
			FString ScriptException;
		};
	}

	FToolsetLibraryWrapper::FToolsetLibraryWrapper(UClass* LibraryClass) : ToolsetClass(LibraryClass)
	{
		GenerateToolCallObjects();
		ToolsetName = ToolsetClass.Pin() ? FToolsetLibraryWrapper::GetToolsetClassName(LibraryClass) : FString();
	}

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
				LogToolsetRegistry, Warning,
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

			// Modify tool name from "ClassName.FunctionName" to "ToolsetName.FunctionName".
			FString ToolName = ToolEntry->GetStringField(TEXT("name"));
			int32 LastDotIndex;
			// Assert if there is no dot, that would mean schema generation has failed catastrophically.
			if (ensure(ToolName.FindLastChar('.', LastDotIndex)))
			{
				FString FunctionName = ToolName.RightChop(LastDotIndex + 1);
				FString NewToolName = GetToolsetName() + "." + FunctionName;
				ToolEntry->SetStringField(TEXT("name"), *NewToolName);
			}

			// Insert error field into outputSchema, creating it if it doesn't exist.
			TSharedPtr<FJsonObject> OutputSchemaProperties;
			TSharedPtr<FJsonObject> OutputSchema;
			FString OutputSchemaName = TEXT("outputSchema");
			if (!ToolEntry->HasField(OutputSchemaName))
			{
				OutputSchema = MakeShared<FJsonObject>();
				ToolEntry->SetObjectField(OutputSchemaName, OutputSchema);
				OutputSchema->SetStringField(TEXT("type"), TEXT("object"));
				OutputSchemaProperties = MakeShared<FJsonObject>();
				TSharedPtr<FJsonObject> ReturnValueProperty = MakeShared<FJsonObject>();
				ReturnValueProperty->SetField(TEXT("type"), MakeShared<FJsonValueNull>());
				OutputSchemaProperties->SetObjectField(TEXT("returnValue"), ReturnValueProperty);
				OutputSchema->SetObjectField(TEXT("properties"), OutputSchemaProperties);
			}
			else
			{
				OutputSchema = ToolEntry->GetObjectField(OutputSchemaName);
				check(OutputSchema->HasField(TEXT("properties")));
				OutputSchemaProperties = OutputSchema->GetObjectField(TEXT("properties"));
			}

			const FString ErrorFieldName = FString(TEXT("error"));
			if (!OutputSchemaProperties->HasField(ErrorFieldName))
			{
				TSharedPtr<FJsonObject> ErrorProperty = MakeShared<FJsonObject>();
				ErrorProperty->SetStringField(TEXT("type"), TEXT("string"));
				OutputSchemaProperties->SetObjectField(ErrorFieldName, ErrorProperty);
			}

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

		// Capture script errors raised by the tool during execution.  Note: script errors raised by tools
		// running outside of the game thread will not be captured correctly.
		FToolCallScriptExceptionHandler ExceptionHandler;
		ensureAlways(IsInGameThread());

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

		// If the tool raised an error, return that.
		if (FString ScriptException = ExceptionHandler.GetException();
			!ScriptException.IsEmpty())
		{
			ToolCallReturnValue->SetStringField(TEXT("error"), MoveTemp(ScriptException));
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

	/*static*/ FString FToolsetLibraryWrapper::GetToolsetClassName(UClass* InClass)
	{
		FString Name;
		if (InClass == nullptr)
		{
			return Name;
		}
		FString ClassName = InClass->GetName();
		Name = ClassName;
		check(InClass->GetOuter());
		FString PackageName = InClass->GetOuter()->GetName();
		int32 LastSlashIndex;
		FString QualifierName;
		if (ensure(PackageName.FindLastChar('/', LastSlashIndex)))
		{
			// Convert package name like "/Script/ToolsetRegistry" to a shorter qualifier like
			// "ToolsetRegistry".
			QualifierName = PackageName.RightChop(LastSlashIndex + 1);
			if (QualifierName.EndsWith(FString("_PY")))
			{
				// Special handling for Python packages: convert package name like
				// "/ToolsetRegistry/Python/toolset_registry/tests/demo_toolset_PY" as generated by
				// PyUtil::GetGeneratedTypeOuterAndName, to "toolset_registry.tests.demo_toolset".
				TArray<FString> PackageParts;
				PackageName.ParseIntoArray(PackageParts, TEXT("/"));
				int32 PythonPartIndex;
				if (PackageParts.FindLast(TEXT("Python"), PythonPartIndex))
				{
					PackageParts.RemoveAt(0, PythonPartIndex + 1);
				}
				if (int32 ChopIndex = PackageParts.Last().Find(TEXT("_PY")); ChopIndex != INDEX_NONE)
				{
					PackageParts.Last() = PackageParts.Last().Left(ChopIndex);
				}
				QualifierName = FString::Join(PackageParts, TEXT("."));
			}

			Name = QualifierName + "." + ClassName;
		}
		return Name;
	}
}
