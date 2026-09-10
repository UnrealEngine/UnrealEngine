// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

// PropertyEditor
#include "IDetailCustomization.h"

// StructUtilsEditor
#include "PropertyBagDetails.h"

class IDetailLayoutBuilder;
class IDetailPropertyRow;
class IPropertyHandle;
class IPropertyUtilities;
class UCharacterWardrobeItemState;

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

protected:
	//~Begin FPropertyBagInstanceDataDetails interface
	virtual void OnChildRowAdded(IDetailPropertyRow& InChildRow) override;
	//~End FPropertyBagInstanceDataDetails interface

private:
	/**
	 * Collects a parameter tagged as one channel of a color picker, and replaces the pair with a single UV picker
	 * row once both channels have been seen. Returns whether the row was claimed, in which case it must not also
	 * receive the per-parameter treatment below.
	 */
	bool HandleColorPickerChannelRow(const TSharedPtr<IPropertyHandle>& InRowHandle, IDetailPropertyRow& InChildRow);

	/** Builds the picker onto the pending U row, hiding the V row it subsumes. */
	void MakeUVColorPickerRow(class UTexture2D* InColorPickerTexture);

	/** Reads the pair's current value. Bound as an attribute, so it re-reads through the handles on every query. */
	FVector2f GetColorPickerUV(TSharedPtr<IPropertyHandle> InUHandle, TSharedPtr<IPropertyHandle> InVHandle) const;

	/**
	 * Writes a picked UV back into the pair, previewing while the pick is still in progress.
	 *
	 * The picker's id is carried as a bound payload rather than read from the pending row state, which is cleared once
	 * the row is built, and it names the transaction after the pair the user sees instead of the channel written first.
	 */
	void OnColorPickerUVChanged(
		const FVector2f& InUV,
		bool bInIsDragging,
		TSharedPtr<IPropertyHandle> InUHandle,
		TSharedPtr<IPropertyHandle> InVHandle,
		FName InColorPickerId);

	/**
	 * The two channels of one color picker, collected as their rows arrive.
	 *
	 * Rows are added one at a time, so the first channel seen has to be held until its partner shows up and the
	 * pair can be replaced by a single picker.
	 */
	struct FPendingColorPicker
	{
		/** Identifies the picker the held channels belong to. None when nothing is pending. */
		FName Id;

		TSharedPtr<IPropertyHandle> UHandle;
		TSharedPtr<IPropertyHandle> VHandle;

		// Owned by the details layout, which outlives the pair's assembly within a single row-building pass.
		IDetailPropertyRow* URow = nullptr;
		IDetailPropertyRow* VRow = nullptr;

		/** Whether both channels have arrived, so the pair can replace them with a picker. */
		bool HasBothChannels() const;

		/** Forgets the held channels, so that a later row cannot pair with one of them. */
		void Reset();
	};

	/** The item state owning both the overrides being edited and the assembly defaults they reset to. */
	TWeakObjectPtr<UCharacterWardrobeItemState> ItemState;

	/** Reset once a pair is built, so that a third tagged row cannot pair with a leftover channel. */
	FPendingColorPicker PendingColorPicker;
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
