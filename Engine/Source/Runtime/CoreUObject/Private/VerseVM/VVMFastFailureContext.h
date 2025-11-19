// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMRef.h"
#include "VerseVM/VVMWriteBarrier.h"

namespace Verse
{

struct VFastFailureContext : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	TWriteBarrier<VFastFailureContext> Parent;
	TWriteBarrier<VFrame> Frame;
	FOp* AwaitPC = nullptr;
	TWriteBarrier<VBatchedRefs> BatchedRefs;

	FOp* ThenPC = nullptr;
	FOp* FailurePC = nullptr;
	FOp* DonePC = nullptr;

	uint32 Suspensions = 0;
	bool bFailed = false;

	VFastFailureContext(FAllocationContext Context)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
	{
	}

	static VFastFailureContext& New(FAllocationContext Context)
	{
		return *new (Context.AllocateFastCell(sizeof(VFastFailureContext))) VFastFailureContext(Context);
	}
};

} // namespace Verse
#endif // WITH_VERSE_VM
