// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicAudioHandleTypes.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Editor.h"
#include "Internationalization/Internationalization.h"
#include "Math/UnrealMathUtility.h"
#include "ScopedTransaction.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicEditorSubsystem.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicParameterStore.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "SubsonicAudioHandleTypes"


namespace UE::Subsonic::Editor::AudioHandleTypes
{
	namespace AudioHandleTypesPrivate
	{
		// MakeDefaultName gives up past this number, which no collection's names come near.
		constexpr int32 MaxDefaultNameNumber = 999;

		USubsonicEditorSubsystem* FindEditorSubsystem()
		{
			return GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr;
		}

		// The key FNameRecency keeps the names of HandleType under: its path, since two modules can each declare a type
		// with the same short name.
		FName GetRecencyKey(const UScriptStruct& HandleType)
		{
			return FName(*HandleType.GetPathName());
		}

		// The entry of Name in Store when it is a name, else null.
		const FPropertyBagPropertyDesc* FindName(const FSubsonicParameterStore& Store, FName Name)
		{
			const FPropertyBagPropertyDesc* Desc = Store.FindPropertyDescByName(Name);
			return Desc && Core::DataStoreNames::IsAudioHandleParameter(*Desc) ? Desc : nullptr;
		}

		Core::FDataStoreHandle* GetMutableAudioHandle(FSubsonicParameterStore& Store, FName Name)
		{
			const FPropertyBagPropertyDesc* Desc = FindName(Store, Name);
			uint8* BagMemory = Store.GetParameters().GetMutableValue().GetMemory();
			return Desc && Desc->CachedProperty && BagMemory ? Desc->CachedProperty->ContainerPtrToValuePtr<Core::FDataStoreHandle>(BagMemory) : nullptr;
		}

		// Adds the local name entry Name of HandleType, Private as every name is (a cook keeps it anyway, see
		// FSubsonicParameterStore::IsKeptByCook), with the tags and description of CopyFrom when set. A local entry that holds
		// Name already stays as it is.
		void DeclareLocalHandle(Core::FSubsonicEventCollectionDefinition& Definition, FName Name, const UScriptStruct& HandleType, const Core::FDataStoreHandle* CopyFrom)
		{
			// Copied first: CopyFrom may point into the bag the entry is added to.
			const Core::FDataStoreHandle CopiedValue = CopyFrom ? *CopyFrom : Core::FDataStoreHandle();

			FSubsonicParameterStore& Parameters = Definition.GetMutableParameters();
			if (Parameters.GetParameters().AddProperty(Name, EPropertyBagPropertyType::Struct, &HandleType, false /* bOverwrite */) != EPropertyBagAlterationResult::Success)
			{
				return;
			}

			if (Core::FDataStoreHandle* Value = GetMutableAudioHandle(Parameters, Name))
			{
				*Value = CopiedValue;
			}
		}

		// Removes the local entry Name and its access level.
		void RemoveLocalHandle(Core::FSubsonicEventCollectionDefinition& Definition, FName Name)
		{
			FSubsonicParameterStore& Parameters = Definition.GetMutableParameters();
			Parameters.SetMemberAccess(Name, ESubsonicMemberAccess::Private);
			Parameters.RemoveParameter(Name);
		}

		// Declares or drops names after a name edit, rebinds, refreshes the loaded collections that reference Collection,
		// and tells the open editors, which refresh on a change to the collection.
		void FinishNameEdit(USubsonicEventCollection& Collection)
		{
			Collection.GetMutableDefinition().BindAllParameters();
			Collection.PropagateChangeToLoadedDescendants();
			Collection.PostEditChange();
		}
	} // namespace AudioHandleTypesPrivate

	TArray<FAudioHandleSlot> FindAudioHandleSlots(const UScriptStruct& ActionStruct)
	{
		return Core::DataStoreNames::FindAudioHandleSlots(ActionStruct);
	}

	TArray<FAudioHandleSlot> FindUsedAudioHandleSlots(const UScriptStruct& ActionStruct, const Core::FSubsonicEventActionBase& Action)
	{
		return Core::DataStoreNames::FindUsedAudioHandleSlots(ActionStruct, Action);
	}

	FName GetSlotName(const Core::FSubsonicEventActionBase& Action, FName MemberPath)
	{
		return Action.GetAudioHandleName(MemberPath);
	}

	void SetSlotName(Core::FSubsonicEventActionBase& Action, FName MemberPath, FName Name)
	{
		Action.SetAudioHandleName(MemberPath, Name);
	}

