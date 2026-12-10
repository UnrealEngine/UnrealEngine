// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseEvent.h"
#include "VerseStickyEvent.generated.h"

#define UE_API VERSERESTRICTED_API

namespace verse {
//-------------------------------------------------------------------------------------------------
UCLASS(MinimalAPI, Verse)
class sticky_event : public event
{
	GENERATED_BODY()

public:
	// Verse API
	UFUNCTION(Verse = (verse_callable, override, no_rollback))
	UE_API virtual void Signal(FVerseValue const& Val) override;

	UFUNCTION(Verse = (verse_callable, decides, read_only))
	UE_API TOptional<EVerseTrue> IsSignaled();

	UFUNCTION(Verse = (verse_callable))
	UE_API void ClearSignal();

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	// UObject interface
	UE_API virtual void FinishDestroy() override;

	UFUNCTION(Verse = (verse_callable, override, no_rollback, name = "Await"))
	UE_API virtual FVerseResult Await(TVerseCall<FVerseValue> Call) override;

private:

	// Indicates whether this even is in a signaled state.
	// Initially will start in non-signaled state.
	bool bSignaled = false;

	FVerseValue SignalArg{FVerseValue::EConstruct::UninitializedValue};
};
}

#undef UE_API
