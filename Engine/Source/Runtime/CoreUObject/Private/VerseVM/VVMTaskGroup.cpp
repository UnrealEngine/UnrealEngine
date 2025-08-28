// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMTaskGroup.h"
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
	Visitor.Visit(ActiveTasks, TEXT("ActiveTasks"));
}

bool VTaskGroup::RemoveTask(FAllocationContext Context, VTask& Task)
{
	for (uint32 Index = 0; Index < ActiveTasks->Num(); ++Index)
	{
		if (ActiveTasks->GetValue(Index) == Task)
		{
			ActiveTasks->RemoveSwap(Index);
			return true;
		}
	}
	return false;
}

} // namespace Verse

#endif // WITH_VERSE_VM