	void SetSlotNames(const UScriptStruct& ActionStruct, Core::FSubsonicEventActionBase& Action, TConstArrayView<FName> Names)
	{
		const TArray<FAudioHandleSlot> Slots = FindAudioHandleSlots(ActionStruct);
		const int32 NumNames = FMath::Min(Slots.Num(), Names.Num());
		for (int32 SlotIndex = 0; SlotIndex < NumNames; ++SlotIndex)
		{
			SetSlotName(Action, Slots[SlotIndex].MemberPath, Names[SlotIndex]);
		}
	}

	FText GetDisplayName(const UScriptStruct* HandleType)
	{
		return HandleType ? HandleType->GetDisplayNameText() : FText::GetEmpty();
	}

	FText GetPluralDisplayName(const UScriptStruct* HandleType)
	{
		static const FName NAME_PluralName("PluralName");
		if (HandleType && HandleType->HasMetaData(NAME_PluralName))
		{
			// Localizable as DisplayName is, keyed by the type's path, in a namespace of its own.
			return HandleType->GetMetaDataText(NAME_PluralName, TEXT("UObjectPluralNames"), HandleType->GetFullGroupName(false));
		}
		return GetDisplayName(HandleType);
	}

	TArray<FName> CollectNames(const Core::FSubsonicEventCollectionDefinition& Definition, const UScriptStruct& HandleType)
	{
		TArray<FName> Names;
		Definition.ForEachAudioHandle(HandleType, [&Names](FName Name, const Core::FDataStoreHandle&, bool)
		{
			Names.AddUnique(Name);
		});

		return Names;
	}

	TArray<FName> GetNamesToOffer(const USubsonicEventCollection& Collection, const UScriptStruct& HandleType)
	{
		TArray<FName> Names = CollectNames(Collection.GetDefinition(), HandleType);

		// Without an editor subsystem nothing has been used, which leaves the alphabetical order.
		static const FNameRecency NoRecency;
		const USubsonicEditorSubsystem* EditorSubsystem = AudioHandleTypesPrivate::FindEditorSubsystem();
		const FNameRecency& Recency = EditorSubsystem ? EditorSubsystem->GetNameRecency() : NoRecency;
		Recency.Sort(AudioHandleTypesPrivate::GetRecencyKey(HandleType), Names);
		return Names;
	}

	void NoteNameUsed(const UScriptStruct& HandleType, FName Name)
	{
		if (USubsonicEditorSubsystem* EditorSubsystem = AudioHandleTypesPrivate::FindEditorSubsystem())
		{
			EditorSubsystem->GetNameRecency().Touch(AudioHandleTypesPrivate::GetRecencyKey(HandleType), Name);
		}
	}

	TArray<FName> GetCarriedNames(const UScriptStruct& NewStruct, const TInstancedStruct<Core::FSubsonicEventActionBase>* PreviousAction)
	{
		const TArray<FAudioHandleSlot> NewSlots = FindAudioHandleSlots(NewStruct);
		TArray<FName> CarriedNames;
		CarriedNames.Init(NAME_None, NewSlots.Num());

		const UScriptStruct* PreviousStruct = PreviousAction ? PreviousAction->GetScriptStruct() : nullptr;
		const Core::FSubsonicEventActionBase* PreviousBase = PreviousAction ? PreviousAction->GetPtr() : nullptr;
		if (!PreviousStruct || !PreviousBase)
		{
			return CarriedNames;
		}

		TArray<FAudioHandleSlot> UnclaimedSlots = FindAudioHandleSlots(*PreviousStruct);
		for (int32 SlotIndex = 0; SlotIndex < NewSlots.Num(); ++SlotIndex)
		{
			const int32 PreviousIndex = UnclaimedSlots.IndexOfByPredicate([HandleType = NewSlots[SlotIndex].HandleType](const FAudioHandleSlot& Slot)
			{
				return Slot.HandleType == HandleType;
			});
			if (PreviousIndex != INDEX_NONE)
			{
				CarriedNames[SlotIndex] = GetSlotName(*PreviousBase, UnclaimedSlots[PreviousIndex].MemberPath);
				UnclaimedSlots.RemoveAt(PreviousIndex);
			}
		}

		return CarriedNames;
	}

