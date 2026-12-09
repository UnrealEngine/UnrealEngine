// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Wardrobe/CharacterWardrobeTool.h"

#include "Algo/AnyOf.h"
#include "Algo/Copy.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Kismet/KismetSystemLibrary.h"
#include "ScopedTransaction.h"
#include "Tools/Wardrobe/CharacterWardrobeItemState.h"
#include "Tools/Wardrobe/CharacterWardrobeToolConfig.h"
#include "MetaHumanCharacterEditorPipeline.h"
#include "MetaHumanCharacterPaletteItem.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanCollectionPipeline.h"
#include "MetaHumanInstance.h"
#include "MetaHumanPaletteItemPath.h"
#include "MetaHumanPipelineBuiltDataCollection.h"
#include "MetaHumanPipelineSlotSelection.h"
#include "MetaHumanWardrobeItem.h"
#include "UObject/SoftObjectPath.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/Casts.h"
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/CharacterEditPropertyBag.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterWardrobeTool)

void UCharacterWardrobeTool::Initialize(const FInitParams& InParams)
{
	Collection = InParams.Collection;
	Config = InParams.Config;
	ResolveMaterialEditConfig = InParams.ResolveMaterialEditConfig;
	PrepareWardrobeItem = InParams.PrepareWardrobeItem;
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

	int32 NumRemoved = 0;
	bool bMarkedModified = false;

	for (const FMetaHumanPaletteItemKey& Key : Keys)
	{
		// Checked here rather than left to TryRemoveItem, so that keys that aren't in the Collection don't mark the
		// asset modified for an edit that changes nothing.
		if (!Collection->ContainsItem(Key))
		{
			continue;
		}

		if (!bMarkedModified)
		{
			MarkModified();
			bMarkedModified = true;
		}

		if (Collection->TryRemoveItem(Key))
		{
			++NumRemoved;
		}
	}

	// Broadcast (and repaint / persist) only once, and only if something actually changed.
	if (NumRemoved > 0)
	{
		// Removing an item clears the Collection's built data, but only a selection change clears the Instance's
		// assembly output. Without this, removing an unworn item leaves the Instance looking assembled over invalid
		// built data, so the host skips the rebuild and parameter previews stop working.
		Collection->GetMutableDefaultInstance()->ClearAssemblyOutput();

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

#define LOCTEXT_NAMESPACE "CharacterWardrobeTool"

namespace UE::CharacterEditTools::WardrobeTool::Private
{
	FString GetItemId(const FMetaHumanCharacterPaletteItem& InItem)
	{
		// Named as the Collection keys the item: an item owned by the Collection is a subobject that each copy of the
		// Collection duplicates under a new name, so it is named by its principal asset instead of its own path.
		FString Path;
		if (InItem.WardrobeItem)
		{
			Path = InItem.WardrobeItem->IsExternal()
				? InItem.WardrobeItem->GetPathName()
				: InItem.WardrobeItem->PrincipalAsset.ToSoftObjectPath().ToString();
		}
		const FName Variation = InItem.GetItemKey().Variation;
		return Variation.IsNone() ? Path : FString::Printf(TEXT("%s#%s"), *Path, *Variation.ToString());
	}

	TArray<FString> GetItemIds(TConstArrayView<FMetaHumanCharacterPaletteItem> InItems)
	{
		TArray<FString> Ids;
		for (const FMetaHumanCharacterPaletteItem& Item : InItems)
		{
			if (Item.WardrobeItem)
			{
				Ids.Add(GetItemId(Item));
			}
		}
		return Ids;
	}

	const FMetaHumanCharacterPaletteItem* FindItemById(TConstArrayView<FMetaHumanCharacterPaletteItem> InItems, const FString& InId)
	{
		// An entry with no wardrobe item has no ID to name it by, and an empty ID names nothing.
		return InItems.FindByPredicate([&InId](const FMetaHumanCharacterPaletteItem& Item)
		{
			return Item.WardrobeItem && !InId.IsEmpty() && GetItemId(Item).Equals(InId, ESearchCase::IgnoreCase);
		});
	}
}

TArray<FName> UCharacterWardrobeTool::ScriptGetVisibleSlots() const
{
	const bool bIsAttached = CheckScriptAttached(TEXT("GetVisibleSlots"));
	return bIsAttached ? GetVisibleSlots() : TArray<FName>();
}

TArray<FString> UCharacterWardrobeTool::GetItemIds(const FName SlotName) const
{
	const bool bIsAttached = CheckScriptAttached(TEXT("GetItemIds"));
	return bIsAttached ? UE::CharacterEditTools::WardrobeTool::Private::GetItemIds(GetSlotItems(SlotName)) : TArray<FString>();
}

TArray<FString> UCharacterWardrobeTool::GetWornItemIds(const FName SlotName) const
{
	using namespace UE::CharacterEditTools::WardrobeTool::Private;

	TArray<FString> Ids;
	const bool bIsAttached = CheckScriptAttached(TEXT("GetWornItemIds"));
	if (bIsAttached)
	{
		for (const FMetaHumanCharacterPaletteItem& Item : GetSlotItems(SlotName))
		{
			if (Item.WardrobeItem && IsWorn(SlotName, Item.GetItemKey()))
			{
				Ids.Add(GetItemId(Item));
			}
		}
	}
	return Ids;
}

TArray<FString> UCharacterWardrobeTool::GetCatalogItemIds(const FName SlotName) const
{
	const bool bIsAttached = CheckScriptAttached(TEXT("GetCatalogItemIds"));
	return bIsAttached ? UE::CharacterEditTools::WardrobeTool::Private::GetItemIds(GetDefaultItemsForSlot(SlotName)) : TArray<FString>();
}

bool UCharacterWardrobeTool::FindScriptItemPath(
	const TCHAR* InOperationName,
	const FName InSlotName,
	const FString& InItemId,
	FMetaHumanPaletteItemPath& OutItemPath) const
{
	using namespace UE::CharacterEditTools::WardrobeTool::Private;

	const TArray<FName> Slots = GetVisibleSlots();
	if (!Slots.Contains(InSlotName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: no wardrobe slot named '%s'; valid slots: %s."),
			InOperationName, *InSlotName.ToString(), *FString::JoinBy(Slots, TEXT(", "), [](const FName Name) { return Name.ToString(); })));
		return false;
	}

	const TArray<FMetaHumanCharacterPaletteItem> SlotItems = GetSlotItems(InSlotName);
	const FMetaHumanCharacterPaletteItem* Item = FindItemById(SlotItems, InItemId);
	if (!Item)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: '%s' is not in the Collection for slot '%s'; use one from get_worn_item_ids."),
			InOperationName, *InItemId, *InSlotName.ToString()));
		return false;
	}
	if (!IsWorn(InSlotName, Item->GetItemKey()))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: '%s' is not worn in slot '%s', and only a worn item has parameters; use one from get_worn_item_ids."),
			InOperationName, *InItemId, *InSlotName.ToString()));
		return false;
	}

	// The parameters come from the item's built data, which the host builds on its next tick after the item is worn.
	const FMetaHumanPaletteItemPath ItemPath(Item->GetItemKey());
	const FMetaHumanCollectionBuiltData& BuiltData = Collection->GetBuiltData();
	const bool bIsBuilt = BuiltData.IsValid() && BuiltData.PaletteBuiltData.ItemBuiltData.View().Find(ItemPath) != nullptr;
	if (!bIsBuilt)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: the preview of '%s' is not built yet, as it isn't until the call that wears an item returns; retry in the next call."),
			InOperationName, *InItemId));
		return false;
	}

	OutItemPath = ItemPath;
	return true;
}

