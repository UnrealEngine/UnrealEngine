// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BaseSignal.h"

namespace UE::Signals
{

/**
 * An effect operates like a @see TComputedSignal except that it does not return a value.
 * It will automatically be marked dirty and send out subscription notifications for any
 * changes to Signals referenced via TSignal::Get() within the body of its delegate.
 * 
 * Effects are best used to take state from a reactive, signal-based system and integrate
 * that state into standard imperative code.
 * 
 * In general, an Effect that _sets_ other signals is not advised.
 * In a case where many signals need to be joined into a new set of values, consider
 * creating a @see TComputedSignal that outputs a custom struct of the computed values.
 * 
 * This recommendation is mostly for clarity. However, the execution of an Effect is
 * dependent on when its environment decides to compute dirty Effects. Thus, setting a
 * Signal in an Effect will occur at some unknown point in the future. In contrast,
 * a dirtied Computed Signal will broadcast its dirty state to its dependents immediately.
 */
class FEffect : public FBaseSignal
{
public:
	using FPtr = TSharedPtr<FEffect>;
	
	DECLARE_DELEGATE(FEffectEvent);
	
	SIGNALS_API FEffect(FEffectEvent&& InOnEffect);
	SIGNALS_API virtual ~FEffect();
	
	bool IsDirty() const { return bIsDirty; }
	
	/**
	 * Runs the wrapped lambda and track referenced signals.
	 * This does _not_ check dirty state, but will clear it.
	 */
	SIGNALS_API void Compute();
	
private:
	void TrackSignalChange(Private::FCapturedSignals&& InSignalsToTrack);
	void StopTrackingSignals(bool bEmpty);
	void SetDirty();

	bool bIsDirty = true;
	FEffectEvent OnEffect;
	TArray<TPair<FDelegateHandle, TWeakPtr<FBaseSignal>>> TrackedSignals;
};

/** A convenience function for creating a new Effect from a lambda. */
template<typename LambdaType>
FEffect::FPtr EffectLambda(LambdaType&& InFunction)
{
	return MakeShared<FEffect>(FEffect::FEffectEvent::CreateLambda(InFunction));
}

}
