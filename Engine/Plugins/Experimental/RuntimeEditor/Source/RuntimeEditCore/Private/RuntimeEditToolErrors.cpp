// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCore/RuntimeEditToolErrors.h"

#include "Blueprint/BlueprintExceptionInfo.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformTLS.h"
#include "Internationalization/Text.h"
#include "Misc/AssertionMacros.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "RuntimeEditCore/RuntimeEditResult.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"
#include "RuntimeEditCoreLog.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Templates/SharedPointer.h"
#include "UObject/Script.h"
#include "UObject/Stack.h"

namespace UE::RuntimeEdit
{
#if WITH_DEV_AUTOMATION_TESTS
	namespace Private
	{
		static thread_local FScopedToolErrorCapture* CurrentToolErrorCapture = nullptr;
	}

	FScopedToolErrorCapture::FScopedToolErrorCapture()
		: Previous(Private::CurrentToolErrorCapture)
		, OpeningThreadId(FPlatformTLS::GetCurrentThreadId())
	{
		Private::CurrentToolErrorCapture = this;
	}

	FScopedToolErrorCapture::~FScopedToolErrorCapture()
	{
		UE_CLOGF(FPlatformTLS::GetCurrentThreadId() != OpeningThreadId, LogRuntimeEdit, Fatal, "FScopedToolErrorCapture closed on another thread than the one that opened it, which would keep pointing at it.");

		if (Private::CurrentToolErrorCapture == this)
		{
			Private::CurrentToolErrorCapture = Previous;
			return;
		}

		ensureMsgf(false, TEXT("FScopedToolErrorCapture closed out of order."));
		Private::CurrentToolErrorCapture = nullptr;
	}

	FScopedToolErrorCapture* FScopedToolErrorCapture::GetCurrent()
	{
		return Private::CurrentToolErrorCapture;
	}

	FString FScopedToolErrorCapture::JoinReasons() const
	{
		TArray<FString> ReasonNames;
		for (const FString& Error : Errors)
		{
			ReasonNames.Add(JoinToolErrorReasons(Error));
		}

		return FString::Join(ReasonNames, TEXT(", "));
	}

	FString JoinToolErrorReasons(const FString& Error)
	{
		TSharedPtr<FJsonObject> Parsed;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Error);
		const TArray<TSharedPtr<FJsonValue>>* Refusals = nullptr;
		if (!FJsonSerializer::Deserialize(Reader, Parsed) || !Parsed.IsValid() || !Parsed->TryGetArrayField(TEXT("refusals"), Refusals))
		{
			return TEXT("<not json>");
		}

		TArray<FString> ReasonNames;
		for (const TSharedPtr<FJsonValue>& Refusal : *Refusals)
		{
			FString Reason;
			if (Refusal.IsValid() && Refusal->Type == EJson::Object && Refusal->AsObject()->TryGetStringField(TEXT("reason"), Reason))
			{
				ReasonNames.Add(MoveTemp(Reason));
			}
		}

		return FString::Join(ReasonNames, TEXT(", "));
	}
#endif

	FString MakeToolErrorJson(const FString& Message, TConstArrayView<FToolRefusal> Refusals)
	{
		const TSharedRef<FJsonObject> Error = MakeShared<FJsonObject>();
		Error->SetStringField(TEXT("message"), Message);

		TArray<TSharedPtr<FJsonValue>> RefusalValues;
		RefusalValues.Reserve(Refusals.Num());
		for (const FToolRefusal& Refusal : Refusals)
		{
			ensureMsgf(!Refusal.Reason.IsNone(), TEXT("Tool refusal without a reason: %s"), *Refusal.Message);

			const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
			Entry->SetStringField(TEXT("reason"), Refusal.Reason.ToString().ToLower());
			Entry->SetStringField(TEXT("message"), Refusal.Message);
			if (!Refusal.Target.IsEmpty())
			{
				Entry->SetStringField(TEXT("target"), Refusal.Target);
			}

			RefusalValues.Add(MakeShared<FJsonValueObject>(Entry));
		}

		Error->SetArrayField(TEXT("refusals"), MoveTemp(RefusalValues));

		FString Serialized;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Serialized);
		FJsonSerializer::Serialize(Error, Writer);
		return Serialized;
	}

	FString MakeToolErrorJson(const FToolRefusal& Refusal)
	{
		return MakeToolErrorJson(Refusal.Message, MakeArrayView(&Refusal, 1));
	}

	TArray<FToolRefusal> MakeToolRefusals(TConstArrayView<FRuntimeEditRefusal> Refusals)
	{
		TArray<FToolRefusal> ToolRefusals;
		ToolRefusals.Reserve(Refusals.Num());
		for (const FRuntimeEditRefusal& Refusal : Refusals)
		{
			ToolRefusals.Add(FToolRefusal{ Refusal.Reason, Refusal.Message, Refusal.Target.Id });
		}

		return ToolRefusals;
	}

	namespace Private
	{
		static void RaiseToolError(const FString& Error)
		{
#if WITH_DEV_AUTOMATION_TESTS
			if (FScopedToolErrorCapture* Capture = FScopedToolErrorCapture::GetCurrent())
			{
				Capture->Add(Error);
				return;
			}
#endif

			FFrame* Stack = FFrame::GetThreadLocalTopStackFrame();
			if (Stack && IsInGameThread())
			{
				const FBlueprintExceptionInfo Exception(EBlueprintExceptionType::UserRaisedError, FText::FromString(Error));
				FBlueprintCoreDelegates::ThrowScriptException(Stack->Object, *Stack, Exception);
			}
			else
			{
				UE_LOGF(LogRuntimeEdit, Error, "Tool error outside a script call on the game thread: %ls", *Error);
			}
		}
	}

	void RaiseToolRefusals(const FString& Message, TConstArrayView<FToolRefusal> Refusals)
	{
		Private::RaiseToolError(MakeToolErrorJson(Message, Refusals));
	}

	void RaiseToolRefusal(const FToolRefusal& Refusal)
	{
		Private::RaiseToolError(MakeToolErrorJson(Refusal));
	}
}