	void AppendBoundNames(const Core::FSubsonicEventActionDefinition& ActionDefinition, TArray<FName>& InOutNames)
	{
		const UScriptStruct* ActionStruct = ActionDefinition.GetAction().GetScriptStruct();
		const Core::FSubsonicEventActionBase* Action = ActionDefinition.GetAction().GetPtr();
		if (!ActionStruct || !Action)
		{
			return;
		}

		for (const FAudioHandleSlot& Slot : FindUsedAudioHandleSlots(*ActionStruct, *Action))
		{
			const FName Name = GetSlotName(*Action, Slot.MemberPath);
			if (!Name.IsNone())
			{
				InOutNames.AddUnique(Name);
			}
		}
	}

	bool RebindClashingNames(const Core::FSubsonicEventCollectionDefinition& Definition, TConstArrayView<Core::FSubsonicEventActionDefinition*> Actions)
	{
		using namespace Core::CollectionUtilities;

		// Each name with the type of the first member that binds it, as SyncAudioHandles declares it.
		TMap<FName, const UScriptStruct*> BoundNames;
		for (const Core::FSubsonicEventActionDefinition* ActionDefinition : Actions)
		{
			const UScriptStruct* ActionStruct = ActionDefinition->GetAction().GetScriptStruct();
			const Core::FSubsonicEventActionBase* Action = ActionDefinition->GetAction().GetPtr();
			if (!ActionStruct || !Action)
			{
				continue;
			}

			for (const FAudioHandleSlot& Slot : FindUsedAudioHandleSlots(*ActionStruct, *Action))
			{
				const FName Name = GetSlotName(*Action, Slot.MemberPath);
				if (!Name.IsNone() && !BoundNames.Contains(Name))
				{
					BoundNames.Add(Name, Slot.HandleType);
				}
			}
		}

		TMap<FName, FName> NewNames;
		TSet<FName> TakenNewNames;
		for (const TPair<FName, const UScriptStruct*>& BoundName : BoundNames)
		{
			// An audio object of the member's type is shared, as picking its name in the selector does.
			const FNameInUse Use = FindNameInUse(Definition, BoundName.Key);
			if (!Use.IsSet() || (Use.Kind == FNameInUse::EKind::AudioHandle && Use.HandleType == BoundName.Value))
			{
				continue;
			}

			const FString BaseString = BoundName.Key.ToString();
			for (int32 Suffix = 1; ; ++Suffix)
			{
				// The base gives up its tail to make room for the suffix, as an FName must stay shorter than NAME_SIZE.
				const FString SuffixString = FString::Printf(TEXT("_%d"), Suffix);
				const FName Candidate = FInstancedPropertyBag::SanitizePropertyName(BaseString.Left(NAME_SIZE - 1 - SuffixString.Len()) + SuffixString);
				if (!FindNameInUse(Definition, Candidate).IsSet() && !BoundNames.Contains(Candidate) && !TakenNewNames.Contains(Candidate))
				{
					NewNames.Add(BoundName.Key, Candidate);
					TakenNewNames.Add(Candidate);
					break;
				}
			}
		}

		if (NewNames.IsEmpty())
		{
			return false;
		}

		for (Core::FSubsonicEventActionDefinition* ActionDefinition : Actions)
		{
			const UScriptStruct* ActionStruct = ActionDefinition->GetAction().GetScriptStruct();
			Core::FSubsonicEventActionBase* Action = ActionDefinition->GetMutableActionBase();
			if (!ActionStruct || !Action)
			{
				continue;
			}

			for (const FAudioHandleSlot& Slot : FindUsedAudioHandleSlots(*ActionStruct, *Action))
			{
				if (const FName* NewName = NewNames.Find(GetSlotName(*Action, Slot.MemberPath)))
				{
					SetSlotName(*Action, Slot.MemberPath, *NewName);
				}
			}
		}

		return true;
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

		return FInstancedPropertyBag::SanitizePropertyName(Trimmed);
	}

	FName MakeDefaultName(const UScriptStruct& HandleType, TFunctionRef<bool(FName)> IsNameFree)
	{
		const FString& Base = HandleType.GetMetaData(TEXT("DefaultName"));
		if (Base.IsEmpty())
		{
			return NAME_None;
		}

		for (int32 Number = 1; Number <= AudioHandleTypesPrivate::MaxDefaultNameNumber; ++Number)
		{
			const FName Candidate = ParseName(FString::Printf(TEXT("%s_%02d"), *Base, Number));
			if (!Candidate.IsNone() && IsNameFree(Candidate))
			{
				return Candidate;
			}
		}

		return NAME_None;
	}

