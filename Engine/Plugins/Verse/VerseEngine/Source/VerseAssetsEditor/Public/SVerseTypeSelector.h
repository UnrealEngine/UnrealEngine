// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Algo/LevenshteinDistance.h"
#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Containers/Set.h"
#include "Containers/SparseArray.h"
#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Fonts/SlateFontInfo.h"
#include "HAL/Platform.h"
#include "HAL/PlatformCrt.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "SlateFwd.h"
#include "SPinTypeSelector.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateTypes.h"
#include "Templates/SharedPointer.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"
#include "Types/SlateEnums.h"
#include "Types/SlateStructs.h"
#include "UObject/NameTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWidget.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STableViewBase.h"

class ITableRow;
class SComboButton;
class SMenuOwner;
class SSearchBox;
class SToolTip;
class SWidget;
class UEdGraphSchema;
struct FEdGraphSchemaAction;
struct FGeometry;
struct FPointerEvent;
struct FSlateBrush;

namespace verse::Private
{
	struct FObjectReferenceType;
	typedef TSharedPtr<FObjectReferenceType> FObjectReferenceListItem;
}

typedef STreeView<FPinTypeTreeItem> SVerseTypeTreeView;
DECLARE_DELEGATE_ThreeParams(FGetPinVerseTypeTree, TArray<FPinTypeTreeItem >&, ETypeTreeFilter, TArray<FPinTypeTreeItem >&);

/** Widget for modifying the type for a variable. It displays the Verse type matching the internal UE type. This in an adaptation of SPinTypeSelector and we should eventually avoid duplicating code between those 2 widgets */
class SVerseTypeSelector : public SCompoundWidget
{
public:
	static TSharedRef<SWidget> ConstructPinTypeImage(const FSlateBrush* PrimaryIcon, const FSlateColor& PrimaryColor, TSharedPtr<SToolTip> InToolTip);
	static TSharedRef<SWidget> ConstructPinTypeImage(TAttribute<const FSlateBrush*> PrimaryIcon, TAttribute<FSlateColor> PrimaryColor);
	static TSharedRef<SWidget> ConstructPinTypeImage(UEdGraphPin* Pin);

	SLATE_BEGIN_ARGS(SVerseTypeSelector)
		: _TargetPinType()
		, _Schema(nullptr)
		, _SchemaAction(nullptr)
		, _TypeTreeFilter(ETypeTreeFilter::None)
		, _bAllowArrays(true)
		, _TreeViewWidth(300.f)
		, _TreeViewHeight(350.f)
		, _Font(FAppStyle::GetFontStyle(TEXT("NormalFont")))
		, _ReadOnly(false)
		{}
		SLATE_ATTRIBUTE( FEdGraphPinType, TargetPinType )
		SLATE_ARGUMENT( const UEdGraphSchema*, Schema )
		SLATE_ARGUMENT( TWeakPtr<const FEdGraphSchemaAction>, SchemaAction)
		SLATE_ARGUMENT( ETypeTreeFilter, TypeTreeFilter )
		SLATE_ARGUMENT( bool, bAllowArrays )
		SLATE_ATTRIBUTE( FOptionalSize, TreeViewWidth )
		SLATE_ATTRIBUTE( FOptionalSize, TreeViewHeight )
		SLATE_EVENT( FOnPinTypeChanged, OnPinTypePreChanged )
		SLATE_EVENT( FOnPinTypeChanged, OnPinTypeChanged )
		SLATE_ATTRIBUTE( FSlateFontInfo, Font )
		SLATE_ATTRIBUTE(bool, ReadOnly)
		SLATE_ARGUMENT(TArray<TSharedPtr<class IPinTypeSelectorFilter>>, CustomFilters)
	SLATE_END_ARGS()
public:
	VERSEASSETSEDITOR_API void Construct(const FArguments& InArgs, FGetPinVerseTypeTree GetPinTypeTreeFunc);

	// SWidget interface
	VERSEASSETSEDITOR_API virtual void OnMouseLeave( const FPointerEvent& MouseEvent ) override;
	// End of SWidget interface

