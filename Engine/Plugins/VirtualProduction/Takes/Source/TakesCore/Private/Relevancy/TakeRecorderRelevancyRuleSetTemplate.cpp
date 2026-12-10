// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/TakeRecorderRelevancyRuleSetTemplate.h"

#if WITH_EDITOR
#include "Containers/Set.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "Relevancy/TakeRecorderRelevancyRuleSetActor.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(TakeRecorderRelevancyRuleSetTemplate)

#if WITH_EDITOR
namespace UE::TakesCore::Private
{

/**
 * Gives every entry an id no earlier entry has. A duplicated or pasted entry copies its source's id, and would otherwise take
 * over its source's evaluator in the placed actors.
 */
static void MakeEntryIdsUnique(TArray<FTakeRecorderRelevancyRuleSetTemplateEntry>& InOutEntries)
{
	TSet<FGuid> SeenIds;
	SeenIds.Reserve(InOutEntries.Num());
	for (FTakeRecorderRelevancyRuleSetTemplateEntry& Entry : InOutEntries)
	{
		bool bAlreadySeen = false;
		SeenIds.Add(Entry.Id, &bAlreadySeen);
		if (bAlreadySeen || !Entry.Id.IsValid())
		{
			Entry.Id = FGuid::NewGuid();
			SeenIds.Add(Entry.Id);
		}
	}
}

} // namespace UE::TakesCore::Private

void UTakeRecorderRelevancyRuleSetTemplate::PostLoad()
{
	Super::PostLoad();

	UE::TakesCore::Private::MakeEntryIdsUnique(Evaluators);

	// An evaluator class may have gained or lost settings since the template was saved.
	for (FTakeRecorderRelevancyRuleSetTemplateEntry& Entry : Evaluators)
	{
		Entry.Evaluator.SyncSettingsLayout();
	}
}

void UTakeRecorderRelevancyRuleSetTemplate::PreEditChange(FProperty* InPropertyAboutToChange)
{
	Super::PreEditChange(InPropertyAboutToChange);

	IdsBeforeEdit.Reset(Evaluators.Num());
	for (const FTakeRecorderRelevancyRuleSetTemplateEntry& Entry : Evaluators)
	{
		IdsBeforeEdit.Add(Entry.Id);
	}
}

void UTakeRecorderRelevancyRuleSetTemplate::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	// Overridden instead of PostEditChangeChainProperty, which routes here, so undo and redo also reach the placed actors.
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	// Pasting over entries is a value set that keeps their number, and carries the copied entries' ids. Adding, removing, moving
	// and duplicating entries, and undo, use other change types and keep the ids they produce.
	if (InPropertyChangedEvent.ChangeType == EPropertyChangeType::ValueSet && IdsBeforeEdit.Num() == Evaluators.Num())
	{
		for (int32 Index = 0; Index < Evaluators.Num(); ++Index)
		{
			Evaluators[Index].Id = IdsBeforeEdit[Index];
		}
	}
	IdsBeforeEdit.Reset();

	UE::TakesCore::Private::MakeEntryIdsUnique(Evaluators);

	for (FTakeRecorderRelevancyRuleSetTemplateEntry& Entry : Evaluators)
	{
		Entry.Evaluator.SyncSettingsLayout();
	}

	// Includes actors in play-in-editor worlds, so a take in progress sees the change.
	for (TObjectIterator<ATakeRecorderRelevancyRuleSetActor> It; It; ++It)
	{
		ATakeRecorderRelevancyRuleSetActor* Actor = *It;
		if (!::IsValid(Actor) || Actor->GetTemplate().Get() != this)
		{
			continue;
		}

		const UWorld* World = Actor->GetWorld();
		const bool bIsEditorWorld = World && World->WorldType == EWorldType::Editor;
		Actor->SyncWithTemplate(bIsEditorWorld);
	}
}
#endif // WITH_EDITOR