	FText GetNewNameError(const Core::FSubsonicEventCollectionDefinition& Definition, const UScriptStruct& HandleType, const FString& Text)
	{
		const FText NameError = GetNameError(Text);
		const FName Name = NameError.IsEmpty() ? ParseName(Text) : NAME_None;
		if (Name.IsNone())
		{
			return NameError;
		}

		const Core::CollectionUtilities::FNameInUse Use = Core::CollectionUtilities::FindNameInUse(Definition, Name);
		const bool bIsNameOfType = Use.Kind == Core::CollectionUtilities::FNameInUse::EKind::AudioHandle && Use.HandleType == &HandleType;
		if (Use.IsSet() && !bIsNameOfType)
		{
			return FText::Format(LOCTEXT("NameInUse", "\"{0}\" is already {1}."), FText::FromName(Name), Core::CollectionUtilities::DescribeNameInUse(Use));
		}

		return FText::GetEmpty();
	}

	FText GetRenameError(const Core::FSubsonicEventCollectionDefinition& Definition, const FString& Text, FName OldName)
	{
		const FText NameError = GetNameError(Text);
		const FName Name = NameError.IsEmpty() ? ParseName(Text) : NAME_None;
		if (Name.IsNone())
		{
			return NameError;
		}

		// FName equality ignores case, so another spelling of the old name corrects its display rather than clashing.
		if (Name == OldName)
		{
			return FText::GetEmpty();
		}

		const Core::CollectionUtilities::FNameInUse Use = Core::CollectionUtilities::FindNameInUse(Definition, Name);
		if (Use.IsSet())
		{
			return FText::Format(LOCTEXT("RenameInUse", "\"{0}\" is already {1}, and names must be unique."), FText::FromName(Name), Core::CollectionUtilities::DescribeNameInUse(Use));
		}

		return FText::GetEmpty();
	}

