// Copyright Epic Games, Inc. All Rights Reserved.

#include "Wardrobe/CharacterWardrobeTool.h"

#include "Algo/AnyOf.h"
#include "Algo/Copy.h"
#include "Tools/Wardrobe/CharacterWardrobeItemState.h"
#include "Tools/Wardrobe/CharacterWardrobeToolConfig.h"
#include "MetaHumanCharacterPaletteItem.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanCollectionPipeline.h"
#include "MetaHumanInstance.h"
#include "MetaHumanPaletteItemPath.h"
#include "MetaHumanPipelineSlotSelection.h"
#include "MetaHumanWardrobeItem.h"
#include "UObject/SoftObjectPath.h"
#include "StructUtils/PropertyBag.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterWardrobeTool)

void UCharacterWardrobeTool::Initialize(const FInitParams& InParams)
{
	Collection = InParams.Collection;
	Config = InParams.Config;
	ResolveMaterialEditConfig = InParams.ResolveMaterialEditConfig;
}

const UMetaHumanInstance* UCharacterWardrobeTool::GetCharacterInstance() const
{
	if (!IsValid(Collection))
	{
		return nullptr;
	}

	// GetDefaultInstance returns TNotNull; decay to a raw pointer so callers can null-check uniformly.
	return Collection->GetDefaultInstance();
}

TArray<FName> UCharacterWardrobeTool::GetVisibleSlots() const
{
	TArray<FName> VisibleSlots;

	if (!IsValid(Collection))
	{
		return VisibleSlots;
	}

	const UMetaHumanCollectionPipeline* Pipeline = Collection->GetPipeline();
	if (!IsValid(Pipeline))
	{
		return VisibleSlots;
	}

	const UMetaHumanCharacterPipelineSpecification* Specification = Pipeline->GetSpecification();
	if (!IsValid(Specification))
	{
		return VisibleSlots;
	}

	for (const TPair<FName, FMetaHumanCharacterPipelineSlot>& SlotPair : Specification->Slots)
	{
		const FName SlotName = SlotPair.Key;
		const FMetaHumanCharacterPipelineSlot& Slot = SlotPair.Value;

		// Skip the reserved Character slot, hidden slots, and virtual slots (which forward to a real slot).
		if (SlotName == UE::MetaHuman::CharacterPipelineSlots::Character)
		{
			continue;
		}

		if (!Slot.bVisibleToUser || Slot.TargetSlot != NAME_None)
		{
			continue;
		}

		VisibleSlots.Add(SlotName);
	}

	VisibleSlots.Sort(FNameLexicalLess());
	return VisibleSlots;
}

bool UCharacterWardrobeTool::DoesSlotAllowMultipleSelection(FName SlotName) const
{
	if (!IsValid(Collection))
	{
		return false;
	}

	const UMetaHumanCollectionPipeline* Pipeline = Collection->GetPipeline();
	if (!IsValid(Pipeline))
	{
		return false;
	}

	if (const FMetaHumanCharacterPipelineSlot* Slot = Pipeline->GetSpecification()->Slots.Find(SlotName))
	{
		return Slot->bAllowsMultipleSelection;
	}

	return false;
}

TArray<FMetaHumanCharacterPaletteItem> UCharacterWardrobeTool::GetSlotItems(FName SlotName) const
{
	TArray<FMetaHumanCharacterPaletteItem> SlotItems;

	if (IsValid(Collection))
	{
		Algo::CopyIf(Collection->GetItems(), SlotItems, [SlotName](const FMetaHumanCharacterPaletteItem& Item)
		{
			return Item.SlotName == SlotName;
		});
	}

	return SlotItems;
}

const UCharacterWardrobeToolConfig* UCharacterWardrobeTool::GetConfig() const
{
	return Config;
}

const UMetaHumanCollectionEditorPipeline* UCharacterWardrobeTool::GetEditorPipeline() const
{
	return Collection ? Collection->GetEditorPipeline() : nullptr;
}

