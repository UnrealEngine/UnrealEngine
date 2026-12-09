// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TSignal.h"

#include "Templates/Invoke.h"
#include "Templates/Tuple.h"

#include <type_traits>

namespace UE::Signals
{

/**
 * A computed signal wraps a computation delegate that outputs the value.
 * When a value is computed, any signals accessed from within the delegate are automatically
 * subscribed to by this signal (@see FBaseSignal). If any of these signals send an invalidation message, the
 * computed signal will invalidate itself.
 * 
 * Subscription to dependent signals is discovered by calling Get(). That means that if control flow of the
 * computation delegate skips a block containing signals, those signals will _not_ invalidate the computed signal.
 * 
 * For example:
 * ```
 *	auto MyComputedSignal = ComputedLambda([A, B, C]
 *	{
 *		if (A->Get())
 *		{
 *			return B->Get();
 *		}
 *		return C->Get();
 *	})
 * ```
 * In the above example, the computed signal will always depend on `A`, but only depend on `B` or `C` depending
 * on the state of `A`. If `A` is true, a change to `C` will not invalidate the computed signal, but a change
 * to `B` will.
 * 
 * The result of the computation delegate is cached.
 * The delegate is only executed when a dependency is invalidated and Get() is called.
 */
template<typename ObjectType>
class TComputedSignal : public TSignal<ObjectType>
{
public:
	using FPtr = TSharedPtr<TComputedSignal<ObjectType>>;
	using FValue = TSignal<ObjectType>::FValue;
	DECLARE_DELEGATE_RetVal(FValue, FComputeEvent);

	virtual ~TComputedSignal()
	{
		StopTrackingChange();
	}

	TComputedSignal(FComputeEvent&& OnComputeValue)
		: ComputeEvent(MoveTemp(OnComputeValue))
	{
	}

protected:

	void SetDirty()
	{
		bIsDirty = true;
		StopTrackingChange();
		this->SendChangeMessage();
	}

	void TrackSignalChange(Private::FCapturedSignals&& InSignalsToTrack)
	{
		if (!TrackedSignals.IsEmpty())
		{
			StopTrackingChange();
		}

		TrackedSignals.Reserve(InSignalsToTrack.Num());

		for (const FBaseSignal::FPtr& BaseSignalPtr : InSignalsToTrack)
		{
			FDelegateHandle Handle = BaseSignalPtr->Subscribe(FCallback::CreateSP(this, &TComputedSignal<ObjectType>::SetDirty));
			TrackedSignals.Emplace(Handle, BaseSignalPtr);
		}
	}

	void StopTrackingChange()
	{
		for (const TPair<FDelegateHandle, TWeakPtr<FBaseSignal>>& Pair : TrackedSignals)
		{
			if (FBaseSignal::FPtr Signal = Pair.Value.Pin())
			{
				Signal->Unsubscribe(Pair.Key);
			}
		}

		TrackedSignals.Empty();
	}

	virtual void OnValueGet() override
	{
		FBaseSignal::OnValueGet();
		if (bIsDirty)
		{
			bIsDirty = false;
			// Do not notify of a change only the dirty should send those
			this->template SetValue<false>(ComputeValue());
		}
	}

	FValue ComputeValue()
	{
		if (ComputeEvent.IsBound())
		{
			FBaseSignal::FTrackSignalGetOnScope Scope(FBaseSignal::FTrackSignalGetOnScope::FOnScopeEnd::CreateSP(this, &TComputedSignal<ObjectType>::TrackSignalChange));
			return ComputeEvent.Execute();
		}

		return {};
	}



private:
	bool bIsDirty = true;
	FComputeEvent ComputeEvent;
	TArray<TPair<FDelegateHandle, TWeakPtr<FBaseSignal>>> TrackedSignals;
};

/**
 * A convenience function for creating a new computed signal from a lambda.
 * Lambdas returning UObject or IInterface pointers create a signal of the pointee type, e.g. a lambda returning UFoo* creates a TComputedSignal<UFoo>.
 */
template<typename LambdaType>
TComputedSignal<TSignalObjectType_T<typename std::remove_reference<TInvokeResult_T<LambdaType&>>::type>>::FPtr ComputedLambda(LambdaType&& InFunction)
{
	using FValueType = std::remove_reference_t<TInvokeResult_T<LambdaType&>>;
	using FSignal = TComputedSignal<TSignalObjectType_T<FValueType>>;
	return MakeShared<FSignal>(FSignal::FComputeEvent::CreateLambda(InFunction));
}

using FComputedBool = TComputedSignal<bool>;

}

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include "Templates/RemoveReference_DeprecatedIncludeOrder.h"
#endif