	bool RenameHandle(Core::FSubsonicEventCollectionDefinition& Definition, const UScriptStruct& HandleType, FName OldName, FName NewName)
	{
		using namespace AudioHandleTypesPrivate;

		const FName NewBagName = NewName.IsNone() ? NAME_None : FInstancedPropertyBag::SanitizePropertyName(NewName);
		if (OldName.IsNone() || NewBagName.IsNone() || OldName.IsEqual(NewBagName, ENameCase::CaseSensitive))
		{
			return false;
		}

		// Only the collection declaring a handle renames it.
		FSubsonicParameterStore& Parameters = Definition.GetMutableParameters();
		const FPropertyBagPropertyDesc* LocalDesc = FindName(Parameters, OldName);
		if (!LocalDesc || Core::DataStoreNames::GetAudioHandleType(*LocalDesc) != &HandleType)
		{
			return false;
		}

		// A rename replaces no other entry. FName equality ignores case, so a new spelling of the handle's own name is that
		// handle.
		if (NewBagName != OldName && Parameters.HasParameter(NewBagName))
		{
			return false;
		}

		// Removed and declared again rather than renamed in the bag, which refuses a new spelling of the same name.
		const Core::FDataStoreHandle* LocalValue = Core::DataStoreNames::FindAudioHandle(Parameters, *LocalDesc);
		const Core::FDataStoreHandle Value = LocalValue ? *LocalValue : Core::FDataStoreHandle();
		RemoveLocalHandle(Definition, OldName);
		DeclareLocalHandle(Definition, NewBagName, HandleType, &Value);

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

				for (const FAudioHandleSlot& Slot : FindUsedAudioHandleSlots(*ActionStruct, *Action))
				{
					// FName equality ignores case, so every spelling of the old name follows.
					if (Slot.HandleType == &HandleType && GetSlotName(*Action, Slot.MemberPath) == OldName)
					{
						SetSlotName(*Action, Slot.MemberPath, NewBagName);
					}
				}
			}
		}

		return true;
	}

	bool IsLocalHandle(const Core::FSubsonicEventCollectionDefinition& Definition, const UScriptStruct& HandleType, FName Name)
	{
		const FPropertyBagPropertyDesc* Desc = AudioHandleTypesPrivate::FindName(Definition.GetParameters(), Name);
		return Desc && Core::DataStoreNames::GetAudioHandleType(*Desc) == &HandleType;
	}

	bool RenameHandle(USubsonicEventCollection& Collection, const UScriptStruct& HandleType, FName OldName, FName NewName)
	{
		if (OldName.IsNone() || NewName.IsNone())
		{
			return false;
		}

		FScopedTransaction Transaction(FText::Format(LOCTEXT("RenameHandleTransaction", "Rename '{0}' to '{1}'"), FText::FromName(OldName), FText::FromName(NewName)));
		Collection.Modify();
		if (!RenameHandle(Collection.GetMutableDefinition(), HandleType, OldName, NewName))
		{
			Transaction.Cancel();
			return false;
		}

		AudioHandleTypesPrivate::FinishNameEdit(Collection);
		NoteNameUsed(HandleType, FInstancedPropertyBag::SanitizePropertyName(NewName));
		return true;
	}

	FName ParseTag(const FString& Text)
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		if (Trimmed.IsEmpty() || !GetNameError(Trimmed).IsEmpty())
		{
			return NAME_None;
		}

		return FName(*Trimmed);
	}

	bool WouldChangeHandleTags(const Core::FSubsonicEventCollectionDefinition& Definition, FName Name, TArray<FName> Tags)
	{
		Core::DataStoreNames::NormalizeTags(Tags);
		const FSubsonicParameterStore& Parameters = Definition.GetParameters();
		const FPropertyBagPropertyDesc* Desc = AudioHandleTypesPrivate::FindName(Parameters, Name);
		const Core::FDataStoreHandle* Value = Desc ? Core::DataStoreNames::FindAudioHandle(Parameters, *Desc) : nullptr;
		return Value && Value->Tags != Tags;
	}

	void SetHandleTags(Core::FSubsonicEventCollectionDefinition& Definition, FName Name, TArray<FName> Tags)
	{
		Core::DataStoreNames::NormalizeTags(Tags);
		Core::FDataStoreHandle* MutableValue = AudioHandleTypesPrivate::GetMutableAudioHandle(Definition.GetMutableParameters(), Name);
		if (MutableValue)
		{
			MutableValue->Tags = MoveTemp(Tags);
		}
	}

	bool SetHandleTags(USubsonicEventCollection& Collection, FName Name, TArray<FName> Tags)
	{
		if (!WouldChangeHandleTags(Collection.GetDefinition(), Name, Tags))
		{
			return false;
		}

		FScopedTransaction Transaction(FText::Format(LOCTEXT("SetHandleTagsTransaction", "Set the tags of '{0}'"), FText::FromName(Name)));
		Collection.Modify();
		SetHandleTags(Collection.GetMutableDefinition(), Name, MoveTemp(Tags));
		Collection.PropagateChangeToLoadedDescendants();
		Collection.PostEditChange();
		return true;
	}

	TArray<FName> CollectTagsInUse(const USubsonicEventCollection& Collection)
	{
		TArray<FName> Tags;
		const Core::FSubsonicEventCollectionDefinition& Definition = Collection.GetDefinition();
		Definition.ForEachEffectiveParameter([&Definition, &Tags](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess, bool, const Core::FEventCollectionAncestorMetadata&)
		{
			const FSubsonicParameterStore* SourceStore = nullptr;
			const FPropertyBagPropertyDesc* SourceDesc = Definition.FindEffectiveCollectionParameterDesc(Desc.Name, SourceStore);
			if (const Core::FDataStoreHandle* Value = SourceDesc && SourceStore ? Core::DataStoreNames::FindAudioHandle(*SourceStore, *SourceDesc) : nullptr)
			{
				for (const FName Tag : Value->Tags)
				{
					Tags.AddUnique(Tag);
				}
			}
		});

		TSet<FSoftObjectPath> LoadedPaths = { FSoftObjectPath(&Collection) };
		for (TObjectIterator<USubsonicEventCollection> CollectionIt; CollectionIt; ++CollectionIt)
		{
			const USubsonicEventCollection* Candidate = *CollectionIt;
			if (Candidate == &Collection || !IsValid(Candidate) || Candidate->HasAnyFlags(RF_ClassDefaultObject))
			{
				continue;
			}

			LoadedPaths.Add(FSoftObjectPath(Candidate));
			if (Candidate->GetDefinition().GetEffectiveAncestors().Contains(&Definition))
			{
				Core::DataStoreNames::AppendAudioHandleTags(Candidate->GetDefinition().GetParameters(), Tags);
			}
		}

		if (const USubsonicEditorSubsystem* EditorSubsystem = AudioHandleTypesPrivate::FindEditorSubsystem())
		{
			TMap<FSoftObjectPath, TArray<FSoftObjectPath>> ChildrenByParent;
			EditorSubsystem->ForEachCollection([&ChildrenByParent](const FSoftObjectPath& Path, const FSubsonicCollectionRegistryEntry& Entry)
			{
				for (const FSoftObjectPath& Parent : Entry.Parents)
				{
					ChildrenByParent.FindOrAdd(Parent).Add(Path);
				}
			});

			TSet<FSoftObjectPath> Descendants;
			TArray<FSoftObjectPath> PendingParents = { FSoftObjectPath(&Collection) };
			while (!PendingParents.IsEmpty())
			{
				const FSoftObjectPath Parent = PendingParents.Pop();
				if (const TArray<FSoftObjectPath>* Children = ChildrenByParent.Find(Parent))
				{
					for (const FSoftObjectPath& Child : *Children)
					{
						bool bIsAlreadyReached = false;
						Descendants.Add(Child, &bIsAlreadyReached);
						if (!bIsAlreadyReached)
						{
							PendingParents.Add(Child);
						}
					}
				}
			}

			for (const FSoftObjectPath& Descendant : Descendants)
			{
				const FSubsonicCollectionRegistryEntry* Entry = LoadedPaths.Contains(Descendant) ? nullptr : EditorSubsystem->FindCollection(Descendant);
				if (Entry)
				{
					for (const FName Tag : Entry->AudioHandleTags)
					{
						Tags.AddUnique(Tag);
					}
				}
			}
		}

		Tags.Sort(FNameLexicalLess());
		return Tags;
	}

	FText GetHandleDescription(const Core::FSubsonicEventCollectionDefinition& Definition, FName Name)
	{
		const FSubsonicParameterStore* SourceStore = nullptr;
		const FPropertyBagPropertyDesc* Desc = Name.IsNone() ? nullptr : Definition.FindEffectiveCollectionParameterDesc(Name, SourceStore);
		const Core::FDataStoreHandle* Value = Desc && SourceStore ? Core::DataStoreNames::FindAudioHandle(*SourceStore, *Desc) : nullptr;
		return Value ? Value->Description : FText::GetEmpty();
	}

	bool WouldChangeHandleDescription(const Core::FSubsonicEventCollectionDefinition& Definition, FName Name, const FText& Description)
	{
		const FSubsonicParameterStore& Parameters = Definition.GetParameters();
		const FPropertyBagPropertyDesc* Desc = AudioHandleTypesPrivate::FindName(Parameters, Name);
		const Core::FDataStoreHandle* Value = Desc ? Core::DataStoreNames::FindAudioHandle(Parameters, *Desc) : nullptr;
		return Value && !Value->Description.ToString().Equals(Description.ToString(), ESearchCase::CaseSensitive);
	}

	void SetHandleDescription(Core::FSubsonicEventCollectionDefinition& Definition, FName Name, const FText& Description)
	{
		Core::FDataStoreHandle* MutableValue = AudioHandleTypesPrivate::GetMutableAudioHandle(Definition.GetMutableParameters(), Name);
		if (MutableValue)
		{
			MutableValue->Description = Description;
		}
	}

	bool SetHandleDescription(USubsonicEventCollection& Collection, FName Name, const FText& Description)
	{
		if (!WouldChangeHandleDescription(Collection.GetDefinition(), Name, Description))
		{
			return false;
		}

		FScopedTransaction Transaction(FText::Format(LOCTEXT("SetHandleDescriptionTransaction", "Set the description of '{0}'"), FText::FromName(Name)));
		Collection.Modify();
		SetHandleDescription(Collection.GetMutableDefinition(), Name, Description);
		Collection.PropagateChangeToLoadedDescendants();
		Collection.PostEditChange();
		return true;
	}

	void FNameRecency::Touch(FName HandleType, FName Name)
	{
		if (HandleType.IsNone() || Name.IsNone())
		{
			return;
		}

		TArray<FName>& RecentNames = RecentNamesByType.FindOrAdd(HandleType);
		RecentNames.Remove(Name);
		RecentNames.Insert(Name, 0);
		if (RecentNames.Num() > MaxRecentNames)
		{
			RecentNames.RemoveAt(MaxRecentNames, RecentNames.Num() - MaxRecentNames);
		}
	}

	void FNameRecency::Sort(FName HandleType, TArray<FName>& InOutNames) const
	{
		TArray<FName> SortedNames;
		SortedNames.Reserve(InOutNames.Num());
		if (const TArray<FName>* RecentNames = RecentNamesByType.Find(HandleType))
		{
			for (const FName RecentName : *RecentNames)
			{
				// The offered spelling is kept: names equal across case, but the list should read as the entries do.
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
} // namespace UE::Subsonic::Editor::AudioHandleTypes

#undef LOCTEXT_NAMESPACE