TArray<FMetaHumanCharacterPaletteItem> UCharacterWardrobeTool::GetDefaultItemsForSlot(FName SlotName) const
{
	TArray<FMetaHumanCharacterPaletteItem> DefaultItems;

	const UMetaHumanCollectionPipeline* Pipeline = IsValid(Collection) ? Collection->GetPipeline() : nullptr;
	if (!IsValid(Pipeline) || !Config)
	{
		return DefaultItems;
	}

	if (!Config->SupportsPipeline(Pipeline->GetClass()))
	{
		return DefaultItems;
	}

	const FCharacterWardrobeSlotCatalog* SlotCatalog = Config->FindSlotCatalog(SlotName);
	if (!SlotCatalog)
	{
		return DefaultItems;
	}

	for (const TSoftObjectPtr<UMetaHumanWardrobeItem>& ItemPtr : SlotCatalog->Items)
	{
		UMetaHumanWardrobeItem* Item = ItemPtr.LoadSynchronous();

		// Only external items can be offered: activating one copies it into the edited Collection by
		// reference, which internal subobject items don't support.
		if (IsValid(Item) && Item->IsExternal())
		{
			FMetaHumanCharacterPaletteItem& Entry = DefaultItems.AddDefaulted_GetRef();
			Entry.SlotName = SlotName;
			Entry.WardrobeItem = Item;
		}
	}

	return DefaultItems;
}

bool UCharacterWardrobeTool::ContainsWardrobeItem(FName SlotName, const UMetaHumanWardrobeItem* WardrobeItem) const
{
	if (!IsValid(Collection) || !IsValid(WardrobeItem))
	{
		return false;
	}

	// Match on the Wardrobe Item's asset path: externally authored items are stored in the Collection by
	// reference, so a slot item's Wardrobe Item shares the offered asset's path.
	const FSoftObjectPath WardrobeItemPath(WardrobeItem);
	return Algo::AnyOf(GetSlotItems(SlotName), [&WardrobeItemPath](const FMetaHumanCharacterPaletteItem& Item)
	{
		return FSoftObjectPath(Item.WardrobeItem.Get()) == WardrobeItemPath;
	});
}

bool UCharacterWardrobeTool::AddWardrobeItem(FName SlotName, UMetaHumanWardrobeItem* WardrobeItem, FMetaHumanPaletteItemKey& OutKey)
{
	OutKey.Reset();

	if (!IsValid(Collection) || !IsValid(WardrobeItem))
	{
		return false;
	}

	MarkModified();

	if (!Collection->TryAddItemFromWardrobeItem(SlotName, WardrobeItem, OutKey))
	{
		return false;
	}

	NotifyCommitted();
	return true;
}

bool UCharacterWardrobeTool::AddPrincipalAsset(FName SlotName, const FSoftObjectPath& PrincipalAsset, FMetaHumanPaletteItemKey& OutKey)
{
	OutKey.Reset();

	if (!IsValid(Collection) || PrincipalAsset.IsNull())
	{
		return false;
	}

	MarkModified();

	if (!Collection->TryAddItemFromPrincipalAsset(SlotName, PrincipalAsset, OutKey))
	{
		return false;
	}

	NotifyCommitted();
	return true;
}

bool UCharacterWardrobeTool::IsPrincipalAssetCompatibleWithSlot(FName SlotName, const UClass* AssetClass) const
{
	if (!IsValid(Collection) || !IsValid(AssetClass))
	{
		return false;
	}

	const UMetaHumanCollectionEditorPipeline* EditorPipeline = Collection->GetEditorPipeline();
	if (!IsValid(EditorPipeline))
	{
		return false;
	}

	return EditorPipeline->IsPrincipalAssetClassCompatibleWithSlot(SlotName, AssetClass);
}

bool UCharacterWardrobeTool::RemoveItem(const FMetaHumanPaletteItemKey& Key)
{
	return RemoveItems(MakeArrayView(&Key, 1)) > 0;
}

int32 UCharacterWardrobeTool::RemoveItems(TConstArrayView<FMetaHumanPaletteItemKey> Keys)
{
	if (!IsValid(Collection) || Keys.IsEmpty())
	{
		return 0;
	}

	MarkModified();

	int32 NumRemoved = 0;
	for (const FMetaHumanPaletteItemKey& Key : Keys)
	{
		if (Collection->TryRemoveItem(Key))
		{
			++NumRemoved;
		}
	}

	// Broadcast (and repaint / persist) only once, and only if something actually changed.
	if (NumRemoved > 0)
	{
		NotifyCommitted();
	}

	return NumRemoved;
}

