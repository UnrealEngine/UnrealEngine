// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicEventCollectionEditorSubsystem.h"

#include "StructUtils/PropertyBag.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicEditorSubsystem.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEditorSubsystemPrivate.h"
#include "SubsonicEventCollectionEdits.h"
#include "SubsonicEventCollectionObjects.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "SubsonicEventCollectionEditorSubsystem"

namespace UE::Subsonic::EventCollectionEditorSubsystemStructurePrivate
{
	using namespace EventCollectionEditorSubsystemPrivate;

	bool IsParentOf(const USubsonicEventCollection& Collection, const USubsonicEventCollection& Parent)
	{
		bool bIsParent = false;
		Collection.GetDefinition().IterateReferencedCollectionObjects([&Parent, &bIsParent](UObject& Reference)
		{
			if (&Reference == &Parent)
			{
				bIsParent = true;
			}
		});
		return bIsParent;
	}

	bool ValidateParent(const TCHAR* FunctionName, const USubsonicEventCollection* Parent)
	{
		if (!Parent)
		{
			RaiseError(FunctionName, TEXT("Parent must not be null"));
			return false;
		}
		return CheckCanReadAsset(FunctionName, Parent);
	}

	// Reports a parent array edit as a property change, so the collection rejects cycles, rebinds and refreshes its loaded
	// descendants.
	void NotifyParentsChanged(USubsonicEventCollection& Collection, EPropertyChangeType::Type ChangeType)
	{
		FProperty* DefinitionProperty = FindFProperty<FProperty>(USubsonicEventCollection::StaticClass(), USubsonicEventCollection::GetDefinitionPropertyName());
		FProperty* ReferencesProperty = FindFProperty<FProperty>(Core::FSubsonicEventCollectionDefinition::StaticStruct(), Core::FSubsonicEventCollectionDefinition::GetCollectionReferencesPropertyName());
		check(DefinitionProperty && ReferencesProperty);

		FEditPropertyChain PropertyChain;
		PropertyChain.AddHead(DefinitionProperty);
		PropertyChain.AddTail(ReferencesProperty);
		PropertyChain.SetActiveMemberPropertyNode(DefinitionProperty);
		PropertyChain.SetActivePropertyNode(ReferencesProperty);

		FPropertyChangedEvent PropertyEvent(ReferencesProperty, ChangeType);
		PropertyEvent.SetActiveMemberProperty(DefinitionProperty);
		FPropertyChangedChainEvent ChainEvent(PropertyChain, PropertyEvent);

		// The collection's override is private, so it is called through UObject.
		UObject& CollectionObject = Collection;
		CollectionObject.PostEditChangeChainProperty(ChainEvent);
	}
} // namespace UE::Subsonic::EventCollectionEditorSubsystemStructurePrivate

