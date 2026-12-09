// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "EntityUAFUtils.h"

#include "EntityModifierBase.h"
#include "VerseModifierStack.h"

namespace UE::UAF
{

// TEMP HACK, when UAF system is exported  to the digest as a modifier(skeleton) - we have to guard against the incoming object not being a UEntityModifierBase
bool LazyCreateModifierFromObject(UObject* InObject)
{
	if (UEntityModifierBase* ModifierBase = Cast<UEntityModifierBase>(InObject))
    {
		return ModifierBase->LazyCreate();
    }

	return false;
}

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

				if (Entry.IsSet() && LazyCreateModifierFromObject(Entry.GetValue().GetModifier().GetObject().Get()))
				{
					// Iterate to find the next valid entry in the stack (it may not be valid yet)
					for (int32 NextEntryIndex = EntryIndex + 1; NextEntryIndex < NumEntries; ++NextEntryIndex)
					{
						TOptional<FVerseModifierStackEntry> NextEntry = ModifierStack->GetStackEntry(NextEntryIndex);
						if (NextEntry.IsSet() && LazyCreateModifierFromObject(NextEntry.GetValue().GetModifier().GetObject().Get()))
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
					const bool bIsCreated = LazyCreateModifierFromObject(Entry.GetValue().GetModifier().GetObject().Get());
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
				const bool bIsCreated = LazyCreateModifierFromObject(Prerequisite.GetObject().Get());
				if (bIsCreated || InVisitMode == EVisitMode::VisitNonCreated)
				{
					VisitModifiers(Prerequisite, InVisitorFunc, InVisitMode);
				}
			}
		}
	}
}

}
