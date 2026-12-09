// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Misc/NotNull.h"
#include "Math/Color.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "Tools/CharacterEditToolBase.h"
#include "MetaHumanCharacterPaletteItem.h"
#include "MetaHumanPaletteItemKey.h"

#include "CharacterWardrobeTool.generated.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class UCharacterMaterialEditConfig;
class UCharacterWardrobeItemState;
class UCharacterWardrobeToolConfig;
class UMetaHumanCollection;
class UMetaHumanCollectionEditorPipeline;
class UMetaHumanInstance;
class UMetaHumanItemPipeline;
class UMetaHumanWardrobeItem;
struct FInstancedPropertyBag;
struct FMetaHumanPaletteItemPath;
struct FSoftObjectPath;
enum class EMetaHumanInstanceParameterOverrideResult : uint8;
enum class EPropertyBagResult : uint8;

/** Editor tool for editing wardrobe items in a character Collection. */
UCLASS(MinimalAPI)
class UCharacterWardrobeTool : public UCharacterEditToolBase
{
	GENERATED_BODY()

public:
	DECLARE_DELEGATE_RetVal_OneParam(const UCharacterMaterialEditConfig*, FMaterialEditConfigResolverDelegate, TNotNull<const UMetaHumanItemPipeline*>);

	/** Prepares a wardrobe item before it is added to a slot, such as converting it to the host's pipelines; false refuses it with a reason. */
	DECLARE_DELEGATE_RetVal_ThreeParams(bool, FPrepareWardrobeItemDelegate, FName /*SlotName*/, TNotNull<UMetaHumanWardrobeItem*> /*WardrobeItem*/, FText& /*OutFailureReason*/);

	//~ Setup
	struct FInitParams
	{
		/** The Collection to edit (the host's transient preview Collection). Required. */
		UMetaHumanCollection* Collection = nullptr;

		/** Catalog of default wardrobe items offered per slot. */
		TNotNull<const UCharacterWardrobeToolConfig*> Config;

		/** Lets the host provide material hierarchy data without a dependency on its pipeline types. */
		FMaterialEditConfigResolverDelegate ResolveMaterialEditConfig;

		/** Run by WearItem on an item new to the Collection, as the host's wardrobe panel runs it; unbound adds items as they are. */
		FPrepareWardrobeItemDelegate PrepareWardrobeItem;
	};

	/** Seeds state: the edited Collection and the default-items catalog. Call once. */
	UE_API void Initialize(const FInitParams& InParams);

	/** The visible, assignable pipeline slots (excludes the reserved Character slot and hidden / virtual slots), sorted. */
	UE_API TArray<FName> GetVisibleSlots() const;

	/** For scripts: GetVisibleSlots, raising a script error when the tool no longer edits a character. */
	UFUNCTION(meta = (PythonCallable, ScriptName = "GetVisibleSlots"), Category = "CharacterEdit|Wardrobe")
	UE_API TArray<FName> ScriptGetVisibleSlots() const;

	//~Scripting
	//
	// Items are named by their wardrobe item asset's path, or for an item owned by the Collection by its principal
	// asset's path, plus "#Variation" when the item has one.

	/** For scripts: the items in the Collection for the slot, worn or not. */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Wardrobe")
	UE_API TArray<FString> GetItemIds(FName SlotName) const;

	/** For scripts: the items worn in the slot. */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Wardrobe")
	UE_API TArray<FString> GetWornItemIds(FName SlotName) const;

	/** For scripts: the slot's default catalog items, which WearItem adds to the Collection when they aren't in it. */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Wardrobe")
	UE_API TArray<FString> GetCatalogItemIds(FName SlotName) const;

	/**
	 * For scripts: wears an item in the slot as one undoable edit: one already in the Collection (GetItemIds) or one from
	 * the slot's catalog (GetCatalogItemIds), which is prepared and added first. Returns the IDs of the items it took off,
	 * as wearing in a single-selection slot replaces the item worn there. Raises a script error when the slot or item is
	 * unknown or the item can't be used in the slot.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Wardrobe")
	UE_API TArray<FString> WearItem(FName SlotName, const FString& ItemId);

	/**
	 * For scripts: WearItem for a wardrobe item asset that is in neither the Collection nor the catalog, loaded from
	 * AssetPath. Raises a script error when nothing at the path is a wardrobe item.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Wardrobe")
	UE_API TArray<FString> WearItemAsset(FName SlotName, const FString& AssetPath);

	/** For scripts: takes a worn item off as one undoable edit, leaving it in the Collection. Raises a script error when it isn't worn. */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Wardrobe")
	UE_API void TakeOffItem(FName SlotName, const FString& ItemId);