	/**
	 * Returns the FText to use for a given schema category
	 *
	 * @param	Category	The category to convert into a FText.
	 *
	 * @return	The text to display for the category.
	 */
	VERSEASSETSEDITOR_API static FText GetCategoryText(const FName Category);

	/**
	 * Returns the FText to use as description for a given pin
	 *
	 * @param	Pin		The pin to get the description for
	 *
	 * @return	The text to display as description.
	 */
	FText GetPinDescription(const FPinTypeTreeItem& Pin) const;

	/**
	 * Register a description to use for a given type
	 *
	 * @param	Type		The type of object to register
	 * @param	Description	The description to use for the given type
	 */
	VERSEASSETSEDITOR_API void AddObjectDescription(UObject* Type, const FText& Description);

private:
	/** Gets the icon (value, array, set, or map) for the type being manipulated */
	const FSlateBrush* GetTypeIconImage() const;

	/** Gets the type-specific color for the type being manipulated */
	FSlateColor GetTypeIconColor() const;

	/** Gets a succinct type description for the type being manipulated */
	FText GetTypeDescription(bool bIncludeSubcategory = false) const;

	TSharedPtr<SComboButton>		TypeComboButton;
	TSharedPtr<SSearchBox>			FilterTextBox;
	TSharedPtr<SVerseTypeTreeView>	TypeTreeView;
	
	/** The pin attribute that we're modifying with this widget */
	TAttribute<FEdGraphPinType>		TargetPinType;

	/** Delegate that is called every time the pin type changes (before and after). */
	FOnPinTypeChanged			OnTypeChanged;
	FOnPinTypeChanged			OnTypePreChanged;

	/** Delegate for the type selector to retrieve the pin type tree (passed into the Construct so the tree can depend on the situation) */
	FGetPinVerseTypeTree		GetPinTypeTree;

	/** Schema in charge of determining available types for this pin */
	const UEdGraphSchema*				Schema;

	/** Schema action related to the pin selection */
	TWeakPtr<const FEdGraphSchemaAction> SchemaAction;

	/** UEdgraphSchema::ETypeTreeFilter flags for filtering available types*/
	ETypeTreeFilter				TypeTreeFilter;

	/** Desired width of the tree view widget */
	TAttribute<FOptionalSize>	TreeViewWidth;

	/** Desired height of the tree view widget */
	TAttribute<FOptionalSize>	TreeViewHeight;

	/** TRUE when the right mouse button is pressed, keeps from handling a right click that does not begin in the widget */
	bool bIsRightMousePressed;

	/** Whether or not the type is read only and not editable (implies a different style) */
	TAttribute<bool> ReadOnly;

	/** Total number of filtered pin type items. This count excludes category items and reference subtypes. */
	int32 NumFilteredPinTypeItems;

	/** Total number of valid pin type items, that could be filtered. This count excludes category items and reference subtypes. */
	int32 NumValidPinTypeItems;

	/** Holds a cache of the allowed Object Reference types for the last sub-menu opened. */
	TArray<verse::Private::FObjectReferenceListItem> AllowedObjectReferenceTypes;
	TWeakPtr<SListView<verse::Private::FObjectReferenceListItem>> WeakListView;
	TWeakPtr<SMenuOwner> PinTypeSelectorMenuOwner;

	/** Holds a cache of the allowed Object Reference types for the current pin type, to be shown inline. */
	TArray<verse::Private::FObjectReferenceListItem> CurrentPinAllowedObjectReferenceTypes;

	/** An interface to optionally apply a custom filter to the available pin type items for display. */
	TArray<TSharedPtr<class IPinTypeSelectorFilter>> CustomFilters;

	/** Holds custom description for the different sub types. */
	TMap<FObjectKey, FText> StructureDescriptions;

	/** Array checkbox support functions */
	ECheckBoxState IsArrayChecked() const;
	void OnArrayCheckStateChanged(ECheckBoxState NewState);

	/** Toggles the variable type as an array */
	void OnArrayStateToggled();

	/** Updates the variable container type: */
	void OnContainerTypeSelectionChanged(EPinContainerType PinContainerType);

	/** Array containing the unfiltered list of all supported types this pin could possibly have */
	TArray<FPinTypeTreeItem>		TypeTreeRoot;
	/** Array containing a filtered list, according to the text in the searchbox */
	TArray<FPinTypeTreeItem>		FilteredTypeTreeRoot;