const FMetaHumanCharacterPaletteItem* UCharacterWardrobeTool::FindItemMovableToSlot(const FMetaHumanPaletteItemKey& Key, FName NewSlotName) const
{
	if (!Collection || Key.IsNull())
	{
		return nullptr;
	}

	const FMetaHumanCharacterPaletteItem* ExistingItem = Collection->GetItems().FindByPredicate([&Key](const FMetaHumanCharacterPaletteItem& Item)
	{
		return Item.GetItemKey() == Key;
	});

	if (!ExistingItem || ExistingItem->SlotName == NewSlotName)
	{
		return nullptr;
	}

	// The Wardrobe Item is an external asset, so it can be pending deletion while the Collection still references it.
	const UMetaHumanWardrobeItem* WardrobeItem = GetValid(ExistingItem->WardrobeItem);
	if (!WardrobeItem)
	{
		return nullptr;
	}

	if (!GetVisibleSlots().Contains(NewSlotName))
	{
		return nullptr;
	}

	const UMetaHumanCollectionEditorPipeline* EditorPipeline = Collection->GetEditorPipeline();
	if (!EditorPipeline
		|| EditorPipeline->TestWardrobeItemCompatibilityWithSlot(NewSlotName, WardrobeItem) != EMetaHumanWardrobeItemCompatibility::Add)
	{
		return nullptr;
	}

	return ExistingItem;
}

bool UCharacterWardrobeTool::CanMoveItemToSlot(const FMetaHumanPaletteItemKey& Key, FName NewSlotName) const
{
	return FindItemMovableToSlot(Key, NewSlotName) != nullptr;
}

int32 UCharacterWardrobeTool::MoveItemsToSlot(TConstArrayView<FMetaHumanPaletteItemKey> Keys, FName NewSlotName)
{
	int32 NumMoved = 0;
	bool bMarkedModified = false;

	for (const FMetaHumanPaletteItemKey& Key : Keys)
	{
		const FMetaHumanCharacterPaletteItem* ExistingItem = FindItemMovableToSlot(Key, NewSlotName);
		if (!ExistingItem)
		{
			continue;
		}

		const FName OldSlotName = ExistingItem->SlotName;

		// Copy before replacing: the replace overwrites the array element ExistingItem points at.
		FMetaHumanCharacterPaletteItem MovedItem = *ExistingItem;
		MovedItem.SlotName = NewSlotName;

		if (!bMarkedModified)
		{
			MarkModified();
			bMarkedModified = true;
		}

		// The key doesn't include the slot, so the replacement can't collide with another item.
		if (!Collection->TryReplaceItem(Key, MovedItem))
		{
			continue;
		}

		++NumMoved;

		// Replacing an item doesn't touch slot selections the way removing one does, so a worn item's selection
		// still names the old slot and has to be moved by hand.
		TNotNull<UMetaHumanInstance*> Instance = Collection->GetMutableDefaultInstance();
		const FMetaHumanPipelineSlotSelection OldSelection(OldSlotName, Key);
		if (Instance->ContainsSlotSelection(OldSelection))
		{
			Instance->Modify();
			ensure(Instance->TryRemoveSlotSelection(OldSelection));

			if (DoesSlotAllowMultipleSelection(NewSlotName))
			{
				ensure(Instance->TryAddSlotSelection(FMetaHumanPipelineSlotSelection(NewSlotName, Key)));
			}
			else
			{
				// Single-selection slot: replace whatever is currently selected.
				Instance->SetSingleSlotSelection(NewSlotName, Key);
			}
		}
	}

	if (NumMoved > 0)
	{
		// Replacing an item clears the Collection's built data, but only a selection change clears the Instance's
		// assembly output. Without this, moving an unworn item leaves the Instance looking assembled over invalid
		// built data, so the host skips the rebuild and parameter previews stop working.
		Collection->GetMutableDefaultInstance()->ClearAssemblyOutput();

		// Broadcast (and repaint / persist) only once, however many items moved.
		NotifyCommitted();
	}

	return NumMoved;
}

bool UCharacterWardrobeTool::MoveItemToSlot(const FMetaHumanPaletteItemKey& Key, FName NewSlotName)
{
	return MoveItemsToSlot(MakeArrayView(&Key, 1), NewSlotName) > 0;
}

bool UCharacterWardrobeTool::IsWorn(FName SlotName, const FMetaHumanPaletteItemKey& Key) const
{
	if (!IsValid(Collection))
	{
		return false;
	}

	const UMetaHumanInstance* Instance = Collection->GetDefaultInstance();
	const FMetaHumanPipelineSlotSelection Selection(SlotName, Key);
	return Instance->ContainsSlotSelection(Selection);
}

