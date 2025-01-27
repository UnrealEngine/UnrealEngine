// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "VVMContext.h"
#include "VVMGlobalTrivialEmergentTypePtr.h"
#include "VVMValue.h"

namespace Verse
{
enum class EValueStringFormat;

struct VOption : VHeapValue
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VHeapValue);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	static VOption& New(FAllocationContext Context, VValue InValue)
	{
		return *new (Context.AllocateFastCell(sizeof(VOption))) VOption(Context, InValue);
	}

	VValue GetValue() const
	{
		return Value.Get().Follow();
	}

	void SetValue(FRunningContext Context, VValue InValue)
	{
		check(!InValue.IsUninitialized());
		Value.Set(Context, InValue);
	}

	VValue operator*()
	{
		return GetValue();
	}

	COREUOBJECT_API uint32 GetTypeHashImpl();
	COREUOBJECT_API void VisitMembersImpl(FAllocationContext Context, FDebuggerVisitor& Visitor);
	COREUOBJECT_API void AppendToStringImpl(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth);

	static constexpr bool SerializeIdentity = false;
	COREUOBJECT_API static void SerializeLayout(FAllocationContext Context, VOption*& This, FStructuredArchiveVisitor& Visitor);
	COREUOBJECT_API void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

private:
	VOption(FAllocationContext Context, VValue InValue)
		: VHeapValue(Context, &GlobalTrivialEmergentType.Get(Context))
	{
		check(!InValue.IsUninitialized());
		Value.Set(Context, InValue);
	}

	TWriteBarrier<VValue> Value;
};

} // namespace Verse
#endif // WITH_VERSE_VM