FInstancedPropertyBag UCharacterWardrobeTool::GetItemValues(const FName SlotName, const FString& ItemId) const
{
	const bool bIsAttached = CheckScriptAttached(TEXT("GetItemValues"));
	if (!bIsAttached)
	{
		return FInstancedPropertyBag();
	}
	FMetaHumanPaletteItemPath ItemPath;
	const bool bIsFound = FindScriptItemPath(TEXT("GetItemValues"), SlotName, ItemId, ItemPath);
	return bIsFound ? GetCharacterInstance()->GetCurrentInstanceParametersForItem(ItemPath) : FInstancedPropertyBag();
}

FInstancedPropertyBag UCharacterWardrobeTool::GetItemDefaultValues(const FName SlotName, const FString& ItemId) const
{
	const bool bIsAttached = CheckScriptAttached(TEXT("GetItemDefaultValues"));
	if (!bIsAttached)
	{
		return FInstancedPropertyBag();
	}
	FMetaHumanPaletteItemPath ItemPath;
	const bool bIsFound = FindScriptItemPath(TEXT("GetItemDefaultValues"), SlotName, ItemId, ItemPath);
	if (!bIsFound)
	{
		return FInstancedPropertyBag();
	}

	const TMap<FMetaHumanPaletteItemPath, FInstancedPropertyBag> AssemblyParameters = GetCharacterInstance()->GetAssemblyParameters();
	const FInstancedPropertyBag* Defaults = AssemblyParameters.Find(ItemPath);
	return Defaults ? *Defaults : FInstancedPropertyBag();
}

