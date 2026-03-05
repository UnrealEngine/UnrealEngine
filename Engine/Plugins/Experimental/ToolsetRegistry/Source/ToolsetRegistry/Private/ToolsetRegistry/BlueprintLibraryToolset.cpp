// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/BlueprintLibraryToolset.h"

#include "Async/Future.h"
#include "Blueprint/BlueprintExceptionInfo.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Misc/CoreMisc.h"
#include "Misc/Optional.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/UnrealTemplate.h"

#include "ToolsetRegistry/DelegateHandle.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/JsonValueOrError.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/ObjectFunctionToolCall.h"
#include "ToolsetRegistry/ToolsetJson.h"
#include "ToolsetRegistry/ValueOrErrorFuture.h"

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
							this, &FToolCallScriptExceptionHandler::OnScriptException))),
				  RuntimeScriptExceptionHandle(
					[this](ELogVerbosity::Type Verbosity, const TCHAR* ExceptionMessage, const TCHAR* StackMessage)
					{
						AddToExceptionMessage(FString(ExceptionMessage));

						// Also log to console to make more obvious to tool developers.
						UE_LOG(LogToolsetRegistry, Warning, TEXT("Error running tool:\n%s"), ExceptionMessage);
					})
			{}

			~FToolCallScriptExceptionHandler() = default;

			// Track script exceptions raised by UKismetSystemLibrary::RaiseScriptError or
			// FBlueprintCoreDelegates::ThrowScriptException via FBlueprintCoreDelegates::OnScriptException
			// and copy into local storage.
			void OnScriptException(
				const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info)
			{
				TOptional<FString> ErrorMessage = GetBlueprintExceptionMessage(Info, StackFrame);
				if (ErrorMessage.IsSet())
				{
					AddToExceptionMessage(ErrorMessage.GetValue());
				}
			}

			FString GetException() const
			{
				return ScriptException;
			}

		  private:
			FString GetBackupExceptionMessage(const FString& ExceptionType, const FFrame& StackFrame)
			{
				// Generate as useful a message as we can if the exception didn't provide one.
				FString FallbackExceptionMessage;
				if (StackFrame.PreviousTrackingFrame &&
					StackFrame.PreviousTrackingFrame->Object &&
					StackFrame.PreviousTrackingFrame->Node)
				{
					FallbackExceptionMessage = FString::Printf(
						TEXT("%s in %s.%s"), *ExceptionType,
						*StackFrame.PreviousTrackingFrame->Object->GetName(),
						*StackFrame.PreviousTrackingFrame->Node->GetName());
				}
				else
				{
					FallbackExceptionMessage = ExceptionType;
				}
				return FallbackExceptionMessage;
			}

			TOptional<FString> GetBlueprintExceptionMessage(const FBlueprintExceptionInfo& Info, const FFrame& StackFrame)
			{
				TOptional<FString> ExceptionMessage;
				switch (Info.GetType())
				{
					// Ignore breakpoints & tracepoints.
					case EBlueprintExceptionType::Breakpoint:
						// Ignore and fall through
					case EBlueprintExceptionType::Tracepoint:
						// Ignore and fall through
					case EBlueprintExceptionType::WireTracepoint:
						// Return unset message, to be ignored.
						break;
					case EBlueprintExceptionType::AccessViolation:
						ExceptionMessage = Info.GetDescription().IsEmpty() ?
							GetBackupExceptionMessage(TEXT("AccessViolation"), StackFrame) :
							Info.GetDescription().ToString();
						break;
					case EBlueprintExceptionType::InfiniteLoop:
						ExceptionMessage = Info.GetDescription().IsEmpty() ?
							GetBackupExceptionMessage(TEXT("InfiniteLoop"), StackFrame) :
							Info.GetDescription().ToString();
						break;
					case EBlueprintExceptionType::NonFatalError:
						ExceptionMessage = Info.GetDescription().IsEmpty() ?
							GetBackupExceptionMessage(TEXT("NonFatalError"), StackFrame) :
							Info.GetDescription().ToString();
						break;
					case EBlueprintExceptionType::FatalError:
						ExceptionMessage = Info.GetDescription().IsEmpty() ?
							GetBackupExceptionMessage(TEXT("FatalError"), StackFrame) :
							Info.GetDescription().ToString();
						break;
					case EBlueprintExceptionType::AbortExecution:
						ExceptionMessage = Info.GetDescription().IsEmpty() ?
							GetBackupExceptionMessage(TEXT("AbortExecution"), StackFrame) :
							Info.GetDescription().ToString();
						break;
					case EBlueprintExceptionType::UserRaisedError:
						ExceptionMessage = Info.GetDescription().IsEmpty() ?
							GetBackupExceptionMessage(TEXT("UserRaisedError"), StackFrame) :
							Info.GetDescription().ToString();
						break;
					default:
						checkNoEntry();
						break;
				}
				return ExceptionMessage;
			}

			void AddToExceptionMessage(const FString& NewMessage)
			{
				if (NewMessage.IsEmpty())
				{
					return;
				}
				else if (ScriptException.IsEmpty())
				{
					ScriptException = NewMessage;
				}
				else
				{
					ScriptException += FString::Printf(TEXT("\n%s"), *NewMessage);
				}
			}

			// Handler for FBlueprintCoreDelegates::OnScriptException
			FDelegateHandleRaii ScriptExceptionHandle;
			// Handler for FScriptExceptionHandler
			FScopedScriptExceptionHandler RuntimeScriptExceptionHandle;
			// Raised script exception message.
			FString ScriptException;
		};
	}

	FBlueprintLibraryToolset::FBlueprintLibraryToolset(UClass* LibraryClass) :
		ToolsetClass(LibraryClass)
	{
		GenerateToolCallObjects();
		ToolsetName = ToolsetClass.Pin()
			? FBlueprintLibraryToolset::GetToolsetClassName(LibraryClass) : FString();
	}

	FString FBlueprintLibraryToolset::GetToolsetJsonSchema() const
	{
		TSharedPtr<FJsonObject> Schema = GenerateSchema();
		return UE::ToolsetRegistry ::Internal::JsonToString(Schema.ToSharedRef());
	}

	TSharedPtr<FJsonObject> FBlueprintLibraryToolset::GenerateSchema() const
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

			TSharedPtr<FJsonObject> ToolEntry =
				UE::ToolsetRegistry::Internal::ToolsetJson::StructToJsonSchema(Function);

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

			ToolsArray.Add(MakeShared<FJsonValueObject>(ToolEntry));
		}
		Schema->SetArrayField(FString(TEXT("tools")), ToolsArray);
		return Schema;
	}

	void FBlueprintLibraryToolset::GenerateToolCallObjects()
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
			Tools.Add(
				Function->GetName(),
				FObjectFunctionToolCall::Create(
					TNotNull<UObject*>(Toolset.Get()), TNotNull<UFunction*>(Function)));
		}
	}

	TFuture<TValueOrError<FString, FString>> FBlueprintLibraryToolset::ExecuteTool(
		const FString& ToolName, const FString& JsonInput)
	{
		using namespace UE::ToolsetRegistry::Internal;

		TStrongObjectPtr<UClass> Toolset = ToolsetClass.Pin();
		if (!Toolset)
		{
			return FStringValueOrErrorFuture::MakeError(TEXT("Invalid Toolset Class"));
		}

		TSharedPtr<FObjectFunctionToolCall>* ToolCallPtr = Tools.Find(ToolName);
		if (!ToolCallPtr)
		{
			return FStringValueOrErrorFuture::MakeError(
				FString::Printf(TEXT("Unknown tool %s"), *ToolName));
		}

		TSharedPtr<FObjectFunctionToolCall> ToolCall = *ToolCallPtr;
		check(ToolCall);

		FObjectFunctionToolCall::FFunctionInputParamsJson JsonParams;
		JsonParams.Set<FString>(JsonInput);

		// Capture script errors raised by the tool during execution. Note: script errors raised by
		// tools running outside of the game thread will not be captured correctly.
		auto ExceptionHandler = MakeShared<FToolCallScriptExceptionHandler>();
		ensureAlways(IsInGameThread());

		FString ToolNameCopy = ToolName;
		return ToolCall->Execute(JsonParams).Next(
			[
				Toolset,  // Capture to keep alive.
				ToolCall = ToolCall,
				ExceptionHandler = ExceptionHandler,
				ToolNameCopy = ToolNameCopy
			](FJsonValueOrError&& ToolCallResult) -> TValueOrError<FString, FString>
			{
				ensureAlways(IsInGameThread());
				if (ToolCallResult.HasError())
				{
					return MakeError(ToolCallResult.StealError());
				}
				else if (
					FString ScriptException = ExceptionHandler->GetException();
					!ScriptException.IsEmpty())
				{
					// If the tool raised an error, return that.
					return MakeError(MoveTemp(ScriptException));
				}
				check(ToolCallResult.HasValue());
				TSharedPtr<FJsonValue> ResultValue = ToolCallResult.StealValue();
				if (!ResultValue.IsValid())
				{
					return MakeError(
						FString::Printf(
							TEXT("Unable to serialize result from executing tool %s"),
							*ToolNameCopy));
				}
				return MakeValue(
					UE::ToolsetRegistry::Internal::JsonToString(ResultValue.ToSharedRef()));
			});

	}

	TArray<FString> FBlueprintLibraryToolset::GetToolNames()
	{
		TArray<TObjectPtr<UFunction>> ValidTools = GetValidToolMethodsList();
		TArray<FString> ToolNames;
		for (TObjectPtr<UFunction> FuncPtr : ValidTools)
		{
			ToolNames.Add(FuncPtr->GetName());
		}
		return ToolNames;
	}

	bool FBlueprintLibraryToolset::HasValidTools()
	{
		return !Tools.IsEmpty();
	}

	TArray<TObjectPtr<UFunction>> FBlueprintLibraryToolset::GetValidToolMethodsList() const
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

	/*static*/ FString FBlueprintLibraryToolset::GetToolsetClassName(UClass* InClass)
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
