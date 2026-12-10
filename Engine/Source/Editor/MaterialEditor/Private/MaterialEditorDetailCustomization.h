// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/Views/STableViewBase.h"
#include "Widgets/Views/STableRow.h"
#include "IDetailCustomization.h"
#include "PropertyHandle.h"

class IDetailLayoutBuilder;
class SComboButton;
class SEditableText;

DECLARE_DELEGATE_OneParam(FOnCollectParameterGroups, TArray<FString>*);

class FMaterialExpressionParameterDetails : public IDetailCustomization
{
public:

	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<class IDetailCustomization> MakeInstance(FOnCollectParameterGroups InCollectGroupsDelegate);
	
	/** Constructor requires a delegate to populate group names with */
	FMaterialExpressionParameterDetails(FOnCollectParameterGroups InCollectGroupsDelegate);

	/** IDetailCustomization interface */
	virtual void CustomizeDetails( IDetailLayoutBuilder& DetailLayout ) override;

protected:
	/** Default constructor for child overrides */
	FMaterialExpressionParameterDetails();

	/** Populates the group name that this parameter details uses */
	void PopulateGroups();

	/** Functions used to make the custom combo button with editable text */
	TSharedRef< ITableRow > MakeDetailsGroupViewWidget( TSharedPtr<FString> Item, const TSharedRef< STableViewBase >& OwnerTable );
	void OnSelectionChanged( TSharedPtr<FString> ProposedSelection, ESelectInfo::Type SelectInfo );
	void OnTextCommitted( const FText& InText, ETextCommit::Type CommitInfo);
	FString OnGetString() const;
	FText OnGetText() const;
	void OnSliderMinMaxEdited();

protected:
	/** The property handle to the groups */
	TSharedPtr<class IPropertyHandle> GroupPropertyHandle;

	/** Custom widgets (combo button with editable text) to access the property with */
	TWeakPtr<SComboButton> GroupComboButton;
	TWeakPtr<SEditableText> GroupEditBox;
	TWeakPtr<SListView<TSharedPtr<FString>>> GroupListView;

	/** Delegate to call to collect a list of groups with */
	FOnCollectParameterGroups CollectGroupsDelegate;

	/** A list of all group names to choose from */
	TArray<TSharedPtr<FString>> GroupsSource;

	TArray<TWeakObjectPtr<UObject>> ScalarParameterObjects;
	TArray<TSharedPtr<IPropertyHandle>> DefaultValueHandles;
};

class FMaterialExpressionLayersParameterDetails : public FMaterialExpressionParameterDetails
{
public:

	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<class IDetailCustomization> MakeInstance(FOnCollectParameterGroups InCollectGroupsDelegate);

	/** Constructor requires a delegate to populate group names with */
	FMaterialExpressionLayersParameterDetails(FOnCollectParameterGroups InCollectGroupsDelegate);

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;

	void ResetCategory(IDetailLayoutBuilder* DetailLayout);
};

/** 
 * Customizes the details of a CollectionParameter node, 
 * specifically creating a vertical box for ParameterName with only valid entries based on the current collection. 
 */
class FMaterialExpressionCollectionParameterDetails : public IDetailCustomization
{
public:

	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<class IDetailCustomization> MakeInstance(bool bInIncludeScalars);

	/** Constructor requires a delegate to populate group names with */
	FMaterialExpressionCollectionParameterDetails(bool bInIncludeScalars);

	/** IDetailCustomization interface */
	virtual void CustomizeDetails( IDetailLayoutBuilder& DetailLayout ) override;

private:
	/** One row of the parameter name dropdown */
	struct FParameterListItem
	{
		enum class EKind : uint8
		{
			Scalar,
			Vector,
			/** Non-selectable group title */
			Header,
			/** Shown when there is nothing to pick */
			None,
		};

