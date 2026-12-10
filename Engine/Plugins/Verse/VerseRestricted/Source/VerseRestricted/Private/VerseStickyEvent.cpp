// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseStickyEvent.h"
#include "VerseTask.h"
#include "VerseVM/VVMCoroutine.h"

#include "AutoRTFM.h"
#include "VerseEvent.h"

//=================================================================================================
// sticky_event methods
//=================================================================================================

//-------------------------------------------------------------------------------------------------
TOptional<EVerseTrue> verse::sticky_event::IsSignaled()
{
	return bSignaled? TOptional{EVerseTrue::Value} : NullOpt;
}

//-------------------------------------------------------------------------------------------------
void verse::sticky_event::ClearSignal()
{
#if UE_AUTORTFM
	// This API requires us to be closed if we are running under transactions, so we
	// are checking that either we are closed, or someone has explicitly disabled
	// AutoRTFM are runtime (which would mean we are never closed!). This check is
	// purely to catch the incorrect code case whereby we are running under transactions
	// but we accidentally try and mess with events in the open which we would then not
	// automatically rollback.
	ensure(AutoRTFM::IsClosed() || !AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled());
#endif

	bSignaled = false;
}

//-------------------------------------------------------------------------------------------------
FVerseResult verse::sticky_event::Await(TVerseCall<FVerseValue> Call)
{
	// Return immediately if event is already raised
	if (bSignaled)
	{
		return Call.Return(FExecutionContext::GetActiveContext(), SignalArg);
	}

	return Super::Await(MoveTemp(Call));
}

//-------------------------------------------------------------------------------------------------
void verse::sticky_event::Signal(FVerseValue const& Arg)
{
	if (bSignaled)
	{
		checkf(false, TEXT("sticky_event is already signaled!"));
		return;
	}

	bSignaled = true;

	SignalArg = Arg;

	Super::Signal(SignalArg);
}

//-------------------------------------------------------------------------------------------------
void verse::sticky_event::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	verse::sticky_event* Instance = static_cast<verse::sticky_event*>(InThis);

	Instance->SignalArg.AddReferencedObjects(Collector);
}

//-------------------------------------------------------------------------------------------------
void verse::sticky_event::FinishDestroy()
{
	// The payload's type may contain struct types, at any depth, that are collected along with this event, and
	// the payload has to be destructed while they still exist.
	SignalArg.FinishDestroy();
	Super::FinishDestroy();
}
