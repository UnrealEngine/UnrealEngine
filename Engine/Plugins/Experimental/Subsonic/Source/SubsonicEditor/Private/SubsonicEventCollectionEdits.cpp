// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventCollectionEdits.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "SubsonicAudioHandleTypes.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicEventCollectionObjects.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/UObjectIterator.h"

namespace UE::Subsonic::Editor
{
	void CallOnPostDuplicate(USubsonicEventCollection& Collection, TConstArrayView<Core::FSubsonicEventActionDefinition*> CopiedActions)
	{
		for (Core::FSubsonicEventActionDefinition* CopiedAction : CopiedActions)
		{
			Core::FSubsonicEventActionBase* Action = CopiedAction->GetMutableActionBase();
			if (Action)
			{
				Action->OnPostDuplicate(CopiedActions, &Collection);
			}
		}
	}

	namespace EventCollectionEdits
	{
		TInstancedStruct<Core::FSubsonicEventActionBase> MakeDefaultAction(const UScriptStruct& ActionType, const Core::FEventHandle& EventHandle)
		{
			TInstancedStruct<Core::FSubsonicEventActionBase> Action;
			Action.InitializeAsScriptStruct(&ActionType);

			const TArray<AudioHandleTypes::FAudioHandleSlot> ShownSlots = AudioHandleTypes::FindUsedAudioHandleSlots(ActionType, Action.Get());
			if (ShownSlots.IsEmpty())
			{
				Core::FSubsonicEventActionBase::InitializeDefaultActionName(Action, EventHandle);
			}
			return Action;
		}

		void AdoptCopiedActions(USubsonicEventCollection& Collection, Core::FSubsonicEventCollectionDefinition& Definition, TConstArrayView<Core::FSubsonicEventActionDefinition*> CopiedActions)
		{
			AudioHandleTypes::RebindClashingNames(Definition, CopiedActions);

			// Declares the copies' handles first, so a copy that picks a new name, such as an instanced mix, avoids them.
			Definition.SyncAudioHandles();
			CallOnPostDuplicate(Collection, CopiedActions);
		}

		int32 MoveAction(Core::FSubsonicEventCollectionDefinition& Definition, const Core::FActionHandle& SourceAction, const Core::FEventHandle& TargetEvent, int32 TargetIndex)
		{
			Core::FSubsonicEvent* MutableSourceEvent = Definition.FindMutableEvent(SourceAction.Event);
			Core::FSubsonicEvent* MutableTargetEvent = Definition.FindMutableEvent(TargetEvent);
			if (!MutableSourceEvent || !MutableTargetEvent)
			{
				return INDEX_NONE;
			}

			TArray<Core::FSubsonicEventActionDefinition>& SourceActions = MutableSourceEvent->GetMutableActionCollection();
			if (!SourceActions.IsValidIndex(SourceAction.Index))
			{
				return INDEX_NONE;
			}

			Core::FSubsonicEventActionDefinition MovedAction = MoveTemp(SourceActions[SourceAction.Index]);
			SourceActions.RemoveAt(SourceAction.Index);

			TArray<Core::FSubsonicEventActionDefinition>& TargetActions = MutableTargetEvent->GetMutableActionCollection();
			const int32 MovedIndex = FMath::Clamp(TargetIndex, 0, TargetActions.Num());
			TargetActions.Insert(MoveTemp(MovedAction), MovedIndex);
			return MovedIndex;
		}

		void OverrideInheritedEvent(USubsonicEventCollection& Collection, Core::FSubsonicEventCollectionDefinition& Definition, FName EventName)
		{
			const Core::FSubsonicEvent* InheritedEvent = Definition.FindEffectiveEvent(EventName);
			if (!InheritedEvent)
			{
				return;
			}

			// Reads false for a private event, so writing it back drops a stale auto-audition entry.
			const bool bAutoAudition = Definition.GetAutoAudition(EventName);
			Core::FSubsonicEvent* OverrideEvent = Definition.AddEvent(EventName, Core::CollectionUtilities::DuplicateEvent(*InheritedEvent));
			if (OverrideEvent)
			{
				TArray<Core::FSubsonicEventActionDefinition*> CopiedActions;
				for (Core::FSubsonicEventActionDefinition& Action : OverrideEvent->GetMutableActionCollection())
				{
					CopiedActions.Add(&Action);
				}
				CallOnPostDuplicate(Collection, CopiedActions);
			}
			Definition.SetAutoAudition(EventName, bAutoAudition);
		}