	/**
	 * For scripts: removes an item in the slot (GetItemIds) from the Collection as one undoable edit, as the wardrobe
	 * panel does, and takes it off if it is worn. Returns the IDs of the items it took off: the item's own if it was
	 * worn, otherwise none. Raises a script error when the slot is unknown or the item isn't in the Collection for the
	 * slot.
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "RemoveItem"), Category = "CharacterEdit|Wardrobe")
	UE_API TArray<FString> ScriptRemoveItem(FName SlotName, const FString& ItemId);

	/** True if the slot allows more than one item to be worn at once. */
	UE_API bool DoesSlotAllowMultipleSelection(FName SlotName) const;

	/** The items currently in the Collection for the given slot. */
	UE_API TArray<FMetaHumanCharacterPaletteItem> GetSlotItems(FName SlotName) const;

	/** Whether the given Wardrobe Item asset is already present in the slot (drives the add-asset picker filter). */
	UE_API bool ContainsWardrobeItem(FName SlotName, const UMetaHumanWardrobeItem* WardrobeItem) const;

	/** Default catalog items for the slot. Empty on pipeline mismatch. */
	UE_API TArray<FMetaHumanCharacterPaletteItem> GetDefaultItemsForSlot(FName SlotName) const;

	/** The default-items catalog passed to Initialize, or null. */
	UE_API const UCharacterWardrobeToolConfig* GetConfig() const;

	/** The edited Collection's editor pipeline, or null if it has none. */
	UE_API const UMetaHumanCollectionEditorPipeline* GetEditorPipeline() const;

	/** Add a pre-authored Wardrobe Item to a slot. Returns false (and leaves OutKey null) on failure. */
	[[nodiscard]] UE_API bool AddWardrobeItem(FName SlotName, UMetaHumanWardrobeItem* WardrobeItem, FMetaHumanPaletteItemKey& OutKey);

	/** Add a raw principal asset to a slot (the Collection wraps it in an internal Wardrobe Item). */
	[[nodiscard]] bool AddPrincipalAsset(FName SlotName, const FSoftObjectPath& PrincipalAsset, FMetaHumanPaletteItemKey& OutKey);

	/** Whether an asset of the given class can be added to the slot (drives the add-asset picker filter). */
	UE_API bool IsPrincipalAssetCompatibleWithSlot(FName SlotName, const UClass* AssetClass) const;

	/**
	 * Remove an item from the Collection. If the item is worn, it is taken off as part of the removal: its slot
	 * selections in the default Instance are removed with it.
	 */
	UE_API bool RemoveItem(const FMetaHumanPaletteItemKey& Key);

	/**
	 * Remove several items from the Collection in a single transaction, broadcasting one change when done.
	 * Each removed item that is worn is taken off as part of the removal: its slot selections in the default
	 * Instance are removed with it.
	 * Returns the number of items actually removed. Prefer this over looping RemoveItem so a multi-item
	 * removal is one undo step and triggers a single view rebuild.
	 */
	UE_API int32 RemoveItems(TConstArrayView<FMetaHumanPaletteItemKey> Keys);

	/**
	 * Whether the item can be moved to another slot: it is in the Collection, not already in that slot, and the
	 * slot is visible and accepts it. A move ignores whether the slot holds the same Wardrobe Item under another
	 * variation, because items are keyed by variation.
	 */
	UE_API bool CanMoveItemToSlot(const FMetaHumanPaletteItemKey& Key, FName NewSlotName) const;

