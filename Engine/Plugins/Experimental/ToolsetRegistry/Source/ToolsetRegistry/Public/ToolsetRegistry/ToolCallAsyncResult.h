// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <atomic>

#include "Containers/UnrealString.h"
#include "Delegates/DelegateCombinations.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/NotNull.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/SubclassOf.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UnrealType.h"

#include "ToolsetRegistry/ToolCallContext.h"
#include "ToolsetRegistry/TransactionBufferOverride.h"

#include "ToolCallAsyncResult.generated.h"

#define UE_API TOOLSETREGISTRY_API

/// Notified when an async tool call completes successfully or with an error.
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FToolCallAsyncResultCompleted,
	UToolCallAsyncResult*, Result);

/// Base class for an asynchronous tool call result that is analogous to a promise.
///
/// Asynchronous tools should *not* use this base class directly, instead they should use an 
/// either define or use an existing derivative of this base class for asynchronous results.
///
/// Asynchronous tools return derivatives of this class to indicate a pending result.
/// When an asynchronous tool completes its operation it should perform one of the following
/// operations:
/// * If successful, use MaybeBroadcastSuccessfulCompletion() from the derived class
///   - ideally implemented in a method called `SetValue` - to notify listeners of the
///   `OnCompleted` delegate, set bIsComplete to true and set the result's value.
/// * If an error occurs, use SetError() to set the `Error` property, set bIsComplete to true
///    and notify listeners of the `OnCompleted` delegate.
///
UCLASS(BlueprintType, Blueprintable, MinimalAPI)
class UToolCallAsyncResult : public UObject
{
	GENERATED_BODY()

public:
	/// Whether the associated tool call is complete and the result via Value and GetValueAsJson()
	/// or Error are available to read.
	///
	/// @warning Do *not* set this from C++ instead use SetError() or SetValue() if implemented by
	/// the subclass.
	UPROPERTY(BlueprintReadOnly, Category = "ToolsetRegistry")
	bool bIsComplete = false;

	/// Notified when the tool call is completes successfully or with an error.
	UPROPERTY(BlueprintAssignable, Category = "ToolsetRegistry")
	FToolCallAsyncResultCompleted OnCompleted;

	/// If this is an non-empty string, an error occurred while executing the tool that returned
	/// this instance. An empty string indicates either no error occurred or the associated tool
	/// call is not complete.
	/// 
	/// @warning Do *not* set this from C++ instead use SetError() or SetValue() if implemented by
	/// the subclass.
	UPROPERTY(BlueprintReadOnly, Category = "ToolsetRegistry")
	FString Error;

	/// Get the JSON representation of the Value. If the associated tool call is not complete or an
	/// error occurred, this returns an empty string.
	UFUNCTION(BlueprintCallable, Category = "ToolsetRegistry")
	UE_API FString GetValueAsJsonString() const;

	/// Get the JSON representation of the Value. If the associated tool call is not complete or an
	/// error occurred, this returns an empty (null) shared pointer.
	UE_API virtual TSharedPtr<FJsonValue> GetValueAsJson() const;

	/// Complete this result with an error and notify listeners of OnCompleted.
	///
	/// @returns true the result was completed with the error, false otherwise.
	///
	/// @note This is thread safe, the Error property will always be updated and OnCompleted
	/// will be signaled on the main thread.
	UFUNCTION(BlueprintCallable, Category = "ToolsetRegistry")
	UE_API bool SetError(const FString& InError);

	/// Broadcast to subscribers of the OnCompleted delegate if the result is already complete.
	///
	/// This *must* be called after subscribing to OnCompleted to ensure an event receives a
	/// notification when the result is already complete.
	///
	/// @returns true if the result was complete, false otherwise.
	///
	/// @note This is thread safe, OnCompleted will always be signaled on the main thread.
	///
	/// @remark Ideally we would override subscription methods for the OnCompleted delegate
	/// and notify subscribers there but unfortunately that isn't possible.
	UFUNCTION(BlueprintCallable, Category = "ToolsetRegistry")
	UE_API bool BroadcastOnCompletedIfComplete();

	/// Install the dispatching context for the tool call that produced this result.
	///
	/// @param InContext The call's context, or unset when the dispatcher has none to give.
	///
	/// @note Game thread only, may only be called at most once per result.
	UE_API void SetToolCallContext(TOptional<UE::ToolsetRegistry::FToolCallContext> InContext);

	/// Identity of the call that produced this result.
	///
	/// @returns The installed id, or an empty string when no context has been installed.
	UFUNCTION(BlueprintCallable, Category = "ToolsetRegistry")
	UE_API FString GetToolCallId() const;

	/// The context installed on this result.
	///
	/// @returns The installed context, or null when no dispatch installed one. Valid for this
	///   result's lifetime and never mutated after installation, so it is safe to read from any
	///   thread.
	UE_API const UE::ToolsetRegistry::FToolCallContext* GetToolCallContext() const;