		bool IsPrivateInAncestor(const Core::FSubsonicEventCollectionDefinition& Definition, FName EventName)
		{
			for (const Core::FSubsonicEventCollectionDefinition* Ancestor : Definition.GetEffectiveAncestors())
			{
				const Core::FSubsonicEvent* AncestorEvent = Ancestor->FindEvent(EventName);
				if (AncestorEvent)
				{
					return AncestorEvent->GetAccess() == ESubsonicMemberAccess::Private;
				}
			}
			return false;
		}

		void SetEventPublic(Core::FSubsonicEventCollectionDefinition& Definition, const Core::FEventHandle& EventHandle, bool bIsPublic)
		{
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent(EventHandle);
			if (!Event)
			{
				return;
			}

			Event->SetAccess(bIsPublic ? ESubsonicMemberAccess::Public : ESubsonicMemberAccess::Private);
			if (!bIsPublic)
			{
				Definition.SetAutoAudition(EventHandle.EventName, false);
				Definition.ClearStaleBrowserPreviewEvent();
			}
		}

		void ClearStaleBrowserPreviewEventsOfDescendants(const USubsonicEventCollection& Collection)
		{
			const Core::FSubsonicEventCollectionDefinition* EditedDefinition = &Collection.GetDefinition();
			for (TObjectIterator<USubsonicEventCollection> CollectionIt; CollectionIt; ++CollectionIt)
			{
				USubsonicEventCollection* Descendant = *CollectionIt;
				if (Descendant == &Collection || !IsValid(Descendant) || Descendant->HasAnyFlags(RF_ClassDefaultObject))
				{
					continue;
				}

				// The ancestor walk last, as most collections have no preview event, or one that still plays.
				const Core::FSubsonicEventCollectionDefinition& Definition = Descendant->GetDefinition();
				const FName PreviewEventName = Definition.GetBrowserPreviewSettings().EventName;
				if (PreviewEventName.IsNone() || Definition.CanBrowserPreviewEvent(PreviewEventName) || !Definition.GetEffectiveAncestors().Contains(EditedDefinition))
				{
					continue;
				}

				Descendant->Modify();
				Descendant->GetMutableDefinition().ClearStaleBrowserPreviewEvent();
				UpdateBrowserPreviewTag(*Descendant);
			}
		}

		FName GetTaggedBrowserPreviewEvent(const Core::FSubsonicEventCollectionDefinition& Definition)
		{
			const FName EventName = Definition.GetBrowserPreviewSettings().EventName;
			return Definition.CanBrowserPreviewEvent(EventName) ? EventName : NAME_None;
		}

		void UpdateBrowserPreviewTag(USubsonicEventCollection& Collection)
		{
			IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
			if (AssetRegistry && Collection.IsAsset())
			{
				AssetRegistry->AssetUpdateTags(&Collection, EAssetRegistryTagsCaller::FullUpdate);
			}
		}

		void RenameBrowserPreviewEvent(Core::FSubsonicEventCollectionDefinition& Definition, FName OldName, FName NewName)
		{
			Core::FSubsonicBrowserPreviewSettings Settings = Definition.GetBrowserPreviewSettings();
			if (Settings.EventName == OldName && !OldName.IsNone())
			{
				Settings.EventName = NewName;
				Definition.SetBrowserPreviewSettings(Settings);
			}
		}
	} // namespace EventCollectionEdits

	namespace EventCollectionEditsPrivate
	{
		const void* FindActionMemory(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FActionHandle& Selection)
		{
			const Core::FSubsonicEvent* Event = Definition.FindEffectiveEvent(Selection.Event.EventName);
			if (!Event)
			{
				return nullptr;
			}

			const TArray<Core::FSubsonicEventActionDefinition>& Actions = Event->GetActionCollection();
			if (!Actions.IsValidIndex(Selection.Index))
			{
				return nullptr;
			}
			return Actions[Selection.Index].GetAction().GetMemory();
		}

