// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMGlobalTrivialEmergentTypePtr.h"
#include "VerseVM/VVMRestValue.h"
#include "VerseVM/VVMType.h"

namespace Verse
{
enum class EValueStringFormat;
struct VTask;

struct VVarAwaitTasks : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> EmergentType;

	static VVarAwaitTasks& New(FAllocationContext Context)
	{
		return *new (Context.Allocate(FHeap::DestructorSpace, sizeof(VVarAwaitTasks))) VVarAwaitTasks{Context};
	}

	void Add(FAccessContext, VTask&, const FOp&);

	template <typename UnaryFunction>
	bool Any(UnaryFunction) const;

	size_t GetAllocatedSize() const
	{
		return Tasks.GetAllocatedSize();
	}

private:
	explicit VVarAwaitTasks(FAllocationContext Context)
		: VCell{Context, &EmergentType.Get(Context)}
	{
		FHeap::ReportAllocatedNativeBytes(GetAllocatedSize());
	}

	VVarAwaitTasks(const VVarAwaitTasks&) = delete;

	VVarAwaitTasks(VVarAwaitTasks&&) = delete;

	VVarAwaitTasks& operator=(const VVarAwaitTasks&) = delete;

	VVarAwaitTasks& operator=(VVarAwaitTasks&&) = delete;

	~VVarAwaitTasks()
	{
		FHeap::ReportDeallocatedNativeBytes(GetAllocatedSize());
	}

	static bool ContainsEntry(VTask&, const FOp&);

	TMap<TWriteBarrier<VTask>, const FOp*> Tasks;
};

struct VVar : VHeapValue
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VHeapValue);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	static VVar& New(FAllocationContext Context)
	{
		return *new (Context.AllocateFastCell(sizeof(VVar))) VVar(Context);
	}

	VValue Get(FAllocationContext Context)
	{
		return Value.Get(Context);
	}

	void Set(FAllocationContext Context, VValue NewValue);

	void SetNonTransactionally(FAccessContext Context, VValue NewValue)
	{
		return Value.Set(Context, NewValue);
	}

	void AppendToStringImpl(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth);
	static void SerializeLayout(FAllocationContext Context, VVar*& This, FStructuredArchiveVisitor& Visitor);
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);

	void AddAwaitTask(FAllocationContext, VTask&, const FOp&);

	template <typename UnaryFunction>
	bool AnyAwaitTasks(UnaryFunction F) const
	{
		return AwaitTasks && AwaitTasks->Any(F);
	}

private:
	VRestValue Value;
	TWriteBarrier<VVarAwaitTasks> AwaitTasks;

	explicit VVar(FAllocationContext Context)
		: VHeapValue{Context, &GlobalTrivialEmergentType.Get(Context)}
		// TODO: Figure out what split depth meets here.
		, Value{0}
	{
	}
};

} // namespace Verse
#endif // WITH_VERSE_VM
