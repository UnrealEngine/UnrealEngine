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

struct VVarRareData : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> EmergentType;

	static VVarRareData& New(FAllocationContext Context)
	{
		return *new (Context.Allocate(FHeap::DestructorSpace, sizeof(VVarRareData))) VVarRareData{Context};
	}

	VTask* GetLiveTask() const;

	void SetLiveTask(FAllocationContext, VTask*);

	void AddAwaitTask(FAccessContext, VTask&, const FOp&);

	template <typename UnaryFunction>
	bool AnyAwaitTask(UnaryFunction) const;

	size_t GetAllocatedSize() const
	{
		return AwaitTasks.GetAllocatedSize();
	}

private:
	explicit VVarRareData(FAllocationContext Context)
		: VCell{Context, &EmergentType.Get(Context)}
	{
		FHeap::ReportAllocatedNativeBytes(GetAllocatedSize());
	}

	VVarRareData(const VVarRareData&) = delete;

	VVarRareData(VVarRareData&&) = delete;

	VVarRareData& operator=(const VVarRareData&) = delete;

	VVarRareData& operator=(VVarRareData&&) = delete;

	~VVarRareData()
	{
		FHeap::ReportDeallocatedNativeBytes(GetAllocatedSize());
	}

	static bool ContainsAwaitTask(VTask&, const FOp&);

	TWriteBarrier<VTask> LiveTask;
	TMap<TWriteBarrier<VTask>, const FOp*> AwaitTasks;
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

	VTask* GetLiveTask() const;

	void SetLiveTask(FAllocationContext, VTask*);

	void AddAwaitTask(FAllocationContext, VTask&, const FOp&);

	template <typename UnaryFunction>
	bool AnyAwaitTask(UnaryFunction F) const
	{
		return RareData && RareData->AnyAwaitTask(F);
	}

	void VisitMembersImpl(FAllocationContext, FDebuggerVisitor&);

private:
	VRestValue Value;
	TWriteBarrier<VVarRareData> RareData;

	explicit VVar(FAllocationContext Context)
		: VHeapValue{Context, &GlobalTrivialEmergentType.Get(Context)}
		// TODO: Figure out what split depth meets here.
		, Value{0}
	{
	}
};

} // namespace Verse
#endif // WITH_VERSE_VM