FInstancedPropertyBag UCharacterWardrobeTool::SetItemValues(const FName SlotName, const FString& ItemId, const FInstancedPropertyBag& Values)
{
	const FCharacterEditOperation Operation = BeginScriptOperation(TEXT("SetItemValues"));
	if (!Operation.IsAcquired())
	{
		return FInstancedPropertyBag();
	}
	FMetaHumanPaletteItemPath ItemPath;
	const bool bIsFound = FindScriptItemPath(TEXT("SetItemValues"), SlotName, ItemId, ItemPath);
	if (!bIsFound)
	{
		return FInstancedPropertyBag();
	}

	const FInstancedPropertyBag Current = GetCharacterInstance()->GetCurrentInstanceParametersForItem(ItemPath);
	FInstancedPropertyBag Edited = Current;
	const TValueOrError<void, FString> Merged = UE::CharacterEditTools::PropertyBag::MergeChangedValues(Values, Current, Edited);
	if (Merged.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetItemValues: %s"), *Merged.GetError()));
		return FInstancedPropertyBag();
	}

	const bool bIsApplied = ApplyScriptItemValues(TEXT("SetItemValues"), ItemPath, Current, Edited);
	return bIsApplied ? GetCharacterInstance()->GetCurrentInstanceParametersForItem(ItemPath) : FInstancedPropertyBag();
}

bool UCharacterWardrobeTool::ApplyScriptItemValues(
	const TCHAR* InOperationName,
	const FMetaHumanPaletteItemPath& InItemPath,
	const FInstancedPropertyBag& InCurrentValues,
	const FInstancedPropertyBag& InEditedValues)
{
	// Only the changed parameters are overridden, so that the others keep following the item's defaults.
	TArray<FPropertyBagPropertyDesc> ChangedDescs;
	if (const UPropertyBag* BagStruct = InEditedValues.GetPropertyBagStruct())
	{
		for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
		{
			const void* CurrentValue = Desc.CachedProperty->ContainerPtrToValuePtr<void>(InCurrentValues.GetValue().GetMemory());
			const void* EditedValue = Desc.CachedProperty->ContainerPtrToValuePtr<void>(InEditedValues.GetValue().GetMemory());
			if (!Desc.CachedProperty->Identical(CurrentValue, EditedValue))
			{
				ChangedDescs.Add(Desc);
			}
		}
	}
	if (ChangedDescs.IsEmpty())
	{
		return true;
	}

	FInstancedPropertyBag Overrides;
	const EPropertyBagAlterationResult AddResult = Overrides.AddProperties(ChangedDescs);
	if (AddResult != EPropertyBagAlterationResult::Success)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: the parameters could not be set."), InOperationName));
		return false;
	}
	Overrides.CopyMatchingValuesByName(InEditedValues);

	// As the wardrobe panel's final change: one transaction around the tool's write path. The tool records itself and its
	// character, and the host's persist on commit records the character's internal Collection and its Instance.
	FScopedTransaction Transaction(LOCTEXT("SetItemValues", "Set Wardrobe Parameters"));
	const EMetaHumanInstanceParameterOverrideResult Result = ApplyInstanceParameterOverride(InItemPath, Overrides);
	if (Result == EMetaHumanInstanceParameterOverrideResult::NoParametersWereModified)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: the parameters could not be set."), InOperationName));
		return false;
	}
	return true;
}

namespace UE::CharacterEditTools::WardrobeTool::Private
{
	/** The entry for a wardrobe item already in the slot, however its variation was generated. */
	const FMetaHumanCharacterPaletteItem* FindItemByWardrobeItem(TConstArrayView<FMetaHumanCharacterPaletteItem> InItems, TNotNull<const UMetaHumanWardrobeItem*> InWardrobeItem)
	{
		const FSoftObjectPath WardrobeItemPath(InWardrobeItem);
		return InItems.FindByPredicate([&WardrobeItemPath](const FMetaHumanCharacterPaletteItem& Item)
		{
			return Item.WardrobeItem && FSoftObjectPath(Item.WardrobeItem.Get()) == WardrobeItemPath;
		});
	}
}