void UCharacterWardrobeTool::SetWorn(FName SlotName, const FMetaHumanPaletteItemKey& Key, bool bWorn)
{
	if (!IsValid(Collection))
	{
		return;
	}

	TNotNull<UMetaHumanInstance*> Instance = Collection->GetMutableDefaultInstance();

	const FMetaHumanPipelineSlotSelection Selection(SlotName, Key);

	// No-op if the item is already in the requested state.
	if (bWorn == Instance->ContainsSlotSelection(Selection))
	{
		return;
	}

	MarkModified();
	Instance->Modify();

	if (bWorn)
	{
		if (DoesSlotAllowMultipleSelection(SlotName))
		{
			ensure(Instance->TryAddSlotSelection(Selection));
		}
		else
		{
			// Single-selection slot: replace whatever is currently selected.
			Instance->SetSingleSlotSelection(SlotName, Key);
		}
	}
	else
	{
		ensure(Instance->TryRemoveSlotSelection(Selection));
	}

	NotifyCommitted();
}

void UCharacterWardrobeTool::ToggleWorn(FName SlotName, const FMetaHumanPaletteItemKey& Key)
{
	SetWorn(SlotName, Key, !IsWorn(SlotName, Key));
}

TArray<FName> UCharacterWardrobeTool::GetInstanceParameterNames(const FMetaHumanPaletteItemKey& Key) const
{
	TArray<FName> ParameterNames;

	const UMetaHumanInstance* Instance = GetCharacterInstance();
	if (!IsValid(Instance))
	{
		return ParameterNames;
	}

	const FInstancedPropertyBag Parameters = Instance->GetCurrentInstanceParametersForItem(FMetaHumanPaletteItemPath(Key));
	if (const UPropertyBag* BagStruct = Parameters.GetPropertyBagStruct())
	{
		for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
		{
			ParameterNames.Add(Desc.Name);
		}
	}

	return ParameterNames;
}

bool UCharacterWardrobeTool::HasInstanceParameter(const FMetaHumanPaletteItemKey& Key, FName ParameterName) const
{
	const UMetaHumanInstance* Instance = GetCharacterInstance();
	if (!IsValid(Instance))
	{
		return false;
	}

	const FInstancedPropertyBag Parameters = Instance->GetCurrentInstanceParametersForItem(FMetaHumanPaletteItemPath(Key));
	return Parameters.FindPropertyDescByName(ParameterName) != nullptr;
}

bool UCharacterWardrobeTool::SetInstanceParameterValue(const FMetaHumanPaletteItemKey& Key, FName ParameterName, TFunctionRef<EPropertyBagResult(FInstancedPropertyBag&, FName)> SetValue)
{
	// Read the parameter's type / current value from the built Collection; the resulting override is written
	// to the primary Collection by ApplyInstanceParameterOverride below.
	const UMetaHumanInstance* Instance = GetCharacterInstance();
	if (!IsValid(Instance))
	{
		return false;
	}

	const FMetaHumanPaletteItemPath ItemPath(Key);
	const FInstancedPropertyBag CurrentParameters = Instance->GetCurrentInstanceParametersForItem(ItemPath);
	const FPropertyBagPropertyDesc* ParameterDesc = CurrentParameters.FindPropertyDescByName(ParameterName);
	if (!ParameterDesc || !ParameterDesc->CachedProperty)
	{
		return false;
	}

	// Build a single-property bag; OverrideInstanceParameters merges it into any existing overrides, so
	// only this parameter is affected.
	FInstancedPropertyBag ParameterBag;
	if (ParameterBag.AddProperty(ParameterName, ParameterDesc->CachedProperty) != EPropertyBagAlterationResult::Success)
	{
		return false;
	}

	if (SetValue(ParameterBag, ParameterName) != EPropertyBagResult::Success)
	{
		return false;
	}

	const EMetaHumanInstanceParameterOverrideResult Result = ApplyInstanceParameterOverride(ItemPath, ParameterBag);
	return Result != EMetaHumanInstanceParameterOverrideResult::NoParametersWereModified;
}

bool UCharacterWardrobeTool::SetInstanceParameter(const FMetaHumanPaletteItemKey& Key, FName ParameterName, bool bValue)
{
	return SetInstanceParameterValue(Key, ParameterName, [bValue](FInstancedPropertyBag& Bag, FName Name)
									 {
										 return Bag.SetValueBool(Name, bValue);
									 });
}

