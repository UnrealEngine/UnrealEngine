// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicNameTypes.h"

#include "Algo/AnyOf.h"
#include "Editor.h"
#include "Internationalization/Internationalization.h"
#include "Math/UnrealMathUtility.h"
#include "ScopedTransaction.h"
#include "SubsonicEditorSubsystem.h"
#include "SubsonicEventCollectionObjects.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "SubsonicNameTypes"


namespace UE::Subsonic::Editor::NameTypes
{
	const FName MetaDataKey("SubsonicNameType");

	namespace NameTypesPrivate
	{
		const FNameProperty* FindNameProperty(const UScriptStruct& ActionStruct, FName PropertyName)
		{
			return FindFProperty<FNameProperty>(&ActionStruct, PropertyName);
		}

		USubsonicEditorSubsystem* FindEditorSubsystem()
		{
			return GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr;
		}
	} // namespace NameTypesPrivate

	TArray<FNameSlot> FindNameSlots(const UScriptStruct& ActionStruct)
	{
		TArray<FNameSlot> Slots;
		for (TFieldIterator<FNameProperty> PropertyIt(&ActionStruct); PropertyIt; ++PropertyIt)
		{
			const FString& NameType = PropertyIt->GetMetaData(MetaDataKey);
			if (!NameType.IsEmpty())
			{
				Slots.Add({ .PropertyName = PropertyIt->GetFName(), .NameType = FName(*NameType) });
			}
		}

		return Slots;
	}

	TArray<FNameSlot> FindUsedNameSlots(const UScriptStruct& ActionStruct, const Core::FSubsonicEventActionBase& Action)
	{
		TArray<FNameSlot> Slots = FindNameSlots(ActionStruct);
		Slots.RemoveAll([&Action](const FNameSlot& Slot)
		{
			return !Action.IsPropertyVisible(Slot.PropertyName);
		});
		return Slots;
	}

	FName GetSlotName(const UScriptStruct& ActionStruct, const void* ActionMemory, FName PropertyName)
	{
		if (const FNameProperty* Property = NameTypesPrivate::FindNameProperty(ActionStruct, PropertyName))
		{
			return Property->GetPropertyValue_InContainer(ActionMemory);
		}

		return NAME_None;
	}

	void SetSlotName(const UScriptStruct& ActionStruct, void* ActionMemory, FName PropertyName, FName Name)
	{
		if (const FNameProperty* Property = NameTypesPrivate::FindNameProperty(ActionStruct, PropertyName))
		{
			Property->SetPropertyValue_InContainer(ActionMemory, Name);
		}
	}

	void SetSlotNames(const UScriptStruct& ActionStruct, void* ActionMemory, TConstArrayView<FName> Names)
	{
		const TArray<FNameSlot> Slots = FindNameSlots(ActionStruct);
		const int32 NumNames = FMath::Min(Slots.Num(), Names.Num());
		for (int32 SlotIndex = 0; SlotIndex < NumNames; ++SlotIndex)
		{
			SetSlotName(ActionStruct, ActionMemory, Slots[SlotIndex].PropertyName, Names[SlotIndex]);
		}
	}

	FText GetDisplayName(FName NameType)
	{
		return FText::FromString(FName::NameToDisplayString(NameType.ToString(), false));
	}

	TArray<FName> CollectNames(const Core::FSubsonicEventCollectionDefinition& Definition, FName NameType)
	{
		TArray<FName> Names;
		Definition.ForEachEffectiveEvent([&Names, NameType](FName, const Core::FSubsonicEvent& Event, bool, const Core::FEventCollectionAncestorMetadata&)
		{
			for (const Core::FSubsonicEventActionDefinition& ActionDefinition : Event.GetActionCollection())
			{
				const TInstancedStruct<Core::FSubsonicEventActionBase>& Action = ActionDefinition.GetAction();
				const UScriptStruct* ActionStruct = Action.GetScriptStruct();
				const Core::FSubsonicEventActionBase* ActionBase = Action.GetPtr();
				if (!ActionStruct || !ActionBase)
				{
					continue;
				}

				for (const FNameSlot& Slot : FindUsedNameSlots(*ActionStruct, *ActionBase))
				{
					if (Slot.NameType != NameType)
					{
						continue;
					}

					const FName Name = GetSlotName(*ActionStruct, Action.GetMemory(), Slot.PropertyName);
					if (!Name.IsNone())
					{
						Names.AddUnique(Name);
					}
				}
			}
		});

		return Names;
	}