TArray<FString> UCharacterWardrobeTool::WearItem(const FName SlotName, const FString& ItemId)
{
	using namespace UE::CharacterEditTools::WardrobeTool::Private;

	const TArray<FMetaHumanCharacterPaletteItem> SlotItems = GetSlotItems(SlotName);
	const FMetaHumanCharacterPaletteItem* Existing = FindItemById(SlotItems, ItemId);
	UMetaHumanWardrobeItem* WardrobeItem = nullptr;
	if (!Existing)
	{
		const TArray<FMetaHumanCharacterPaletteItem> Catalog = GetDefaultItemsForSlot(SlotName);
		const FMetaHumanCharacterPaletteItem* FromCatalog = FindItemById(Catalog, ItemId);
		WardrobeItem = FromCatalog ? FromCatalog->WardrobeItem.Get() : nullptr;
	}
	const FString UnknownItemError = FString::Printf(TEXT("WearItem: '%s' is not in the slot or its catalog; use one from get_item_ids or get_catalog_item_ids, or wear_item_asset for an asset path."), *ItemId);
	return WearInSlot(SlotName, ItemId, Existing, WardrobeItem, TEXT("WearItem"), UnknownItemError);
}

TArray<FString> UCharacterWardrobeTool::WearItemAsset(const FName SlotName, const FString& AssetPath)
{
	// Loaded only when the slot is valid, so a bad call never loads anything.
	const TArray<FName> Slots = GetVisibleSlots();
	UMetaHumanWardrobeItem* WardrobeItem = nullptr;
	if (Slots.Contains(SlotName) && !AssetPath.IsEmpty())
	{
		WardrobeItem = LoadObject<UMetaHumanWardrobeItem>(nullptr, *AssetPath);
	}
	const FString UnknownItemError = FString::Printf(TEXT("WearItemAsset: '%s' is not a wardrobe item asset."), *AssetPath);
	return WearInSlot(SlotName, AssetPath, nullptr, WardrobeItem, TEXT("WearItemAsset"), UnknownItemError);
}

TArray<FString> UCharacterWardrobeTool::WearInSlot(
	const FName InSlotName,
	const FString& InRequestedId,
	const FMetaHumanCharacterPaletteItem* InExisting,
	UMetaHumanWardrobeItem* InWardrobeItem,
	const TCHAR* InOperationName,
	const FString& InUnknownItemError)
{
	using namespace UE::CharacterEditTools::WardrobeTool::Private;

	TArray<FString> TakenOffIds;
	const FCharacterEditOperation Operation = BeginScriptOperation(InOperationName);
	if (!Operation.IsAcquired())
	{
		return TakenOffIds;
	}

	const TArray<FName> Slots = GetVisibleSlots();
	if (!Slots.Contains(InSlotName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: no wardrobe slot named '%s'; valid slots: %s."),
			InOperationName, *InSlotName.ToString(), *FString::JoinBy(Slots, TEXT(", "), [](const FName Name) { return Name.ToString(); })));
		return TakenOffIds;
	}
	if (!InExisting && !InWardrobeItem)
	{
		UKismetSystemLibrary::RaiseScriptError(InUnknownItemError);
		return TakenOffIds;
	}

	// The entry named as the item itself comes first, since the slot can also hold the item under authored variations.
	// Failing that, an item added while another slot already held it gets a generated variation, so its ID no longer
	// matches the catalog's or the asset's: wear that entry rather than adding another.
	const TArray<FMetaHumanCharacterPaletteItem> SlotItems = GetSlotItems(InSlotName);
	const FMetaHumanCharacterPaletteItem* Existing = InExisting;
	if (!Existing)
	{
		Existing = FindItemById(SlotItems, InWardrobeItem->GetPathName());
	}
	if (!Existing)
	{
		Existing = FindItemByWardrobeItem(SlotItems, InWardrobeItem);
	}
	const TArray<FString> WornBefore = GetWornItemIds(InSlotName);

	// A refusal below leaves the Collection unchanged, so the transaction is left to close rather than canceled: a
	// cancel nested in a script's own transaction would discard the whole script's.
	FScopedTransaction Transaction(LOCTEXT("WearItem", "Wear Wardrobe Item"));

	FMetaHumanPaletteItemKey Key = Existing ? Existing->GetItemKey() : FMetaHumanPaletteItemKey();
	if (!Existing)
	{
		FText FailureReason;
		bool bIsPrepared = true;
		if (PrepareWardrobeItem.IsBound())
		{
			bIsPrepared = PrepareWardrobeItem.Execute(InSlotName, InWardrobeItem, FailureReason);
		}
		if (!bIsPrepared)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: '%s' cannot be used in slot '%s': %s"),
				InOperationName, *InRequestedId, *InSlotName.ToString(), *FailureReason.ToString()));
			return TakenOffIds;
		}
		// Tested first: AddWardrobeItem records the Collection, and the asset through this tool, before it tests, which
		// would dirty the asset for a refused item. A Collection only takes an external item.
		const UMetaHumanCollectionEditorPipeline* EditorPipeline = GetEditorPipeline();
		const bool bIsCompatible = EditorPipeline
			&& InWardrobeItem->IsExternal()
			&& EditorPipeline->TestWardrobeItemCompatibilityWithSlot(InSlotName, InWardrobeItem) != EMetaHumanWardrobeItemCompatibility::None;
		const bool bIsAdded = bIsCompatible && AddWardrobeItem(InSlotName, InWardrobeItem, Key);
		if (!bIsAdded)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: '%s' could not be added to slot '%s'; check that it fits the slot."),
				InOperationName, *InRequestedId, *InSlotName.ToString()));
			return TakenOffIds;
		}
	}
	SetWorn(InSlotName, Key, true);

	const TArray<FString> WornAfter = GetWornItemIds(InSlotName);
	for (const FString& Id : WornBefore)
	{
		if (!WornAfter.Contains(Id))
		{
			TakenOffIds.Add(Id);
		}
	}
	return TakenOffIds;
}