bool UCharacterWardrobeTool::SetInstanceParameter(const FMetaHumanPaletteItemKey& Key, FName ParameterName, float Value)
{
	return SetInstanceParameterValue(Key, ParameterName, [Value](FInstancedPropertyBag& Bag, FName Name)
									 {
										 return Bag.SetValueFloat(Name, Value);
									 });
}

bool UCharacterWardrobeTool::SetInstanceParameter(const FMetaHumanPaletteItemKey& Key, FName ParameterName, int32 Value)
{
	return SetInstanceParameterValue(Key, ParameterName, [Value](FInstancedPropertyBag& Bag, FName Name)
									 {
										 return Bag.SetValueInt32(Name, Value);
									 });
}

bool UCharacterWardrobeTool::SetInstanceParameter(const FMetaHumanPaletteItemKey& Key, FName ParameterName, const FLinearColor& Value)
{
	return SetInstanceParameterValue(Key, ParameterName, [&Value](FInstancedPropertyBag& Bag, FName Name)
									 {
										 return Bag.SetValueStruct(Name, Value);
									 });
}

EMetaHumanInstanceParameterOverrideResult UCharacterWardrobeTool::SetInstanceParameters(const FMetaHumanPaletteItemKey& Key, const FInstancedPropertyBag& Parameters)
{
	if (!IsValid(Collection)
		|| !Parameters.GetPropertyBagStruct()
		|| Parameters.GetPropertyBagStruct()->GetPropertyDescs().IsEmpty())
	{
		return EMetaHumanInstanceParameterOverrideResult::NoParametersWereModified;
	}

	return ApplyInstanceParameterOverride(FMetaHumanPaletteItemPath(Key), Parameters);
}

EMetaHumanInstanceParameterOverrideResult UCharacterWardrobeTool::PreviewInstanceParameters(const FMetaHumanPaletteItemKey& Key, const FInstancedPropertyBag& Parameters)
{
	if (!Parameters.GetPropertyBagStruct()
		|| Parameters.GetPropertyBagStruct()->GetPropertyDescs().IsEmpty())
	{
		return EMetaHumanInstanceParameterOverrideResult::NoParametersWereModified;
	}

	// Applying a parameter in place needs the assembled output that Build produces, so an unbuilt Collection has
	// nothing to preview into.
	if (!IsValid(Collection) || !Collection->GetBuiltData().IsValid())
	{
		return EMetaHumanInstanceParameterOverrideResult::NoParametersWereModified;
	}

	// No Modify() and no MarkModified() here: the committing write-back stores the final value properly, so the
	// intermediate ones are deliberately outside the undo record. Applying the override is itself what updates
	// the assembled materials, so there is nothing left to notify either: deliberately neither OnChanged nor
	// OnCommitted. Both are structural signals here - listeners rebuild their views on OnChanged and the host
	// reassembles on OnCommitted - and firing either at drag frequency would rebuild the panels the user is
	// dragging in. The committing write-back broadcasts once, at the end.
	return Collection->GetMutableDefaultInstance()->OverrideInstanceParameters(FMetaHumanPaletteItemPath(Key), Parameters);
}

bool UCharacterWardrobeTool::IsInstanceParameterLivePreviewable(const FMetaHumanPaletteItemKey& Key, FName ParameterName) const
{
	const UMetaHumanInstance* Instance = GetCharacterInstance();
	if (!IsValid(Instance))
	{
		return false;
	}

	// Assembly is what populates these, so an unbuilt Collection yields an empty map and reports nothing as
	// previewable, which is the answer we want anyway - no separate built-data check needed.
	const TMap<FMetaHumanPaletteItemPath, FInstancedPropertyBag> PostAssemblyParameters = Instance->GetPostAssemblyParameters();
	const FInstancedPropertyBag* ItemParameters = PostAssemblyParameters.Find(FMetaHumanPaletteItemPath(Key));
	return ItemParameters && ItemParameters->FindPropertyDescByName(ParameterName) != nullptr;
}

bool UCharacterWardrobeTool::IsCollectionAssembled() const
{
	const UMetaHumanInstance* Instance = GetCharacterInstance();
	return IsValid(Instance) && Instance->IsAssembled();
}