	TArray<FName> GetNamesToOffer(const USubsonicEventCollection& Collection, FName NameType)
	{
		TArray<FName> Names = CollectNames(Collection.GetDefinition(), NameType);

		// Without an editor subsystem nothing has been used, which leaves the alphabetical order.
		static const FNameRecency NoRecency;
		const USubsonicEditorSubsystem* EditorSubsystem = NameTypesPrivate::FindEditorSubsystem();
		const FNameRecency& Recency = EditorSubsystem ? EditorSubsystem->GetNameRecency() : NoRecency;
		Recency.Sort(NameType, Names);
		return Names;
	}

	void NoteNameUsed(FName NameType, FName Name)
	{
		if (USubsonicEditorSubsystem* EditorSubsystem = NameTypesPrivate::FindEditorSubsystem())
		{
			EditorSubsystem->GetNameRecency().Touch(NameType, Name);
		}
	}

	TArray<FName> GetCarriedNames(const UScriptStruct& NewStruct, const TInstancedStruct<Core::FSubsonicEventActionBase>* PreviousAction)
	{
		const TArray<FNameSlot> NewSlots = FindNameSlots(NewStruct);
		TArray<FName> CarriedNames;
		CarriedNames.Init(NAME_None, NewSlots.Num());

		if (!PreviousAction)
		{
			return CarriedNames;
		}

		const UScriptStruct* PreviousStruct = PreviousAction->GetScriptStruct();
		if (!PreviousStruct)
		{
			return CarriedNames;
		}

		TArray<FNameSlot> UnclaimedSlots = FindNameSlots(*PreviousStruct);
		for (int32 SlotIndex = 0; SlotIndex < NewSlots.Num(); ++SlotIndex)
		{
			const int32 PreviousIndex = UnclaimedSlots.IndexOfByPredicate([NameType = NewSlots[SlotIndex].NameType](const FNameSlot& Slot)
			{
				return Slot.NameType == NameType;
			});
			if (PreviousIndex != INDEX_NONE)
			{
				CarriedNames[SlotIndex] = GetSlotName(*PreviousStruct, PreviousAction->GetMemory(), UnclaimedSlots[PreviousIndex].PropertyName);
				UnclaimedSlots.RemoveAt(PreviousIndex);
			}
		}

		return CarriedNames;
	}

	FText GetNameError(const FString& Text)
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		if (Trimmed.Len() >= NAME_SIZE)
		{
			return FText::Format(LOCTEXT("NameTooLong", "A name must be shorter than {0} characters."), FText::AsNumber(NAME_SIZE));
		}

		if (Trimmed.Equals(FName(NAME_None).ToString(), ESearchCase::IgnoreCase))
		{
			return LOCTEXT("NameIsNone", "\"None\" cannot be used as a name.");
		}