	/**
	 * Move items already in the Collection to another slot, in place, in a single transaction, broadcasting one
	 * change when done. Each item keeps its key, variation and instance parameter overrides. A worn item stays
	 * worn in the new slot, honoring that slot's single- vs multi-selection rule. Items that can't be moved (see
	 * CanMoveItemToSlot) are skipped. Returns the number of items actually moved. Prefer this over looping
	 * MoveItemToSlot so a multi-item move triggers a single view and preview rebuild.
	 */
	UE_API int32 MoveItemsToSlot(TConstArrayView<FMetaHumanPaletteItemKey> Keys, FName NewSlotName);

	/** Move one item to another slot. Returns false and changes nothing if CanMoveItemToSlot is false. */
	UE_API bool MoveItemToSlot(const FMetaHumanPaletteItemKey& Key, FName NewSlotName);

	/** Whether the given item is currently worn (selected in the default Instance). */
	UE_API bool IsWorn(FName SlotName, const FMetaHumanPaletteItemKey& Key) const;

	/** Wear / unwear an item, honoring the slot's single- vs multi-selection rule. */
	UE_API void SetWorn(FName SlotName, const FMetaHumanPaletteItemKey& Key, bool bWorn);
	UE_API void ToggleWorn(FName SlotName, const FMetaHumanPaletteItemKey& Key);

	//~Instance parameters
	//
	// Per-item override parameters, addressed by the item's unique Key (a Key is unique within the
	// Collection, so no SlotName is needed). These operate on top-level wardrobe items; nested sub-items
	// are not addressable by Key alone. Types, current values and defaults are read from the Collection's
	// default Instance, and reads are empty until the host has built it, because instance parameters are
	// produced by Build. Each successful mutation writes the override onto that same Instance, then signals
	// the base OnCommitted delegate so the host persists it, and refreshes ItemStates.

	/** The names of the override parameters the item exposes, or empty if it has none / isn't found. */
	TArray<FName> GetInstanceParameterNames(const FMetaHumanPaletteItemKey& Key) const;

	/** True if the item exposes an override parameter of the given name. */
	bool HasInstanceParameter(const FMetaHumanPaletteItemKey& Key, FName ParameterName) const;

	/**
	 * Override a single parameter on an item. Returns true if the item exposes a parameter of that name
	 * whose type matches the overload used and the override was applied. The override is merged into any
	 * existing overrides, so sibling parameters are left untouched.
	 */
	bool SetInstanceParameter(const FMetaHumanPaletteItemKey& Key, FName ParameterName, bool bValue);
	bool SetInstanceParameter(const FMetaHumanPaletteItemKey& Key, FName ParameterName, float Value);
	bool SetInstanceParameter(const FMetaHumanPaletteItemKey& Key, FName ParameterName, int32 Value);
	bool SetInstanceParameter(const FMetaHumanPaletteItemKey& Key, FName ParameterName, const FLinearColor& Value);

	/**
	 * Merge a whole set of override parameters onto an item in one step (the details-panel write-back
	 * path). Returns the override result so the caller can honour
	 * EMetaHumanInstanceParameterOverrideResult::ReassemblyRequiredToApplyNewParameters.
	 */
	UE_API EMetaHumanInstanceParameterOverrideResult SetInstanceParameters(const FMetaHumanPaletteItemKey& Key, const FInstancedPropertyBag& Parameters);

	/**
	 * Live counterpart of SetInstanceParameters, for use while the user is still dragging a widget.
	 *
	 * Writes to the same Instance as the committed path, but as a throwaway: it opens no transaction, marks
	 * nothing modified and broadcasts nothing. The Instance owns an assembled output, so the pipeline pushes
	 * the value straight onto the material instances already on the preview components and the viewport updates
	 * immediately, with no build and no assembly. Broadcasting is deliberately skipped because the in-place
	 * apply is the whole effect, and OnChanged / OnCommitted are structural signals that would rebuild views
	 * and reassemble at drag frequency.
	 *
	 * Returns NoParametersWereModified when the Collection has no built data to preview into. Finish the
	 * interaction with SetInstanceParameters to record the committed value; until then the value is not part of
	 * the undo record and the host's next sync overwrites it.
	 */
	UE_API EMetaHumanInstanceParameterOverrideResult PreviewInstanceParameters(const FMetaHumanPaletteItemKey& Key, const FInstancedPropertyBag& Parameters);

