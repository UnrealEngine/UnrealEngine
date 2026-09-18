// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolCallAsyncResult.h"

#include "Async/UniqueLock.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "UObject/Class.h"

#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/RunOnMainThread.h"
#include "ToolsetRegistry/ToolCallAsyncResultVoid.h"
#include "ToolsetRegistry/ToolsetJson.h"

FString UToolCallAsyncResult::ValuePropertyName = TEXT("Value");

TSharedPtr<FJsonValue> UToolCallAsyncResult::GetValueAsJson() const
{
	if (!bIsComplete || !Error.IsEmpty()) return TSharedPtr<FJsonValue>();

	UClass* Class = GetClass();
	check(Class);
	FProperty* Property = Class->FindPropertyByName(*ValuePropertyName);
	if (!Property)
	{
		UE_LOGF(
			LogToolsetRegistry, Error, "Unable to get Value property from class '%ls'",
			*Class->GetName());
		return TSharedPtr<FJsonValue>();
	}
	// The non-templated FProperty::ContainerVoidPtrToValuePtrInternal() and
	// FProperty::PointerToValuePtr() are not exposed, so manually calculate the offset of
	// the property from the container (UObject) base pointer using the same approach as
	// FProperty::PointerToValuePtr() here.
	const uint8* PropertyValuePointer =
		reinterpret_cast<const uint8*>(this) + Property->GetOffset_ForInternal();
	return UE::ToolsetRegistry::Internal::ToolsetJson::PropertyToJsonData(
		Property, PropertyValuePointer);
}

FString UToolCallAsyncResult::GetValueAsJsonString() const
{
	if (Error.IsEmpty())
	{
		TSharedPtr<FJsonValue> JsonValue = GetValueAsJson();
		if (JsonValue)
		{
			return UE::ToolsetRegistry::Internal::JsonToString(JsonValue.ToSharedRef());
		}
	}
	return TEXT("");
}

bool UToolCallAsyncResult::SetError(const FString& InError)
{
	if (InError.Len() == 0)
	{
		UE_LOGF(
			LogToolsetRegistry, Error,
			"Attempted to complete '%ls' with an empty error!",
			*GetClass()->GetName());
		return false;
	}
	return MaybeBroadcastCompletion(
		[this, CopiedError = InError]() mutable -> void
		{
			this->Error = MoveTemp(CopiedError);
		});
}

bool UToolCallAsyncResult::BroadcastOnCompletedIfComplete()
{
	// During exit-time UObject purge this result may already be destroyed (see MaybeBroadcastCompletion
	// for the full rationale), so taking a TStrongObjectPtr would trip check(Index >= 0) in AddRef.
	if (GExitPurge || IsEngineExitRequested())
	{
		return false;
	}

	bool bAlreadyComplete =
		CompletionState.load(std::memory_order_acquire) == ECompletionState::Published;
	if (bAlreadyComplete)
	{
		TStrongObjectPtr<UToolCallAsyncResult> Result(this);
		UE::ToolsetRegistry::Internal::RunOnMainThread(
			[Result = MoveTemp(Result)]() -> void { Result->BroadcastOnCompleted(); });
	}
	return bAlreadyComplete;
}

bool UToolCallAsyncResult::MaybeBroadcastCompletion(
	TFunction<void()>&& SetFinalState)
{
	// During exit-time UObject purge, this can be reached from ~UToolCallAsyncResultFutureHandler
	// force-completing a still-pending future. The result UObject may already have been destroyed in the
	// same purge pass, so taking a TStrongObjectPtr (which calls UObjectBase::AddRef) would trip
	// check(Index >= 0) in UObjectArray.h. There is also no main-thread pump left to run the deferred
	// broadcast. Skip completion during shutdown.
	if (GExitPurge || IsEngineExitRequested())
	{
		return false;
	}

	ECompletionState Unclaimed = ECompletionState::Unclaimed;
	if (!CompletionState.compare_exchange_strong(
			Unclaimed, ECompletionState::Claimed, std::memory_order_acq_rel))
	{
		UE_LOGF(
			LogToolsetRegistry, Error, "Unable to complete '%ls' more than once",
			*GetClass()->GetName());
		return false;
	}
	TStrongObjectPtr<UToolCallAsyncResult> Result(this);
	UE::ToolsetRegistry::Internal::RunOnMainThread(
		[Result = MoveTemp(Result), SetFinalState = MoveTemp(SetFinalState)]() -> void
		{
			SetFinalState();
			Result->BroadcastOnCompleted();
		});
	return true;
}

