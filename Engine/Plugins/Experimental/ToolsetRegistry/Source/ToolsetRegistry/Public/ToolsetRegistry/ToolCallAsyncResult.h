// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <atomic>

#include "Async/Mutex.h"
#include "Containers/UnrealString.h"
#include "Delegates/DelegateCombinations.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/NotNull.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/SubclassOf.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UnrealType.h"

#include "ToolCallAsyncResult.generated.h"

#define UE_API TOOLSETREGISTRY_API

namespace UE::Tasks {

class FCancellationToken;

}

namespace UE::ToolsetRegistry
{
	/// Producer side of a tool call's cancellation flag, one per unit of work the user can
	/// stop. Shared so that every token derived from it keeps the flag alive; trip it with
	/// Source->Cancel().
	using FToolCancellationSource = TSharedRef<UE::Tasks::FCancellationToken>;

	/// Read-only handle a running tool polls for cancellation. Converts from a source.
	using FToolCancellationToken = TSharedPtr<const UE::Tasks::FCancellationToken>;
}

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

	/// Install the cooperative cancellation token for the tool call that produced this result.
	///
	/// A result only ever *observes* cancellation. The source stays with whoever owns the returned
	/// result.
	///
	/// @param InCancellationToken The call's token. A null token installs nothing and leaves the
	///   result installable, so IsCanceled() keeps returning false.
	///
	/// @note Game thread only, and only once per result. A tool may already be polling
	///   IsCanceled() from a worker by the time this runs, so a second install is refused rather
	///   than overwriting a token that is being read.
	UE_API void SetCancellationToken(
		UE::ToolsetRegistry::FToolCancellationToken InCancellationToken);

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

	// Guards installing CancellationToken, and the copy GetCancellationToken() hands out.
	mutable UE::FMutex TokenLock;

	// The tool call's token, or null when the call is not cancellable. Non-null *is* "installed":
	// SetCancellationToken refuses a null token, so there is no separate flag to keep in sync.
	UE::ToolsetRegistry::FToolCancellationToken CancellationToken;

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
