// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseEvent.h"

#include "Restricted.sticky_event.gen.h"

#define UE_API VERSERESTRICTED_API

namespace verse {
//-------------------------------------------------------------------------------------------------
class sticky_event : public event
{
	STICKY_EVENT_BODY();

public:
	// Verse API
	UE_API virtual void Signal(FVerseValue const&) override;

	UE_API TOptional<EVerseTrue> IsSignaled();
	UE_API void ClearSignal();

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	// UObject interface
	UE_API virtual void FinishDestroy() override;

protected:
	UE_API virtual FVerseResult AwaitImpl(TVerseCall<FVerseValue> Call) override;

private:

	// Indicates whether this even is in a signaled state.
	// Initially will start in non-signaled state.
	bool bSignaled = false;

	FVerseValue SignalArg{FVerseValue::EConstruct::UninitializedValue};
};
}

#undef UE_API