bool UCharacterWardrobeTool::ResetInstanceParameter(const FMetaHumanPaletteItemKey& Key, FName ParameterName)
{
	const UMetaHumanInstance* Instance = GetCharacterInstance();
	if (!IsValid(Instance))
	{
		return false;
	}

	const FMetaHumanPaletteItemPath ItemPath(Key);

	// The assembly parameters hold the unmodified default for the item.
	const TMap<FMetaHumanPaletteItemPath, FInstancedPropertyBag> AssemblyParameters = Instance->GetAssemblyParameters();
	const FInstancedPropertyBag* DefaultParameters = AssemblyParameters.Find(ItemPath);
	if (!DefaultParameters)
	{
		return false;
	}

	const FPropertyBagPropertyDesc* DefaultDesc = DefaultParameters->FindPropertyDescByName(ParameterName);
	if (!DefaultDesc || !DefaultDesc->CachedProperty)
	{
		return false;
	}

	// Build a single-property bag carrying the default value, then merge it back over the override.
	FInstancedPropertyBag ParameterBag;
	if (ParameterBag.AddProperty(ParameterName, DefaultDesc->CachedProperty) != EPropertyBagAlterationResult::Success)
	{
		return false;
	}

	if (ParameterBag.SetValue(ParameterName, DefaultDesc->CachedProperty, DefaultParameters->GetValue().GetMemory()) != EPropertyBagResult::Success)
	{
		return false;
	}

	ApplyInstanceParameterOverride(ItemPath, ParameterBag);
	return true;
}

bool UCharacterWardrobeTool::ResetAllInstanceParameters(const FMetaHumanPaletteItemKey& Key)
{
	UMetaHumanInstance* Instance = ModifyCharacterInstance();
	if (!IsValid(Instance))
	{
		return false;
	}

	Instance->ClearOverriddenInstanceParameters(FMetaHumanPaletteItemPath{ Key });

	NotifyCommitted();
	UpdateItemStates();
	return true;
}

UMetaHumanInstance* UCharacterWardrobeTool::ModifyCharacterInstance()
{
	if (!IsValid(Collection))
	{
		return nullptr;
	}

	TNotNull<UMetaHumanInstance*> Instance = Collection->GetMutableDefaultInstance();

	MarkModified();
	Instance->Modify();
	return Instance;
}

EMetaHumanInstanceParameterOverrideResult UCharacterWardrobeTool::ApplyInstanceParameterOverride(const FMetaHumanPaletteItemPath& ItemPath, const FInstancedPropertyBag& Parameters)
{
	UMetaHumanInstance* Instance = ModifyCharacterInstance();
	if (!IsValid(Instance))
	{
		return EMetaHumanInstanceParameterOverrideResult::NoParametersWereModified;
	}

	const EMetaHumanInstanceParameterOverrideResult Result = Instance->OverrideInstanceParameters(ItemPath, Parameters);

	// Nothing was stored, so there is nothing to persist and nothing for the host to do.
	if (Result == EMetaHumanInstanceParameterOverrideResult::NoParametersWereModified)
	{
		return Result;
	}

	// The host decides for itself whether the edit needs a rebuild, by asking the Instance whether its assembled
	// output survived: OverrideInstanceParameters discards it when the values can only be applied during assembly,
	// and leaves it intact when it could write them straight into it.
	NotifyCommitted();

	// Refresh the mirror afterwards: ItemStates carries the parameter values and their defaults, and on the in-place
	// path no rebuild is coming to refresh them for us.
	UpdateItemStates();

	return Result;
}