		FName ParameterName;
		/** Id of parameter to pick. A scalar and a vector can share a name but Ids are unique. */
		FGuid ParameterId;
		FText Label;
		EKind Kind;
	};
	using FParameterListItemPtr = TSharedPtr<FParameterListItem>;

	/** Populates the group name that this parameter details uses */
	void PopulateParameters(const FString& FilterText);

	/** Functions used to make the custom combo button with editable text */
	TSharedRef< ITableRow > MakeDetailsGroupViewWidget( FParameterListItemPtr Item, const TSharedRef< STableViewBase >& OwnerTable );
	void OnSelectionChanged( FParameterListItemPtr ProposedSelection, ESelectInfo::Type SelectInfo );
	void OnFilterTextChanged(const FText& InFilterText);
	/** Rebuilds the dropdown from the collection's current state each time it opens */
	void OnParameterMenuOpened();

	FText GetToolTipText() const;
	/** The collection currently assigned, or null if none or multiple different ones are selected */
	class UMaterialParameterCollection* GetCollection() const;
	/** The parameter the edited nodes use (their stored ParameterId), or null if there is no single valid one */
	const struct FCollectionParameterBase* GetSelectedParameter(FParameterListItem::EKind& OutKind) const;
	/** Type of the parameter the node currently points at, or None if there is no single valid one (always None for Collection Transform nodes) */
	FParameterListItem::EKind GetSelectedParameterKind() const;
	FText GetParameterNameString() const;
	bool IsParameterNameComboEnabled() const;
	void OnCollectionChanged();

private:

	TSharedPtr<class IPropertyHandle> CollectionPropertyHandle;

	/** The property handle to the parameter name */
	TSharedPtr<class IPropertyHandle> ParameterNamePropertyHandle;

	/** The nodes being edited; their ParameterId is not exposed as a property, so it is read and written directly */
	TArray<TWeakObjectPtr<UObject>> EditedObjects;

	TWeakPtr<SComboButton> ParameterComboButton;
	TWeakPtr<SListView<FParameterListItemPtr>> ParameterListView;
	/** Text entry to filter parameters */
	TSharedPtr<class SSearchBox> ParameterSearchBox;

	/** The dropdown rows: parameters to choose from, plus group headers when grouped */
	TArray<FParameterListItemPtr> ParametersSource;

	/** Whether to include scalars in this detail customization */
	bool bIncludeScalars;
};


/**
 * Customizes the details of a Composite node,
 * specifically exposing pinbases.
 */
class FMaterialExpressionCompositeDetails : public IDetailCustomization
{
public:

	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<class IDetailCustomization> MakeInstance();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

/**
 * Customizes the details of a Color Ramp node, adding a gradient slider to the panel
 */
class FMaterialExpressionColorRampCustomization : public IDetailCustomization
{
public:

	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<class IDetailCustomization> MakeInstance();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

/**
 * Customizes the details of Operator node
 */
class FMaterialExpressionOperatorCustomization : public IDetailCustomization
{
public:
	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;
};

class FMaterialDetailCustomization : public IDetailCustomization
{
public:

	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<class IDetailCustomization> MakeInstance();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails( IDetailLayoutBuilder& DetailLayout ) override;
};

class FMaterialFunctionDetailCustomization : public IDetailCustomization
{
public:

	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<class IDetailCustomization> MakeInstance();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;

private:
	/** An entry of the Preview Shading Model dropdown. */
	struct FPreviewShadingModelItem
	{
		/** Unset for "Automatic". */
		TOptional<uint8> ShadingModel;
		FText DisplayName;
		FText ToolTip;
		bool bIsSeparator = false;
	};
	using ItemPtr = TSharedPtr<FPreviewShadingModelItem>;

	TArray<ItemPtr> PreviewShadingModelItems;

	TWeakPtr<SComboButton> PreviewShadingModelComboButton;
	TWeakPtr<SListView<ItemPtr>> PreviewShadingModelListView;
};
