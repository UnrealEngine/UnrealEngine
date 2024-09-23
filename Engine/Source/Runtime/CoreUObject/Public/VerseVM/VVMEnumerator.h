// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMCell.h"
#include "VVMGlobalTrivialEmergentTypePtr.h"

namespace Verse
{

struct VEnumerator : VHeapValue
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VHeapValue);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	int32 GetIntValue() const { return IntValue; }

	static VEnumerator& New(FAllocationContext Context, int32 IntValue)
	{
		return *new (Context.AllocateFastCell(sizeof(VEnumerator))) VEnumerator(Context, IntValue);
	}

private:
	COREUOBJECT_API uint32 GetTypeHashImpl();

	VEnumerator(FAllocationContext Context, int32 InIntValue)
		: VHeapValue(Context, &GlobalTrivialEmergentType.Get(Context))
		, IntValue(InIntValue)
	{
	}

	int32 IntValue;
};

} // namespace Verse
#endif // WITH_VERSE_VM