	/**
	 * True if the parameter can be applied to the assembled preview without reassembling it, i.e. the pipeline
	 * exposes it as a post-assembly parameter. Parameters that fail this are not worth previewing: applying one
	 * discards the assembly output, so they are left to the committed path.
	 */
	UE_API bool IsInstanceParameterLivePreviewable(const FMetaHumanPaletteItemKey& Key, FName ParameterName) const;

	/**
	 * True while the edited Collection still holds the assembled output an edit was applied to.
	 *
	 * Edits that cannot be applied to that output discard it - wearing or removing an item, or setting a parameter the
	 * pipeline can only apply during assembly - whereas one written straight into it leaves it in place. A host can
	 * therefore ask this after a commit to tell whether it owes a rebuild, instead of rebuilding unconditionally.
	 */
	UE_API bool IsCollectionAssembled() const;

	/**
	 * Reset a single parameter to its assembly-time default. Note this writes an override equal to the
	 * default value rather than removing the override entry. Returns false if the item / parameter isn't found.
	 */
	bool ResetInstanceParameter(const FMetaHumanPaletteItemKey& Key, FName ParameterName);

	/** Clear every override on the item, reverting all its parameters to their assembly-time defaults. */
	bool ResetAllInstanceParameters(const FMetaHumanPaletteItemKey& Key);

	/**
	 * Rebuild ItemStates from the Collection's currently worn items.
	 *
	 * Iterates the default Instance's slot selections, creates a UCharacterWardrobeItemState per worn
	 * item that isn't the Character slot, and populates InstanceParameters from the Instance's override
	 * parameters and DefaultValues from the assembly-time parameters.
	 */
	UE_API void UpdateItemStates();

	/**
	 * Re-read the item states from the Collection and tell views to refresh.
	 *
	 * For a host to call after it has changed the Collection behind the tool's back: a rebuild that replaces the
	 * built data every parameter value and default is read from, or an undo that restored the authored data the
	 * host syncs onto. The tool cannot observe either, so without this the panels keep showing what they last read.
	 */
	UE_API void RefreshFromCollection();

	//~Scripting: item parameters
	//
	// A worn item's parameters, such as a groom's color, for an item named by slot and ID as WearItem takes it and
	// GetWornItemIds gives it. They are read from the preview, which the host builds on its next tick after an item is
	// worn, so until then these functions raise a script error that says to retry in the next call. A default is the
	// item's assembly default, which the wardrobe panel resets to.

	/**
	 * For scripts: the worn item's parameter values, typed. From Python, values.get_property_descs() gives every
	 * parameter's name and type, and values.get_property_metadata(name, key) gives what is authored for it, such as
	 * ClampMin and ClampMax. Raises a script error when the slot or item is unknown, the item isn't worn, or its preview
	 * isn't built yet.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Wardrobe")
	UE_API FInstancedPropertyBag GetItemValues(FName SlotName, const FString& ItemId) const;

	/** For scripts: the worn item's default parameter values, typed as GetItemValues gives them. Raises a script error as GetItemValues does. */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Wardrobe")
	UE_API FInstancedPropertyBag GetItemDefaultValues(FName SlotName, const FString& ItemId) const;

	/**
	 * For scripts: sets the parameters Values holds, typed, on the worn item as one undoable edit, as the wardrobe panel
	 * sets them. Values may hold only the parameters to set, or a whole bag from GetItemValues: a parameter whose value
	 * equals the current one is left as it is. Returns the item's values as stored. Raises a script error and changes
	 * nothing when GetItemValues would, or when a parameter is unknown, has another type, or is outside its ClampMin and
	 * ClampMax.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Wardrobe")
	UE_API FInstancedPropertyBag SetItemValues(FName SlotName, const FString& ItemId, const FInstancedPropertyBag& Values);

public:

	/** Per-item editable parameter states for the details panel. */
	UPROPERTY()
	TArray<TObjectPtr<UCharacterWardrobeItemState>> ItemStates;

protected:
	//~Begin UCharacterEditToolBase interface
	virtual void ReconcileAfterUndo() override;
	//~End UCharacterEditToolBase interface

private:
	/**
	 * Wears InExisting, or else prepares and adds InWardrobeItem, in the slot as one undoable edit, for WearItem and
	 * WearItemAsset. Raises InUnknownItemError when there is neither. Returns the IDs of the items it took off.
	 */
	TArray<FString> WearInSlot(
		FName InSlotName,
		const FString& InRequestedId,
		const FMetaHumanCharacterPaletteItem* InExisting,
		UMetaHumanWardrobeItem* InWardrobeItem,
		const TCHAR* InOperationName,
		const FString& InUnknownItemError);

