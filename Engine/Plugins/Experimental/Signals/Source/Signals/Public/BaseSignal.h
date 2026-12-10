// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include "Templates/SharedPointer.h"

#include "Delegates/Delegate.h"

namespace UE::Signals
{
	class FBaseSignal;

namespace Private
{
	using FCapturedSignals = TSet<TSharedPtr<FBaseSignal>, DefaultKeyFuncs<TSharedPtr<FBaseSignal>>, TInlineSetAllocator<8>>;
}

DECLARE_MULTICAST_DELEGATE(FSignalEvent);
using FCallback = FSignalEvent::FDelegate;

// Used to keep some of the logic powering the signal internal to the module
class FBaseSignal : public TSharedFromThis<FBaseSignal>
{
public: 
	using FPtr = TSharedPtr<FBaseSignal>;

	/** Add a delegate callback that will be called whenever this signal has its value set. */
	FDelegateHandle Subscribe(const FSignalEvent::FDelegate& Callback)
	{
		return OnChanged.Add(Callback);
	}

	/** Add a delegate callback that will be called whenever this signal has its value set. */
	FDelegateHandle Subscribe(FSignalEvent::FDelegate&& Callback)
	{
		return OnChanged.Add(Callback);
	}

	/** Add a lambda callback that will be called whenever this signal has its value set. */
	template<typename LambdaType, typename... PayloadTypes>
	inline FDelegateHandle SubscribeLambda(LambdaType&& InCallable, PayloadTypes&&... InputPayload)
	{
		return Subscribe(FSignalEvent::FDelegate::CreateLambda(Forward<LambdaType>(InCallable), Forward<PayloadTypes>(InputPayload)...));
	}

	/**
	 * Remove a previously subscribed delegate.
	 * @return True if a delegate keyed to the provided handle was found and removed. False otherwise.
	 * 
	 */
	bool Unsubscribe(const FDelegateHandle& Handle)
	{
		return OnChanged.Remove(Handle);
	}

	/**
	 * Remove all delegates attached to the provided object.
	 * @return The number of delegates removed.
	 */
	int32 UnsubscribeAll(const void* UserObject)
	{
		return OnChanged.RemoveAll(UserObject);
	}

protected:
	void SendChangeMessage()
	{
		OnChanged.Broadcast();
	}


	FBaseSignal() = default;
	FBaseSignal(const FBaseSignal&) = default;
	FBaseSignal(FBaseSignal&&) = default;
	FBaseSignal& operator=(const FBaseSignal&) = default;
	FBaseSignal& operator=(FBaseSignal&&) = default;
	virtual ~FBaseSignal() = default;

	SIGNALS_API virtual void OnValueGet();

	struct FTrackSignalGetOnScope
	{
	public:
		DECLARE_DELEGATE_OneParam(FOnScopeEnd, Private::FCapturedSignals&&);

		SIGNALS_API FTrackSignalGetOnScope(FOnScopeEnd&& InCallback);
		SIGNALS_API ~FTrackSignalGetOnScope();


		FTrackSignalGetOnScope(FTrackSignalGetOnScope&&) = default;
		FTrackSignalGetOnScope& operator=(FTrackSignalGetOnScope&&) = default;

		FTrackSignalGetOnScope(const FTrackSignalGetOnScope&) = delete;
		FTrackSignalGetOnScope& operator=(const FTrackSignalGetOnScope&) = delete;

	private:
		FOnScopeEnd Callback;
		Private::FCapturedSignals CapturedSignals;
	};

private:
	FSignalEvent OnChanged;
};

/**
 * Signals read while this scope is alive are not tracked by the enclosing Computed Signal or Effect.
 * Signals computed within the scope still track their own dependencies.
 * Useful for calling into imperative code from an Effect without that code's reads becoming dependencies of the Effect.
 * 
 * For example:
 * ```
 *	EffectLambda([]
 *	{
 *		if (MySignal.Get()) // Becomes a dependency of the effect
 *		{
 *			FUntrackScope Untracked;
 *			const auto Foo = OtherSignal.Get(); // Not a tracked dependency
 *			...
 *		}
 *	})
 * ```
 */
struct [[nodiscard]] SIGNALS_API FUntrackScope
{
public:
	FUntrackScope();
	~FUntrackScope();

	FUntrackScope(const FUntrackScope&) = delete;
	FUntrackScope(FUntrackScope&&) = delete;
	FUntrackScope& operator=(const FUntrackScope&) = delete;
	FUntrackScope& operator=(FUntrackScope&&) = delete;
};



}