void UCharacterWardrobeTool::TakeOffItem(const FName SlotName, const FString& ItemId)
{
	using namespace UE::CharacterEditTools::WardrobeTool::Private;

	const FCharacterEditOperation Operation = BeginScriptOperation(TEXT("TakeOffItem"));
	if (!Operation.IsAcquired())
	{
		return;
	}

	const TArray<FName> Slots = GetVisibleSlots();
	if (!Slots.Contains(SlotName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("TakeOffItem: no wardrobe slot named '%s'; valid slots: %s."),
			*SlotName.ToString(), *FString::JoinBy(Slots, TEXT(", "), [](const FName Name) { return Name.ToString(); })));
		return;
	}

	const TArray<FMetaHumanCharacterPaletteItem> SlotItems = GetSlotItems(SlotName);
	const FMetaHumanCharacterPaletteItem* Existing = FindItemById(SlotItems, ItemId);
	if (!Existing || !IsWorn(SlotName, Existing->GetItemKey()))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("TakeOffItem: '%s' is not worn in slot '%s'."), *ItemId, *SlotName.ToString()));
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("TakeOffItem", "Take Off Wardrobe Item"));
	SetWorn(SlotName, Existing->GetItemKey(), false);
}

TArray<FString> UCharacterWardrobeTool::ScriptRemoveItem(const FName SlotName, const FString& ItemId)
{
	using namespace UE::CharacterEditTools::WardrobeTool::Private;

	TArray<FString> TakenOffIds;
	const FCharacterEditOperation Operation = BeginScriptOperation(TEXT("RemoveItem"));
	if (!Operation.IsAcquired())
	{
		return TakenOffIds;
	}

	const TArray<FName> Slots = GetVisibleSlots();
	if (!Slots.Contains(SlotName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("RemoveItem: no wardrobe slot named '%s'; valid slots: %s."),
			*SlotName.ToString(), *FString::JoinBy(Slots, TEXT(", "), [](const FName Name) { return Name.ToString(); })));
		return TakenOffIds;
	}

	const TArray<FMetaHumanCharacterPaletteItem> SlotItems = GetSlotItems(SlotName);
	const FMetaHumanCharacterPaletteItem* Existing = FindItemById(SlotItems, ItemId);
	if (!Existing)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("RemoveItem: '%s' is not in the Collection for slot '%s'; use one from get_item_ids."),
			*ItemId, *SlotName.ToString()));
		return TakenOffIds;
	}
	const TArray<FString> WornBefore = GetWornItemIds(SlotName);

	FScopedTransaction Transaction(LOCTEXT("RemoveItem", "Remove Wardrobe Item"));
	const bool bIsRemoved = RemoveItem(Existing->GetItemKey());
	if (!bIsRemoved)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("RemoveItem: '%s' could not be removed from slot '%s'."), *ItemId, *SlotName.ToString()));
		return TakenOffIds;
	}

	const TArray<FString> WornAfter = GetWornItemIds(SlotName);
	for (const FString& Id : WornBefore)
	{
		if (!WornAfter.Contains(Id))
		{
			TakenOffIds.Add(Id);
		}
	}
	return TakenOffIds;
}

#undef LOCTEXT_NAMESPACE