	/**
	 * For the item parameter functions: the path of the item InItemId names in the slot, which must be worn and built in
	 * the preview its parameters are read from. Raises a script error for InOperationName and returns false otherwise.
	 */
	bool FindScriptItemPath(
		const TCHAR* InOperationName,
		FName InSlotName,
		const FString& InItemId,
		FMetaHumanPaletteItemPath& OutItemPath) const;

	/**
	 * For SetItemValues: overrides the item's parameters that InEditedValues changes from
	 * InCurrentValues, as one undoable edit through ApplyInstanceParameterOverride; does nothing when it changes none.
	 * Raises a script error for InOperationName and returns false when the Instance stores nothing.
	 */
	bool ApplyScriptItemValues(
		const TCHAR* InOperationName,
		const FMetaHumanPaletteItemPath& InItemPath,
		const FInstancedPropertyBag& InCurrentValues,
		const FInstancedPropertyBag& InEditedValues);

	FMaterialEditConfigResolverDelegate ResolveMaterialEditConfig;

	FPrepareWardrobeItemDelegate PrepareWardrobeItem;

	/**
	 * Records the tool and its Collection for undo (call before a mutation, within a transaction).
	 *
	 * The tool is recorded so the base class's PostEditUndo runs on undo, which is what lets the host hear that an
	 * edit was rolled back: the Collection alone reverting tells nobody. Recording the Collection is a no-op when
	 * the host's is transient, as a preview Collection is.
	 */
	void MarkModified();

	/** The Collection's item the key names if it can be moved to the slot (see CanMoveItemToSlot), otherwise null. */
	const FMetaHumanCharacterPaletteItem* FindItemMovableToSlot(const FMetaHumanPaletteItemKey& Key, FName NewSlotName) const;

	/** The Collection's default Instance, or null. All parameter reads go through this. */
	const UMetaHumanInstance* GetCharacterInstance() const;

	/**
	 * The Collection's default Instance recorded for undo and ready to mutate, or null if there is nothing to edit.
	 * The write counterpart of GetCharacterInstance; every Instance mutation starts here.
	 */
	UMetaHumanInstance* ModifyCharacterInstance();

	/**
	 * Central write path for instance-parameter overrides: merges the given parameters onto the item, refreshes
	 * ItemStates and fires OnCommitted. Returns the Instance's override result, which tells the caller whether the
	 * values need a reassembly to become visible. Does nothing (and returns NoParametersWereModified) when there is
	 * no valid Collection, or when the Instance stored nothing.
	 */
	EMetaHumanInstanceParameterOverrideResult ApplyInstanceParameterOverride(const FMetaHumanPaletteItemPath& ItemPath, const FInstancedPropertyBag& Parameters);

	/**
	 * Resolve + validate a single named parameter on an item, build a one-property override bag, invoke the
	 * typed setter on it, and apply. Shared by the SetInstanceParameter overloads. Returns false if the item
	 * doesn't exist, doesn't expose the parameter, or the typed set fails (e.g. a type mismatch).
	 */
	bool SetInstanceParameterValue(const FMetaHumanPaletteItemKey& Key, FName ParameterName, TFunctionRef<EPropertyBagResult(FInstancedPropertyBag&, FName)> SetValue);

	/**
	 * The collection being edited.
	 */
	UPROPERTY()
	TObjectPtr<UMetaHumanCollection> Collection;

	/**
	 * Catalog of default wardrobe items. Held strongly so the browse-only catalog can't be
	 * garbage-collected out from under an open wardrobe view.
	 */
	UPROPERTY()
	TObjectPtr<const UCharacterWardrobeToolConfig> Config;
};

#undef UE_API