namespace UE::Subsonic
{
	void USubsonicEventCollectionEditorSubsystem::AddParent(USubsonicEventCollection* Collection, USubsonicEventCollection* Parent)
	{
		using namespace EventCollectionEditorSubsystemStructurePrivate;

		if (!ValidateCollection(TEXT("AddParent"), Collection, EAssetAccess::Write) || !ValidateParent(TEXT("AddParent"), Parent))
		{
			return;
		}

		if (Parent == Collection)
		{
			RaiseError(TEXT("AddParent"), FString::Printf(TEXT("'%s' can't inherit from itself; pass another collection as Parent"), *ToDisplayPath(Collection)));
			return;
		}

		if (IsParentOf(*Collection, *Parent))
		{
			RaiseError(TEXT("AddParent"), FString::Printf(TEXT("'%s' already inherits from '%s' (see Parents in DescribeEventCollection)"),
				*ToDisplayPath(Collection), *ToDisplayPath(Parent)));
			return;
		}

		// A saved collection never holds a transient one.
		if (Collection->IsAsset() && !Parent->IsAsset())
		{
			RaiseError(TEXT("AddParent"), FString::Printf(TEXT("'%s' isn't a saved asset, so '%s' can't inherit from it; create the parent with CreateEventCollection"),
				*ToDisplayPath(Parent), *ToDisplayPath(Collection)));
			return;
		}

		if (USubsonicEventCollection::WouldCreateCycle(*Collection, *Parent))
		{
			RaiseError(TEXT("AddParent"), FString::Printf(TEXT("'%s' already inherits from '%s', so adding it as a parent would form a cycle; GetChildren lists what inherits from a collection"),
				*ToDisplayPath(Parent), *ToDisplayPath(Collection)));
			return;
		}

		TransactCollection(*Collection, LOCTEXT("AddParent", "Add Collection Reference"), [Collection, Parent](Core::FSubsonicEventCollectionDefinition& Definition)
		{
			Definition.AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));
			NotifyParentsChanged(*Collection, EPropertyChangeType::ArrayAdd);
		});
	}

	void USubsonicEventCollectionEditorSubsystem::RemoveParent(USubsonicEventCollection* Collection, USubsonicEventCollection* Parent)
	{
		using namespace EventCollectionEditorSubsystemStructurePrivate;

		if (!ValidateCollection(TEXT("RemoveParent"), Collection, EAssetAccess::Write) || !ValidateParent(TEXT("RemoveParent"), Parent))
		{
			return;
		}

		if (!IsParentOf(*Collection, *Parent))
		{
			RaiseError(TEXT("RemoveParent"), FString::Printf(TEXT("'%s' doesn't inherit from '%s' (see Parents in DescribeEventCollection)"),
				*ToDisplayPath(Collection), *ToDisplayPath(Parent)));
			return;
		}

		const uint32 ParentId = Parent->GetDefinition().GetCollectionId();
		TransactCollection(*Collection, LOCTEXT("RemoveParent", "Remove Collection Reference"), [Collection, ParentId](Core::FSubsonicEventCollectionDefinition& Definition)
		{
			Definition.RemoveReferencedCollectionById(ParentId);
			NotifyParentsChanged(*Collection, EPropertyChangeType::ArrayRemove);
		});
	}

	TArray<FSoftObjectPath> USubsonicEventCollectionEditorSubsystem::GetChildren(USubsonicEventCollection* Collection)
	{
		using namespace EventCollectionEditorSubsystemPrivate;

		TArray<FSoftObjectPath> Children;
		if (!ValidateCollection(TEXT("GetChildren"), Collection, EAssetAccess::Read))
		{
			return Children;
		}

		const USubsonicEditorSubsystem* EditorSubsystem = GetSubsonicEditorSubsystem();
		if (!EditorSubsystem)
		{
			return Children;
		}

		const FSoftObjectPath CollectionPath(Collection);
		EditorSubsystem->ForEachCollection([&CollectionPath, &Children](const FSoftObjectPath& ChildPath, const FSubsonicCollectionRegistryEntry& Entry)
		{
			if (Entry.Parents.Contains(CollectionPath))
			{
				Children.Add(ChildPath);
			}
		});

		Children.Sort([](const FSoftObjectPath& Left, const FSoftObjectPath& Right)
		{
			return Left.ToString() < Right.ToString();
		});
		return Children;
	}

	FName USubsonicEventCollectionEditorSubsystem::CopyEvent(USubsonicEventCollection* Source, FName EventName, USubsonicEventCollection* Target, FName NewName)
	{
		using namespace EventCollectionEditorSubsystemPrivate;

		if (!Source)
		{
			RaiseError(TEXT("CopyEvent"), TEXT("Source must not be null"));
			return NAME_None;
		}

		if (!Target)
		{
			RaiseError(TEXT("CopyEvent"), TEXT("Target must not be null"));
			return NAME_None;
		}

		if (!ValidateCollection(TEXT("CopyEvent"), Source, EAssetAccess::Read) || !ValidateCollection(TEXT("CopyEvent"), Target, EAssetAccess::Write))
		{
			return NAME_None;
		}

		const Core::FSubsonicEvent* SourceEvent = Source->GetDefinition().FindEffectiveEvent(EventName);
		if (!SourceEvent)
		{
			RaiseMissingEventError(TEXT("CopyEvent"), *Source, EventName);
			return NAME_None;
		}

		// Within a collection the copy keeps every binding, since it sees the same parameters; elsewhere the collection's
		// own bindings are cleared, and the copy must not take a name its audio objects use.
		const bool bIsSameCollection = Source == Target;
		Core::FSubsonicEvent Instance = bIsSameCollection
			? Core::CollectionUtilities::DuplicateEvent(*SourceEvent)
			: Core::CollectionUtilities::DuplicateEventForReuse(*SourceEvent);
		const TArray<FName> ReservedNames = bIsSameCollection ? TArray<FName>() : Editor::EventCollectionEdits::GetBoundNames(Instance);

		const Core::FSubsonicEventCollectionDefinition& TargetDefinition = Target->GetDefinition();
		FName CopyName = NewName;
		if (CopyName.IsNone())
		{
			CopyName = Editor::EventCollectionEdits::MakeUniqueEventName(TargetDefinition, EventName, ReservedNames);
		}
		else if (TargetDefinition.ContainsEvent(CopyName))
		{
			RaiseError(TEXT("CopyEvent"), FString::Printf(TEXT("'%s' already has an event '%s'; pass another NewName, or None to pick a free one"),
				*ToDisplayPath(Target), *CopyName.ToString()));
			return NAME_None;
		}
		else if (TargetDefinition.FindEffectiveEvent(CopyName))
		{
			const UObject* InheritedFrom = TargetDefinition.FindEffectiveEventSourceObject(CopyName);
			RaiseError(TEXT("CopyEvent"), FString::Printf(TEXT("'%s' already inherits an event '%s' from '%s'; pass another NewName, or None to pick a free one"),
				*ToDisplayPath(Target), *CopyName.ToString(), *ToDisplayPath(InheritedFrom)));
			return NAME_None;
		}
		else if (!ValidateEventNameIsFree(TEXT("CopyEvent"), TargetDefinition, CopyName))
		{
			return NAME_None;
		}
		else if (ReservedNames.Contains(FInstancedPropertyBag::SanitizePropertyName(CopyName)))
		{
			RaiseError(TEXT("CopyEvent"), FString::Printf(TEXT("'%s' names an audio object the copied actions use; pass another NewName, or None to pick a free one"),
				*CopyName.ToString()));
			return NAME_None;
		}

		TransactCollection(*Target, LOCTEXT("CopyEvent", "Copy Subsonic Event"), [Target, CopyName, bIsSameCollection, &Instance](Core::FSubsonicEventCollectionDefinition& Definition)
		{
			if (bIsSameCollection)
			{
				Editor::EventCollectionEdits::AddDuplicatedEvent(*Target, Definition, CopyName, MoveTemp(Instance));
			}
			else
			{
				Editor::EventCollectionEdits::AddEventFromCollection(*Target, Definition, CopyName, MoveTemp(Instance));
			}
		});
		return CopyName;
	}

	void USubsonicEventCollectionEditorSubsystem::ClearActions(USubsonicEventCollection* Collection, FName EventName)
	{
		using namespace EventCollectionEditorSubsystemPrivate;

		if (!ValidateCollection(TEXT("ClearActions"), Collection, EAssetAccess::Write))
		{
			return;
		}

		const Core::FSubsonicEvent* Event = FindLocalEvent(TEXT("ClearActions"), *Collection, EventName);
		if (!Event)
		{
			return;
		}

		const int32 NumActions = Event->GetActionCollection().Num();
		if (NumActions == 0)
		{
			return;
		}

		const Core::FEventHandle EventHandle = MakeEventHandle(*Collection, EventName);
		TransactCollection(*Collection, LOCTEXT("ClearActions", "Clear Subsonic Actions"), [&EventHandle, NumActions](Core::FSubsonicEventCollectionDefinition& Definition)
		{
			// Last first, so each removal leaves the indices still to remove in place.
			for (int32 ActionIndex = NumActions - 1; ActionIndex >= 0; --ActionIndex)
			{
				const Core::FActionHandle ActionHandle { .Event = EventHandle, .Index = ActionIndex };
				Definition.RemoveAction(ActionHandle);
			}
		});
	}

	TArray<FSubsonicRemovedBinding> USubsonicEventCollectionEditorSubsystem::CopyActions(USubsonicEventCollection* Source, FName SourceEventName, const TArray<int32>& ActionIndices, USubsonicEventCollection* Target, FName TargetEventName, int32 TargetIndex)
	{
		using namespace EventCollectionEditorSubsystemPrivate;

		TArray<FSubsonicRemovedBinding> RemovedBindings;
		if (!Source)
		{
			RaiseError(TEXT("CopyActions"), TEXT("Source must not be null"));
			return RemovedBindings;
		}

		if (!Target)
		{
			RaiseError(TEXT("CopyActions"), TEXT("Target must not be null"));
			return RemovedBindings;
		}

		if (!ValidateCollection(TEXT("CopyActions"), Source, EAssetAccess::Read) || !ValidateCollection(TEXT("CopyActions"), Target, EAssetAccess::Write))
		{
			return RemovedBindings;
		}

		// Reads the effective event, so an inherited event's actions copy too.
		const Core::FSubsonicEvent* SourceEvent = Source->GetDefinition().FindEffectiveEvent(SourceEventName);
		if (!SourceEvent)
		{
			RaiseMissingEventError(TEXT("CopyActions"), *Source, SourceEventName);
			return RemovedBindings;
		}

		if (ActionIndices.IsEmpty())
		{
			RaiseError(TEXT("CopyActions"), TEXT("ActionIndices must name at least one action (see Actions in DescribeEventCollection)"));
			return RemovedBindings;
		}

		// Copied now, so a paste into the source event reads the actions as they were.
		TArray<Core::FSubsonicEventActionDefinition> CopiedActions;
		for (const int32 ActionIndex : ActionIndices)
		{
			if (!ValidateActionIndex(TEXT("CopyActions"), *SourceEvent, SourceEventName, ActionIndex))
			{
				return RemovedBindings;
			}
			CopiedActions.Add(SourceEvent->GetActionCollection()[ActionIndex]);
		}

		// Pastes only into a local event.
		const Core::FSubsonicEvent* TargetEvent = FindLocalEvent(TEXT("CopyActions"), *Target, TargetEventName);
		if (!TargetEvent)
		{
			return RemovedBindings;
		}

		const int32 NumTargetActions = TargetEvent->GetActionCollection().Num();
		if (TargetIndex < INDEX_NONE || TargetIndex > NumTargetActions)
		{
			RaiseError(TEXT("CopyActions"), FString::Printf(TEXT("TargetIndex %d is out of range for event '%s'; it must be from 0 to %d, or -1 to append"),
				TargetIndex, *TargetEventName.ToString(), NumTargetActions));
			return RemovedBindings;
		}

		const Core::FEventHandle TargetHandle = MakeEventHandle(*Target, TargetEventName);
		TransactCollection(*Target, LOCTEXT("CopyActions", "Copy Subsonic Actions"), [Target, &TargetHandle, TargetIndex, &CopiedActions, &RemovedBindings](Core::FSubsonicEventCollectionDefinition& Definition)
		{
			Editor::EventCollectionEdits::PasteActions(*Target, Definition, TargetHandle, TargetIndex, CopiedActions);

			// Bindings no parameter of Target drives are dropped, logged and returned, then the rest rebound.
			const Core::BindingUtils::FStaleBindingsMap StaleBindings = RemoveAndLogStaleBindings(*Target, Definition);
			AppendRemovedBindings(*Target, StaleBindings, RemovedBindings);
			Definition.BindAllParameters();
		});
		return RemovedBindings;
	}
} // namespace UE::Subsonic

#undef LOCTEXT_NAMESPACE