	/** Treeview support functions */
	TSharedRef<ITableRow> GenerateTypeTreeRow(FPinTypeTreeItem InItem, const TSharedRef<STableViewBase>& OwnerTree);
	void OnTypeSelectionChanged(FPinTypeTreeItem Selection, ESelectInfo::Type SelectInfo);
	void GetTypeChildren(FPinTypeTreeItem InItem, TArray<FPinTypeTreeItem>& OutChildren);

	/** Listview support functions for sub-menu */
	TSharedRef<ITableRow> GenerateObjectReferenceTreeRow(verse::Private::FObjectReferenceListItem InItem, const TSharedRef<STableViewBase>& OwnerTree);
	void OnObjectReferenceSelectionChanged(verse::Private::FObjectReferenceListItem InItem, ESelectInfo::Type SelectInfo);

	/** Reference to the menu content that's displayed when the type button is clicked on */
	TSharedPtr<SMenuOwner> MenuContent;
	TSharedRef<SWidget>	GetMenuContent();
	TSharedRef<SWidget> GetPinContainerTypeMenuContent();

	/** Type searching support */
	FText SearchText;
	void OnFilterTextChanged(const FText& NewText);
	void OnFilterTextCommitted(const FText& NewText, ETextCommit::Type CommitInfo);

	/** Helper to generate the filtered list of types, based on the supported types of the schema */
	void FilterUnsupportedTypes(TArray<FPinTypeTreeItem>& UnfilteredList);

	/** Helper to generate the filtered list of types, based on the search string matching */
	bool GetChildrenMatchingSearch(const FText& SearchText, const TArray<FPinTypeTreeItem>& UnfilteredList, TArray<FPinTypeTreeItem>& OutFilteredList, FTopLevenshteinResult<FPinTypeTreeItem>& OutTopLevenshteinResult);

	/** Callback to get the tooltip text for the pin type combo box */
	FText GetToolTipForComboBoxType() const;

	/** Callback to get the tooltip for the array button widget */
	FText GetToolTipForArrayWidget() const;

	/** Callback to get the tooltip for the container type dropdown widget */
	FText GetToolTipForContainerWidget() const;

	/** Callback to get the display text for the total pin type item count */
	FText GetPinTypeItemCountText() const;

	/**
	 * Helper function to create widget for the sub-menu
	 *
	 * @param InItem				Tree item to use for the callback when a menu item is selected
	 * @param InPinType				Pin type for generation of the widget to display for the menu entry
	 * @param InIconBrush			Brush icon to use for the menu entry item
	 * @param InTooltip				The simple tooltip to use for the menu item, an advanced tooltip link will be auto-generated based on the PinCategory
	 */
	TSharedRef<SWidget> CreateObjectReferenceWidget(FPinTypeTreeItem InItem, FEdGraphPinType& InPinType, const FSlateBrush* InIconBrush, FText InSimpleTooltip) const;

	/** Gets the allowable object types for an tree item, used for building the sub-menu */
	TSharedRef< SWidget > GetAllowedObjectTypes(FPinTypeTreeItem InItem);

	/** Fills the provided array with generated list items based on a pin type's allowed reference types, which could then be used as the item source for a list view */
	void GenerateAllowedObjectTypesList(TArray<verse::Private::FObjectReferenceListItem>& OutList, FPinTypeTreeItem InItem) const;
	
	/**
	 * When a pin type is selected, handle it
	 *
	 * @param InItem				Item selected
	 * @param InPinCategory			This is the PinType's category, must be provided separately as the PinType in the tree item is always Object Types for any object related type.
	 */
	void OnSelectPinType(FPinTypeTreeItem InItem, FName InPinCategory);

	/** Called whenever the custom filter options are changed. */
	void OnCustomFilterChanged();

	/**
	 * Returns the FText to use for a given UObject
	 *
	 * @param	SubCategoryObject	The object to convert into a FText.
	 *
	 * @return	The text to display for the sub category.
	 */
	FText GetSubCategoryObjectText(const UObject* SubCategoryObject) const;
};