void UCharacterWardrobeTool::UpdateItemStates()
{
	// Worn items + their instance parameters both come from the edited Collection; the parameters are empty
	// until the host has built it.
	if (!Collection)
	{
		ItemStates.Reset();
		return;
	}

	TNotNull<const UMetaHumanInstance*> Instance = Collection->GetDefaultInstance();

	// Preserve object identity for bound views, and keep states GC-referenced while the resolver loads assets.
	const TArray<TObjectPtr<UCharacterWardrobeItemState>> PreviousItemStates = ItemStates;
	TArray<TObjectPtr<UCharacterWardrobeItemState>> UpdatedItemStates;

	const TArray<FMetaHumanPipelineSlotSelectionData>& SlotSelections = Instance->GetSlotSelectionData();
	for (const FMetaHumanPipelineSlotSelectionData& SlotSelection : SlotSelections)
	{
		if (SlotSelection.Selection.SlotName == UE::MetaHuman::CharacterPipelineSlots::Character)
		{
			continue;
		}

		const FMetaHumanPaletteItemKey& ItemKey = SlotSelection.Selection.SelectedItem;
		const FMetaHumanPaletteItemPath ItemPath = SlotSelection.Selection.GetSelectedItemPath();
		if (ItemPath.IsEmpty() || ItemKey.IsNull())
		{
			continue;
		}

		// Resolve the palette item to get its WardrobeItem reference.
		const UMetaHumanCharacterPalette* ContainingPalette = nullptr;
		FMetaHumanCharacterPaletteItem PaletteItem;
		if (!Collection->TryResolveItem(ItemPath, ContainingPalette, PaletteItem) || !PaletteItem.WardrobeItem)
		{
			continue;
		}

		// Reuse the state object for this item if it was already worn, otherwise create one.
		const TObjectPtr<UCharacterWardrobeItemState>* ExistingItemState = PreviousItemStates.FindByPredicate(
			[&ItemPath](const TObjectPtr<UCharacterWardrobeItemState>& CandidateState)
			{
				return IsValid(CandidateState) && CandidateState->ItemPath == ItemPath;
			});

		UCharacterWardrobeItemState* ItemState = ExistingItemState ? ExistingItemState->Get() : NewObject<UCharacterWardrobeItemState>();
		if (!ExistingItemState)
		{
			ItemStates.Add(ItemState);
		}
		ItemState->SlotName = SlotSelection.Selection.SlotName;
		ItemState->ItemPath = ItemPath;
		ItemState->WardrobeItem = PaletteItem.WardrobeItem;
		const UCharacterMaterialEditConfig* MaterialEditConfig = nullptr;
		if (ResolveMaterialEditConfig.IsBound())
		{
			const UMetaHumanItemPipeline* ItemPipeline = nullptr;
			if (Collection->TryResolveItemPipeline(ItemPath, ItemPipeline))
			{
				MaterialEditConfig = ResolveMaterialEditConfig.Execute(ItemPipeline);
			}
		}
		ItemState->MaterialEditConfig = MaterialEditConfig;
		ItemState->InstanceParameters = Instance->GetCurrentInstanceParametersForItem(ItemPath);

		// Capture the raw assembly-time parameters (before any overrides) for reset-to-default.
		const TMap<FMetaHumanPaletteItemPath, FInstancedPropertyBag> AssemblyParams = Instance->GetAssemblyParameters();
		if (const FInstancedPropertyBag* AssemblyParameters = AssemblyParams.Find(ItemPath))
		{
			ItemState->DefaultValues = *AssemblyParameters;
		}
		else
		{
			// No assembly parameters for this item in the current build. Clear any values carried over from a
			// reused state object so stale defaults are not exposed to reset/UI logic.
			ItemState->DefaultValues.Reset();
		}

		UpdatedItemStates.Add(ItemState);
	}
	ItemStates = MoveTemp(UpdatedItemStates);
}

void UCharacterWardrobeTool::ReconcileAfterUndo()
{
	// The edited state is the Collection itself, which the transaction system has already restored, so there is no
	// separate working state to re-apply here. Refreshing the item states would be premature as well: they are read
	// from built data that is still the un-undone build until the host rebuilds. The base fires OnCommitted after
	// this, and the host calls RefreshFromCollection once that rebuild has happened.
}

void UCharacterWardrobeTool::RefreshFromCollection()
{
	UpdateItemStates();

	// OnChanged only: the Collection already holds these values, so there is nothing for the host to persist, and
	// broadcasting OnCommitted would send the host back into the rebuild that called this.
	NotifyChanged();
}

void UCharacterWardrobeTool::MarkModified()
{
	// Record the tool itself so the base class's PostEditUndo runs when the edit is undone. Nothing else would tell
	// the host that it happened: the tool holds no state of its own worth restoring, but PostEditUndo is the only
	// signal that reaches it, and it needs one to re-derive the preview from the restored data.
	Modify();

	// Records the Collection in the transaction buffer, if it is transactional. A host's preview Collection
	// deliberately is not, because its built data owns generated meshes that cannot be rolled back coherently, so
	// this is a no-op there and undo instead restores the authored Collection the host syncs onto on commit. Hosts
	// that point the tool at a transactional Collection still get their edits recorded.
	if (IsValid(Collection))
	{
		Collection->Modify();
	}
}
