// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

// PropertyEditor
#include "IDetailCustomization.h"

// StructUtilsEditor
#include "PropertyBagDetails.h"

class FCharacterMaterialHierarchyDetails;
class IDetailLayoutBuilder;
class IDetailPropertyRow;
class IPropertyHandle;
class IPropertyUtilities;
class UCharacterMaterialEditConfig;
class UCharacterWardrobeItemState;
class UPropertyBagHierarchyRoot;
class UTexture2D;

/**
 * Property-bag builder for a wardrobe item's override parameters.
 *
 * Exists to give each parameter row a reset-to-default that means what the user expects. The generic bag layout
 * resolves a default from the class default object, whose bag is empty, so no row ever matches its default: the
 * reset affordance stays visible and resetting writes a zero-initialised value rather than the authored one. The
 * real defaults are the assembly-time values the tool captured onto the item state, so compare and reset
 * against those.
 */
class FCharacterWardrobeParameterOverridesDetails : public FPropertyBagInstanceDataDetails
{
public:
	FCharacterWardrobeParameterOverridesDetails(
		const TSharedPtr<IPropertyHandle> InBagProperty,
		const TSharedPtr<IPropertyUtilities>& InPropertyUtilities,
		UCharacterWardrobeItemState* InItemState);

	TSharedRef<SWidget> CreateViewOptionsWidget(TWeakPtr<IPropertyUtilities> PropertyUtilities);

	//~Begin IDetailCustomNodeBuilder interface
	virtual void Tick(float DeltaTime) override;
	//~End IDetailCustomNodeBuilder interface

protected:
	//~Begin FPropertyBagInstanceDataDetails interface
	virtual void AddChildRows(IDetailChildrenBuilder& ChildBuilder, const TArray<TSharedPtr<IPropertyHandle>>& ChildProperties) override;
	virtual void OnChildRowAdded(IDetailPropertyRow& InChildRow) override;
	//~End FPropertyBagInstanceDataDetails interface

private:
	struct FColorPickerPair;

	const UCharacterMaterialEditConfig* GetMappingConfig() const;
	const UPropertyBagHierarchyRoot* GetHierarchyRoot() const;
	uint32 CalculateLayoutHash() const;

	/** Resolve complete visible pairs before groups are emitted, so a merged V row cannot leave an empty group. */
	void PrepareColorPickerPairs(const TArray<TSharedPtr<IPropertyHandle>>& VisibleProperties);

	/** Builds a complete pair on its U row with exactly one assembly-default reset override. */
	void MakeUVColorPickerRow(IDetailPropertyRow& InChildRow, FName InColorPickerId, const FColorPickerPair& Pair);

	/** Reads the pair's current value. Bound as an attribute, so it re-reads through the handles on every query. */
	FVector2f GetColorPickerUV(TSharedPtr<IPropertyHandle> InUHandle, TSharedPtr<IPropertyHandle> InVHandle) const;

	/**
	 * Writes a picked UV back into the pair, previewing while the pick is still in progress.
	 *
	 * The picker's id is carried as a bound payload rather than read from transient pairing state, and it names
	 * the transaction after the pair the user sees instead of the channel written first.
	 */
	void OnColorPickerUVChanged(
		const FVector2f& InUV,
		bool bInIsDragging,
		TSharedPtr<IPropertyHandle> InUHandle,
		TSharedPtr<IPropertyHandle> InVHandle,
		FName InColorPickerId);

	/** Per-picker planning state; only complete, unambiguous pairs survive preparation. */
	struct FColorPickerPair
	{
		TSharedPtr<IPropertyHandle> UHandle;
		TSharedPtr<IPropertyHandle> VHandle;
		FString TexturePath;
		TStrongObjectPtr<UTexture2D> Texture;
		bool bAmbiguous = false;
	};

	/** The item state owning both the overrides being edited and the assembly defaults they reset to. */
	TWeakObjectPtr<UCharacterWardrobeItemState> ItemState;

	TSharedRef<FCharacterMaterialHierarchyDetails> HierarchyDetails;
	uint32 LastLayoutHash = 0;
	bool bLayoutRefreshRequested = false;

	/** Cleared on each child rebuild; never retains detail-row pointers. */
	TMap<FName, FColorPickerPair> ColorPickerPairs;
	TSet<TSharedPtr<IPropertyHandle>> MergedVHandles;
};

/**
 * Detail customization for UCharacterWardrobeItemState, which replaces the generic layout of its parameter bag
 * with the builder above. Registered per details view by SCharacterWardrobeDetailsView.
 */
class FCharacterWardrobeItemStateDetails : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	//~Begin IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailLayout) override;
	//~End IDetailCustomization interface
};
