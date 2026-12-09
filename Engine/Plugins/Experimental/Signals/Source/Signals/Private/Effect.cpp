// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Effect.h" 

namespace UE::Signals
{

FEffect::FEffect(FEffectEvent&& InOnEffect)
	: OnEffect(MoveTemp(InOnEffect))
{
}

FEffect::~FEffect()
{
	StopTrackingSignals(true);
}

void FEffect::Compute()
{
	bIsDirty = false;
	if (OnEffect.IsBound())
	{
		FBaseSignal::FTrackSignalGetOnScope Scope(FBaseSignal::FTrackSignalGetOnScope::FOnScopeEnd::CreateSP(this, &FEffect::TrackSignalChange));
		OnEffect.Execute();
	}
}

void FEffect::TrackSignalChange(Private::FCapturedSignals&& InSignalsToTrack)
{
	if (!TrackedSignals.IsEmpty())
	{
		StopTrackingSignals(false);
	}
	
	TrackedSignals.Reserve(InSignalsToTrack.Num());
	
	for (const FBaseSignal::FPtr& BaseSignalPtr : InSignalsToTrack)
	{
		FDelegateHandle Handle = BaseSignalPtr->Subscribe(FCallback::CreateSP(this, &FEffect::SetDirty));
		TrackedSignals.Emplace(Handle, BaseSignalPtr);
	}
}

void FEffect::StopTrackingSignals(bool bEmpty)
{
	for (const TPair<FDelegateHandle, TWeakPtr<FBaseSignal>>& Pair : TrackedSignals)
	{
		if (FBaseSignal::FPtr Signal = Pair.Value.Pin())
		{
			Signal->Unsubscribe(Pair.Key);
		}
	}
	
	if (bEmpty)
	{
		TrackedSignals.Empty();
	}
	else
	{
		TrackedSignals.Reset();
	}
}

void FEffect::SetDirty()
{
	bIsDirty = true;
	StopTrackingSignals(false);
	SendChangeMessage();
}

}
