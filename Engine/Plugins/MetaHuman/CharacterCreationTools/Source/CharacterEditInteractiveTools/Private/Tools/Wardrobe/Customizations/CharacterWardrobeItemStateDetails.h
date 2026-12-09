// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"
#include "IDetailCustomization.h"
#include "PropertyBagDetails.h"
#include "MaterialEdit/Customization/CharacterMaterialEditParameterDetails.h"

class FCharacterMaterialHierarchyDetails;
class IDetailLayoutBuilder;
class IDetailPropertyRow;
class IPropertyHandle;
class IPropertyUtilities;
class UCharacterMaterialEditConfig;
class UCharacterWardrobeItemState;
class UPropertyBagHierarchyRoot;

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
	virtual void AddChildRow(IDetailChildrenBuilder& ChildBuilder, TSharedPtr<IPropertyHandle> ChildHandle, IDetailGroup* PropertyGroup) override;
	virtual void OnChildRowAdded(IDetailPropertyRow& InChildRow) override;
	//~End FPropertyBagInstanceDataDetails interface

private:
	const UCharacterMaterialEditConfig* GetMappingConfig() const;
	const UPropertyBagHierarchyRoot* GetHierarchyRoot() const;
	uint32 CalculateLayoutHash() const;

	/** Resolve complete visible pairs before groups are emitted, so a merged V row cannot leave an empty group. */
	void PrepareMaterialControls(const TArray<TSharedPtr<IPropertyHandle>>& VisibleProperties);

	FCharacterMaterialEditParameterDetails::FMakeUVReset MakeUVResetFactory() const;
	FCharacterMaterialEditParameterDetails::FMakePropertyReset MakePropertyResetFactory() const;

	/** The item state owning both the overrides being edited and the assembly defaults they reset to. */
	TWeakObjectPtr<UCharacterWardrobeItemState> ItemState;

	TSharedRef<FCharacterMaterialHierarchyDetails> HierarchyDetails;
	uint32 LastLayoutHash = 0;
	bool bLayoutRefreshRequested = false;

	FCharacterMaterialEditParameterDetails ParameterDetails;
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
