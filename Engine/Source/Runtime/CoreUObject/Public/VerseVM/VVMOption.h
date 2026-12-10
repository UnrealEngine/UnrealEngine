// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "VVMContext.h"
#include "VVMGlobalTrivialEmergentTypePtr.h"
#include "VVMType.h"
#include "VVMValue.h"

namespace Verse
{
enum class EValueStringFormat;

// Inherits from VType because true, which is option{false}, is a type.
struct AUTORTFM_DISABLE VOption : VType
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VType);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	static VOption& New(FAllocationContext Context, VValue InValue)
	{
		return *new (Context.AllocateFastCell(sizeof(VOption))) VOption(Context, InValue);
	}

	VValue GetValue() const
	{
		return Value.Get().Follow();
	}

	void SetValue(FAllocationContext Context, VValue InValue)
	{
		check(!InValue.IsUninitialized());
		Value.Set(Context, InValue);
	}

	uint32 GetTypeHashImpl();
	VValue MeltImpl(FAllocationContext Context);
	FOpResult FreezeImpl(FAllocationContext Context, VTask* Task);
	void VisitMembersImpl(FAllocationContext Context, FDebuggerVisitor& Visitor);
	void AppendToStringImpl(FAllocationContext Context, FUtf8StringBuilderBase& Builder, EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth);
	TSharedPtr<FJsonValue> ToJSONImpl(FRunningContext, EValueJSONFormat, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback, uint32 RecursionDepth, FJsonObject* Defs);

	static constexpr bool SerializeIdentity = false;
	static void SerializeLayout(FAllocationContext Context, VOption*& This, FStructuredArchiveVisitor& Visitor);
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

	static constexpr bool InstancedCell = true;

private:
	VOption(FAllocationContext Context, VValue InValue)
		: VType(Context, &GlobalTrivialEmergentType.Get(Context))
		, Value(Context, InValue)
	{
		SetIsDeeplyMutable();
	}

	TWriteBarrier<VValue> Value;
};

} // namespace Verse
#endif // WITH_VERSE_VM