		TArray<FName> GetEventNames(const Core::FSubsonicEventCollectionDefinition& Definition)
		{
			TArray<FName> EventNames;
			Definition.ForEachEffectiveEvent([&EventNames](FName EventName, const Core::FSubsonicEvent&, bool, const Core::FEventCollectionAncestorMetadata&)
			{
				EventNames.Add(EventName);
			});
			return EventNames;
		}

		// The ancestor that defines EventName, or null when Definition defines it itself.
		const UObject* FindEventSource(const Core::FSubsonicEventCollectionDefinition& Definition, FName EventName)
		{
			return Definition.ContainsEvent(EventName) ? nullptr : Definition.FindEffectiveEventSourceObject(EventName);
		}

		// The one event name the edit added, or None when it added none or several.
		FName FindAddedEventName(const TArray<FName>& EventNames, const FEventCollectionSelectionSnapshot& Snapshot)
		{
			const TArray<FName> AddedNames = EventNames.FilterByPredicate([&Snapshot](FName EventName) { return !Snapshot.EventNames.Contains(EventName); });
			return AddedNames.Num() == 1 ? AddedNames[0] : NAME_None;
		}
	} // namespace EventCollectionEditsPrivate

	FEventCollectionSelectionSnapshot SnapshotSelection(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FActionHandle& Selection)
	{
		using namespace EventCollectionEditsPrivate;

		FEventCollectionSelectionSnapshot Snapshot;
		Snapshot.Selection = Selection;
		Snapshot.ActionMemory = FindActionMemory(Definition, Selection);
		Snapshot.EventSource = FindEventSource(Definition, Selection.Event.EventName);
		Snapshot.EventNames = GetEventNames(Definition);
		return Snapshot;
	}

	Core::FActionHandle ResolveSelection(const Core::FSubsonicEventCollectionDefinition& Definition, const FEventCollectionSelectionSnapshot& Snapshot)
	{
		using namespace EventCollectionEditsPrivate;

		const Core::FActionHandle& Selection = Snapshot.Selection;
		if (Selection.Event.EventName.IsNone())
		{
			return Selection;
		}

		if (Snapshot.ActionMemory)
		{
			Core::FActionHandle MovedTo;
			Definition.ForEachEffectiveEvent([&Snapshot, &Selection, &MovedTo](FName EventName, const Core::FSubsonicEvent& Event, bool, const Core::FEventCollectionAncestorMetadata&)
			{
				const TArray<Core::FSubsonicEventActionDefinition>& Actions = Event.GetActionCollection();
				for (int32 ActionIndex = 0; ActionIndex < Actions.Num(); ++ActionIndex)
				{
					const void* ActionMemory = Actions[ActionIndex].GetAction().GetMemory();
					if (ActionMemory == Snapshot.ActionMemory)
					{
						MovedTo = { .Event = { .Collection = Selection.Event.Collection, .EventName = EventName }, .Index = ActionIndex };
					}
				}
			});
			if (!MovedTo.Event.EventName.IsNone())
			{
				return MovedTo;
			}
		}

		// A rename: the event's name is gone, or a renamed override left an ancestor's event under it, and one name is new.
		FName EventName = Selection.Event.EventName;
		const Core::FSubsonicEvent* Event = Definition.FindEffectiveEvent(EventName);
		const bool bExisted = Snapshot.EventNames.Contains(EventName);
		const bool bSourceChanged = Event && FindEventSource(Definition, EventName) != Snapshot.EventSource;
		if (bExisted && (!Event || bSourceChanged))
		{
			const FName RenamedTo = FindAddedEventName(GetEventNames(Definition), Snapshot);
			if (!RenamedTo.IsNone())
			{
				EventName = RenamedTo;
				Event = Definition.FindEffectiveEvent(EventName);
			}
		}

		if (!Event)
		{
			return { };
		}

		if (Selection.Index == INDEX_NONE)
		{
			return { .Event = { .Collection = Selection.Event.Collection, .EventName = EventName }, .Index = INDEX_NONE };
		}

		const int32 NumActions = Event->GetActionCollection().Num();
		const int32 ActionIndex = NumActions > 0 ? FMath::Min(Selection.Index, NumActions - 1) : INDEX_NONE;
		return { .Event = { .Collection = Selection.Event.Collection, .EventName = EventName }, .Index = ActionIndex };
	}
} // namespace UE::Subsonic::Editor