		return FText::GetEmpty();
	}

	FName ParseName(const FString& Text)
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		if (Trimmed.IsEmpty() || !GetNameError(Trimmed).IsEmpty())
		{
			return NAME_None;
		}

		return FName(*Trimmed);
	}

	FText GetRenameError(const FString& Text, FName OldName, TConstArrayView<FName> ExistingNames)
	{
		const FText NameError = GetNameError(Text);
		if (!NameError.IsEmpty())
		{
			return NameError;
		}

		const FString Trimmed = Text.TrimStartAndEnd();
		const bool bIsTaken = !Trimmed.Equals(OldName.ToString(), ESearchCase::IgnoreCase) && Algo::AnyOf(ExistingNames, [&Trimmed](FName Name)
		{
			return Trimmed.Equals(Name.ToString(), ESearchCase::IgnoreCase);
		});
		if (bIsTaken)
		{
			return FText::Format(LOCTEXT("NameTaken", "\"{0}\" is already a name here, and renaming to it would merge the two."), FText::FromString(Trimmed));
		}

		return FText::GetEmpty();
	}

	int32 RenameName(Core::FSubsonicEventCollectionDefinition& Definition, FName NameType, FName OldName, FName NewName)
	{
		int32 NumRenamed = 0;
		if (OldName.IsNone() || NewName.IsNone())
		{
			return NumRenamed;
		}

		for (TPair<FName, Core::FSubsonicEvent>& EventPair : Definition.GetMutableEvents())
		{
			for (Core::FSubsonicEventActionDefinition& ActionDefinition : EventPair.Value.GetMutableActionCollection())
			{
				const UScriptStruct* ActionStruct = ActionDefinition.GetAction().GetScriptStruct();
				Core::FSubsonicEventActionBase* Action = ActionDefinition.GetMutableActionBase();
				if (!ActionStruct || !Action)
				{
					continue;
				}

				for (const FNameSlot& Slot : FindUsedNameSlots(*ActionStruct, *Action))
				{
					// FName equality ignores case, as the pool does, so every spelling of the old name follows.
					if (Slot.NameType == NameType && GetSlotName(*ActionStruct, Action, Slot.PropertyName) == OldName)
					{
						SetSlotName(*ActionStruct, Action, Slot.PropertyName, NewName);
						++NumRenamed;
					}
				}
			}
		}

		return NumRenamed;
	}

	int32 RenameName(USubsonicEventCollection& Collection, FName NameType, FName OldName, FName NewName)
	{
		if (OldName.IsNone() || NewName.IsNone())
		{
			return 0;
		}

		FScopedTransaction Transaction(FText::Format(LOCTEXT("RenameNameTransaction", "Rename '{0}' to '{1}'"), FText::FromName(OldName), FText::FromName(NewName)));
		Collection.Modify();
		const int32 NumRenamed = RenameName(Collection.GetMutableDefinition(), NameType, OldName, NewName);
		if (NumRenamed == 0)
		{
			Transaction.Cancel();
			return NumRenamed;
		}

		// Descendants read the renamed actions through this collection, but refresh their open editors only when told.
		Collection.PropagateChangeToLoadedDescendants();
		NoteNameUsed(NameType, NewName);
		return NumRenamed;
	}

	void FNameRecency::Touch(FName NameType, FName Name)
	{
		if (NameType.IsNone() || Name.IsNone())
		{
			return;
		}

		TArray<FName>& RecentNames = RecentNamesByType.FindOrAdd(NameType);
		RecentNames.Remove(Name);
		RecentNames.Insert(Name, 0);
		if (RecentNames.Num() > MaxRecentNames)
		{
			RecentNames.RemoveAt(MaxRecentNames, RecentNames.Num() - MaxRecentNames);
		}
	}

	void FNameRecency::Sort(FName NameType, TArray<FName>& InOutNames) const
	{
		TArray<FName> SortedNames;
		SortedNames.Reserve(InOutNames.Num());
		if (const TArray<FName>* RecentNames = RecentNamesByType.Find(NameType))
		{
			for (const FName RecentName : *RecentNames)
			{
				// The offered spelling is kept: names equal across case, but the list should read as the actions do.
				const int32 OfferedIndex = InOutNames.IndexOfByKey(RecentName);
				if (OfferedIndex != INDEX_NONE)
				{
					SortedNames.Add(InOutNames[OfferedIndex]);
					InOutNames.RemoveAt(OfferedIndex);
				}
			}
		}

		InOutNames.Sort([](const FName& A, const FName& B)
		{
			return A.LexicalLess(B);
		});
		SortedNames.Append(MoveTemp(InOutNames));
		InOutNames = MoveTemp(SortedNames);
	}
} // namespace UE::Subsonic::Editor::NameTypes

#undef LOCTEXT_NAMESPACE
