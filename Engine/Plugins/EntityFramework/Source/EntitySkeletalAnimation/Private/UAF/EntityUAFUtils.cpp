// Copyright Epic Games, Inc. All Rights Reserved.


#include "EntityUAFUtils.h"

#include "EntityModifierBase.h"
#include "VerseModifierStack.h"

namespace UE::UAF
{

void FEntityUtils::VisitModifierDependenciesInternal(TInterfaceInstance<verse::modifier> InPrerequisite, TOptional<TInterfaceInstance<verse::modifier>> InSubsequent, FEntityUtils::FDependencyVisitorFunc InVisitorFunc)
{
	if (UObject* ModifierObject = InPrerequisite.GetObject().Get())
	{
		if (InSubsequent.IsSet())
		{
			InVisitorFunc(InPrerequisite, InSubsequent.GetValue());
		}

		if (verse::modifier_stack* ModifierStack = Cast<verse::modifier_stack>(ModifierObject))
		{
			for (int32 EntryIndex = 0, NumEntries = ModifierStack->GetNumStackEntries(); EntryIndex < NumEntries; ++EntryIndex)
			{
				TOptional<FVerseModifierStackEntry> Entry = ModifierStack->GetStackEntry(EntryIndex);
				if (Entry.IsSet() && CastChecked<UEntityModifierBase>(Entry.GetValue().GetModifier().GetObject().Get())->LazyCreate())
				{
					// Iterate to find the next valid entry in the stack (it may not be valid yet)
					for (int32 NextEntryIndex = EntryIndex + 1; NextEntryIndex < NumEntries; ++NextEntryIndex)
					{
						TOptional<FVerseModifierStackEntry> NextEntry = ModifierStack->GetStackEntry(NextEntryIndex);
						if (NextEntry.IsSet() && CastChecked<UEntityModifierBase>(NextEntry.GetValue().GetModifier().GetObject().Get())->LazyCreate())
						{
							VisitModifierDependenciesInternal(Entry.GetValue().GetModifier(), NextEntry.GetValue().GetModifier(), InVisitorFunc);
							EntryIndex = NextEntryIndex - 1;
							break;
						}
					}
				}
			}
		}
	}
}

void FEntityUtils::VisitModifierDependencies(TInterfaceInstance<verse::modifier> InModifier, FDependencyVisitorFunc InVisitorFunc)
{
	VisitModifierDependenciesInternal(InModifier, TOptional<TInterfaceInstance<verse::modifier>>(), InVisitorFunc);
}

void FEntityUtils::VisitModifiers(TInterfaceInstance<verse::modifier> InModifier, FModifierVisitorFunc InVisitorFunc, EVisitMode InVisitMode)
{
	if (UObject* ModifierObject = InModifier.GetObject().Get())
	{
		InVisitorFunc(InModifier);

		if (verse::modifier_stack* ModifierStack = Cast<verse::modifier_stack>(ModifierObject))
		{
			for (int32 EntryIndex = 0, NumEntries = ModifierStack->GetNumStackEntries(); EntryIndex < NumEntries; ++EntryIndex)
			{
				TOptional<FVerseModifierStackEntry> Entry = ModifierStack->GetStackEntry(EntryIndex);
				if (Entry.IsSet())
				{
					const bool bIsCreated = CastChecked<UEntityModifierBase>(Entry.GetValue().GetModifier().GetObject().Get())->LazyCreate();
					if (bIsCreated || (InVisitMode == EVisitMode::VisitNonCreated))
					{
						VisitModifiers(Entry.GetValue().GetModifier(), InVisitorFunc, InVisitMode);
					}
				}
			}
		}
		else if (UEntityModifierBase* ModifierBase = Cast<UEntityModifierBase>(ModifierObject))
		{
			for (TInterfaceInstance<verse::modifier> Prerequisite : ModifierBase->GetLinkedModifiers())
			{
				const bool bIsCreated = CastChecked<UEntityModifierBase>(Prerequisite.GetObject().Get())->LazyCreate();
				if (bIsCreated || InVisitMode == EVisitMode::VisitNonCreated)
				{
					VisitModifiers(Prerequisite, InVisitorFunc, InVisitMode);
				}
			}
		}
	}
}

}