bool UToolCallAsyncResult::MaybeBroadcastCompletionWithNoValue()
{
	return MaybeBroadcastCompletion([]() -> void {});
}

void UToolCallAsyncResult::SetToolCallContext(
	TOptional<UE::ToolsetRegistry::FToolCallContext> InContext)
{
	check(IsInGameThread());
	if (!InContext.IsSet())
	{
		return;
	}
	if (bToolCallContextInstalled.load(std::memory_order_relaxed))
	{
		UE_LOGF(
			LogToolsetRegistry, Error,
			"'%ls' already has a tool call context installed, ignoring the second",
			*GetClass()->GetName());
		return;
	}
	ToolCallContext = MoveTemp(*InContext);
	// Release so a worker that sees the flag set also sees the fields written above it.
	bToolCallContextInstalled.store(true, std::memory_order_release);
}

FString UToolCallAsyncResult::GetToolCallId() const
{
	const UE::ToolsetRegistry::FToolCallContext* Context = GetToolCallContext();
	return Context ? Context->ToolCallId : FString();
}

const UE::ToolsetRegistry::FToolCallContext* UToolCallAsyncResult::GetToolCallContext() const
{
	return bToolCallContextInstalled.load(std::memory_order_acquire) ? &ToolCallContext : nullptr;
}

UE::ToolsetRegistry::FToolCancellationToken UToolCallAsyncResult::GetCancellationToken() const
{
	const UE::ToolsetRegistry::FToolCallContext* Context = GetToolCallContext();
	return Context ? Context->CancellationToken : UE::ToolsetRegistry::FToolCancellationToken();
}

bool UToolCallAsyncResult::IsCanceled() const
{
	const UE::ToolsetRegistry::FToolCallContext* Context = GetToolCallContext();
	return Context
		&& Context->CancellationToken.IsValid()
		&& Context->CancellationToken->IsCanceled();
}

bool UToolCallAsyncResult::BeginCaptureStep()
{
#if WITH_EDITOR
	check(IsInGameThread());
	if (CaptureStep.IsSet())
	{
		return false;
	}
	const UE::ToolsetRegistry::FToolCallContext* Context = GetToolCallContext();
	if (!Context)
	{
		UE_LOGF(
			LogToolsetRegistry, Warning,
			"'%ls' was asked for a capture step before a tool call context was installed; "
			"the step runs uncaptured",
			*GetClass()->GetName());
		return false;
	}
	UTransactor* const Buffer = Context->CaptureBuffer.Get();
	if (!Buffer)
	{
		return false;
	}
	CaptureStep.Emplace(Buffer);
	if (!CaptureStep->IsActive())
	{
		// The override reports why it declined; leaving an inactive one set would make the
		// caller pair an end against a redirect that was never installed.
		CaptureStep.Reset();
		return false;
	}
	return true;
#else
	return false;
#endif
}

void UToolCallAsyncResult::EndCaptureStep()
{
#if WITH_EDITOR
	check(IsInGameThread());
	CaptureStep.Reset();
#endif
}

void UToolCallAsyncResult::BroadcastOnCompleted()
{
	ensureAlways(IsInGameThread());
	bIsComplete = true;
	CompletionState.store(ECompletionState::Published, std::memory_order_release);
	OnCompleted.Broadcast(this);
	OnCompleted.Clear();
}

TSharedRef<FJsonObject> UToolCallAsyncResult::GetValueJsonSchemaImpl() const
{
	using namespace UE::ToolsetRegistry::Internal;
	if (FProperty* Property = GetClass()->FindPropertyByName(*ValuePropertyName))
	{
		TSharedPtr<FJsonObject> Schema = ToolsetJson::PropertyToJsonSchema(Property);
		check(Schema.IsValid());
		return Schema.ToSharedRef();
	}
	return UToolCallAsyncResultVoid::GetValueJsonSchema();
}

TSharedRef<FJsonObject> UToolCallAsyncResult::GetValueJsonSchema(
	TSubclassOf<UToolCallAsyncResult> Class)
{
	check(Class);
	const UToolCallAsyncResult* CDO = Cast<UToolCallAsyncResult>(Class->GetDefaultObject());
	check(CDO);
	return CDO->GetValueJsonSchemaImpl();
}

UClass* UToolCallAsyncResult::MatchesProperty(TNotNull<const FProperty*> Property)
{
	TObjectPtr<UClass> Class;
	const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property);
	if (ObjectProperty)
	{
		Class = ObjectProperty->PropertyClass;
		if (!Class->IsChildOf<UToolCallAsyncResult>()) Class = nullptr;
	}
	return Class;
}