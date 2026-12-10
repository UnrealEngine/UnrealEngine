// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreGlobals.h"
#include "Serialization/Archive.h"
#include "UObject/Object.h"

#include <atomic>

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "UObject/VerseValueProperty.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMValue.h"
#include "VerseVM/VVMWriteBarrier.h"
#endif

#include "VerseCellSaveTestObject.generated.h"

/** An object whose saved form references a Verse cell, for tests of package saves on the Verse VM. */
UCLASS()
class UVerseCellSaveTestObject : public UObject
{
	GENERATED_BODY()

public:
	virtual void Serialize(FArchive& Ar) override
	{
		if (Ar.IsSaving() && !IsInGameThread())
		{
			bSavedOffGameThread = true;
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
			if (!Verse::FRunningContext::CurrentThreadHasAccess())
			{
				bSavedWithoutVerseHeapAccess = true;
			}
#endif
		}
		Super::Serialize(Ar);
	}

	/** Whether a save has serialized this object on a thread other than the game thread. */
	std::atomic<bool> bSavedOffGameThread = false;

	/** Whether one of those threads had no Verse context with heap access, which serializing Value needs. */
	std::atomic<bool> bSavedWithoutVerseHeapAccess = false;

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	UPROPERTY()
	Verse::TWriteBarrier<Verse::VValue> Value;
#endif
};
