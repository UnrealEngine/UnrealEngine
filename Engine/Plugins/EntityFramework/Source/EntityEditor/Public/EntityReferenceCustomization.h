// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

namespace verse
{
	class component;
	class entity;
	class component;
}

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
} // namespace UE::Editor::DataStorage

class SWidget;
class SComboButton;
class FDragDropEvent;

struct FAssetData;

class FEntityReferenceCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	virtual ~FEntityReferenceCustomization() override = default;

	/** Begin IPropertyTypeCustomization interface */
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;
	/** End IPropertyTypeCustomization interface */

	// If enabled will allow selection of an entity that matches the owning entity of the reference property
	void AllowSelfReferencing(bool bInAllowSelfReferencing) { bAllowSelfReferencing = bInAllowSelfReferencing; }

protected:
	virtual TSharedRef<SWidget> CreateEntityValueContent();

	virtual TSharedRef<SWidget> OnGetMenuContent();
	virtual void OnMenuOpenChanged(bool bOpen);
	virtual FText GetPropertyName() const;

	virtual FText GetPropertyValueName() const;
	virtual FText GetPropertyValueName_Tooltip() const;

	virtual bool OnFilterEntityWithReason(const verse::entity* InEntity, FText& OutReason) const;
	virtual bool IsEntityInteractableWithReason(const verse::entity* InEntity, FText& OutReason) const;

	virtual verse::component* GetOwningComponentFromHandle() const;
	UWorld* GetOwningWorldFromHandle() const;

	virtual bool OnAssetDraggedOver(TArrayView<FAssetData> InAssets, FText& OutReason) const;
	virtual void OnAssetDropped(const FDragDropEvent&, TArrayView<FAssetData> InAssets);

	virtual void SetEntityReference(verse::entity* Entity);
	virtual verse::entity* GetEntityFromTypedElementRowHandle(UE::Editor::DataStorage::RowHandle RowHandle);
	virtual verse::entity* InstantiateEntityFromTypeDataElementRowHandle(UE::Editor::DataStorage::RowHandle RowHandle) const;

	bool bAllowSelfReferencing = true;

private:
	TSharedPtr<IPropertyHandle> EntityReferencePropertyHandle;

	UE::Editor::DataStorage::ICoreProvider* EditorDataStorage;

	/** Main ComboButton */
	TSharedPtr<SComboButton> EntityComboButton;
};