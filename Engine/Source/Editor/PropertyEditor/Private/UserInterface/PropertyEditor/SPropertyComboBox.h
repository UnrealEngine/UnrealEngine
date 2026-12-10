// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Fonts/SlateFontInfo.h"
#include "HAL/Platform.h"
#include "Input/Reply.h"
#include "Layout/Visibility.h"
#include "Misc/Attribute.h"
#include "Widgets/Input/SSearchableComboBox.h"
#include "Styling/AppStyle.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Editor/PropertyEditor/Private/UserInterface/PropertyEditor/PropertyEditorConstants.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Input/SComboBox.h"

class SToolTip;
class SWidget;
struct FGeometry;
struct FKeyEvent;
struct FSlateBrush;

class SPropertyComboBox;

template <>
struct TWidgetTypeTraits<SPropertyComboBox>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

struct FPropertyItem
{
	FString Value;
	const FSlateBrush* Icon = nullptr;
	TSharedPtr<SToolTip> ToolTip;
	bool bRestricted = false;
};

class SPropertyComboBox : public SSearchableComboBox
{
public:

	SLATE_BEGIN_ARGS( SPropertyComboBox )
		: _Font( FAppStyle::GetFontStyle( PropertyEditorConstants::PropertyFontStyle ) )
		, _ShowSearchForItemCount(-1)
	{}
		SLATE_ARGUMENT( TArray< FPropertyItem >, PropertyItemList )
		SLATE_ATTRIBUTE( FString, VisibleText )
		SLATE_EVENT( FOnSelectionChanged, OnSelectionChanged )
		SLATE_EVENT( FOnComboBoxOpening, OnComboBoxOpening )
		SLATE_ARGUMENT( FSlateFontInfo, Font )
		SLATE_ARGUMENT( int32, ShowSearchForItemCount )
	SLATE_END_ARGS()

	
	void Construct( const FArguments& InArgs );

	~SPropertyComboBox();

	/**
	 *	Sets the currently selected item for the combo box.
	 *	@param InSelectedItem			The name of the item to select.
	 */
	DLLEXPORT void SetSelectedItem( const FString& InSelectedItem );

	/** 
	 *	Sets the item list for the combo box.
	 *	@param InPropertyItemList		The item list to use.
	 */
	void SetItemList(TArray<FPropertyItem> InPropertyItemList);

private:
	void UpdateOptionsSource(TArray<FPropertyItem> InPropertyItemList);

	void OnSelectionChangedInternal( TSharedPtr<FString> InSelectedItem, ESelectInfo::Type SelectInfo );

	TSharedRef<SWidget> OnGenerateComboWidget( TSharedPtr<FString> InComboString );
	
	EVisibility GetSearchVisibility() const;

	/** SWidget interface */
	FReply OnKeyDown( const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent ) override;

private:
	TArray<FPropertyItem> PropertyItemList;
	TArray<TSharedPtr<FString>> OptionsSource;
	TMap<FString, int32> OptionToPropertyItemIndex;
	FOnSelectionChanged OnSelectionChanged;
	FSlateFontInfo Font;
	int32 ShowSearchForItemCount;
};
