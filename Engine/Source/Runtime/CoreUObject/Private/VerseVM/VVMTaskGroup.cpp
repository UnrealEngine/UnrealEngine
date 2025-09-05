// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMTaskGroup.h"
#include "Async/ExternalMutex.h"
#include "VerseVM/Inline/VVMAbstractVisitorInline.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/VVMAbstractVisitor.h"
#include "VerseVM/VVMCppClassInfo.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VTaskGroup);
TGlobalTrivialEmergentTypePtr<&VTaskGroup::StaticCppClassInfo> VTaskGroup::GlobalTrivialEmergentType;

template <typename TVisitor>
void VTaskGroup::VisitReferencesImpl(TVisitor& Visitor)
{
	UE::TExternalMutex<Private::VCellMutexParams> ExternalMutex(Mutex);
	UE::TUniqueLock Lock(ExternalMutex);

	for (TSet<TWriteBarrier<VTask>>::TIterator Iter = ActiveTasks.CreateIterator(); Iter; ++Iter)
	{
		Visitor.Visit(Iter->Get(), TEXT("ActiveTasks"));
	}
}

int64 VTaskGroup::GetNumActive()
{
	UE::TExternalMutex<Private::VCellMutexParams> ExternalMutex(Mutex);
	UE::TUniqueLock Lock(ExternalMutex);

	return ActiveTasks.Num();
}

void VTaskGroup::AddTask(FAllocationContext Context, VTask& Task)
{
	UE::TExternalMutex<Private::VCellMutexParams> ExternalMutex(Mutex);
	UE::TUniqueLock Lock(ExternalMutex);

	TPair<FSetElementId, bool> Result = ActiveTasks.Emplace(InPlace, Context, Task);

	// If Emplace found this VTask existing in the set already, something is wrong.
	V_DIE_IF(Result.Get<1>());
}

bool VTaskGroup::RemoveTask(FAllocationContext Context, VTask& Task)
{
	UE::TExternalMutex<Private::VCellMutexParams> ExternalMutex(Mutex);
	UE::TUniqueLock Lock(ExternalMutex);

	// RemoveByHash allows us to avoid constructing a temporary TWriteBarrier<VTask> and
	// running an unnecessary write barrier.
	uint32 KeyHash = GetTypeHash(Task);
	return ActiveTasks.RemoveByHash(KeyHash, &Task) > 0;
}

} // namespace Verse

#endif // WITH_VERSE_VM