	/// The token installed on this result.
	///
	/// @returns The installed token, or a null token when none has been installed. Handing it out
	///   grants no new authority: the token is const, so a holder can only poll it.
	UE_API UE::ToolsetRegistry::FToolCancellationToken GetCancellationToken() const;

	/// Whether cancellation has been requested for the tool call that produced this result.
	///
	/// @returns true once an installed token's source has been canceled; false when no token is
	///   installed or no cancellation has been requested.
	UFUNCTION(BlueprintCallable, Category = "ToolsetRegistry")
	UE_API bool IsCanceled() const;

	/// Install this call's capture buffer for one step of the tool's work.
	///
	/// @returns true if this call opened a step and must close it with EndCaptureStep; false if
	///   there was nothing to open, because the call has no buffer to capture into or because a
	///   step is already open.
	///
	/// @note Game thread only.
	UFUNCTION(BlueprintCallable, Category = "ToolsetRegistry")
	UE_API bool BeginCaptureStep();

	/// Take this call's capture buffer back out, ending the step BeginCaptureStep opened.
	///
	/// Only end a step that BeginCaptureStep opened for you: a false return can mean an
	/// outer caller's step is already open, and ending that one leaves its remaining work
	/// uncaptured. Ending with no step open does nothing.
	///
	/// @note Game thread only.
	UFUNCTION(BlueprintCallable, Category = "ToolsetRegistry")
	UE_API void EndCaptureStep();

protected:
	/// Broadcast that the result is complete if it hasn't already been completed.
	///
	/// @returns true if the broadcast was executed or scheduled, false otherwise.
	///
	/// @note To make this thread safe, if this isn't called on the main thread, SetFinalState 
	/// will not be called until the next main thread update so be careful that SetFinalState does
	/// not reference any data on the stack.
	UE_API bool MaybeBroadcastCompletion(TFunction<void()>&& SetFinalState);

	/// Broadcast a successful completion with a value.
	///
	/// @returns true if the broadcast was executed or scheduled, false otherwise.
	///
	/// @note: InValue must be movable, as ValueToSet must be set on the main thread.
	template<typename ValueT>
	bool MaybeBroadcastSuccessfulCompletion(ValueT&& InValue, ValueT& ValueToSet)
	{
		return MaybeBroadcastCompletion(
			[InValue = MoveTemp(InValue), &ValueToSet]() mutable -> void
			{
				ValueToSet = MoveTemp(InValue);
			});
	}

	/// Broadcast a successful completion while setting no value.
	///
	/// Do *not* use this from C++ use, MaybeBroadcastCompletion() or
	/// MaybeBroadcastSuccessfulCompletion() instead to ensure a value is always set on
	/// successful completion.
	///
	/// This *should only* be used by Blueprints or Python subclasses to complete a result
	/// after setting the object's Value property.
	///
	/// @returns true if the broadcast was executed or scheduled, false otherwise.
	UFUNCTION(BlueprintCallable, Category = "ToolsetRegistry")
	UE_API bool MaybeBroadcastCompletionWithNoValue();

private:

	// Broadcast OnCompleted and clear all listeners from the delegate.
	void BroadcastOnCompleted();

private:
	// Lifecycle of this result's one completion. Claimed by the first completer from any thread;
	// promoted to Published by the game thread once the final state has been written. The two
	// states are distinct because a claimed result has neither Error nor Value set yet, so
	// treating it as complete resolves subscribers with an empty success.
	enum class ECompletionState : uint8
	{
		Unclaimed,
		Claimed,
		Published,
	};
	std::atomic<ECompletionState> CompletionState{ECompletionState::Unclaimed};

	// The dispatching call's context. Written once on the game thread, then immutable.
	UE::ToolsetRegistry::FToolCallContext ToolCallContext;

	// Publishes ToolCallContext. Stored with release after its fields are written and loaded
	// with acquire, so a worker polling IsCanceled() either sees no context or sees one that
	// is finished being written - no lock, and nothing to allocate.
	std::atomic<bool> bToolCallContextInstalled{false};

#if WITH_EDITOR
	// The redirect held for the duration of one of the tool's steps, set between
	// BeginCaptureStep and EndCaptureStep. At most one: a step is a span of game-thread time,
	// and the tool cannot be in two of them at once.
	//
	// Per result rather than per registry, so overlapping calls each capture into their own
	// buffer. A step left open by a driver that never resumed is released with this result.
	TOptional<UE::ToolsetRegistry::FTransactionBufferOverride> CaptureStep;
#endif

public:
	// Get the JSON schema for an async result class' value.
	static TSharedRef<FJsonObject> GetValueJsonSchema(TSubclassOf<UToolCallAsyncResult> Class);

	// Check whether a property references an async result class.
	// Returns the async result UClass if the property is an FObjectProperty whose class
	// derives from UToolCallAsyncResult, nullptr otherwise.
	static UClass* MatchesProperty(TNotNull<const FProperty*> Property);
protected:
	UE_API virtual TSharedRef<FJsonObject> GetValueJsonSchemaImpl() const;
private:
	static FString ValuePropertyName;
};

#undef UE_API
