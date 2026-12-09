// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SVerseClassCombo.h"
#include "Templates/SubclassOf.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SCompoundWidget.h"

class SVerseSubclassPicker;
class UVerseClass;

namespace verse
{
	class component;
}

class SVerseAssetComponentComboSimple;

template <>
struct TWidgetTypeTraits<SVerseAssetComponentComboSimple>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

// A button to open a combo menu for displaying and selecting asset component types */
// Used in the subobject editor
class SVerseAssetComponentComboSimple : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_OneParam(FOnNewAssetComponentTypeSelected, const TSubclassOf<verse::component> /* NewAssetComponentType */)

public:
	SLATE_BEGIN_ARGS(SVerseAssetComponentComboSimple) {}
		/** Occurs when the user selects an asset component type. */
		SLATE_EVENT(FOnNewAssetComponentTypeSelected, OnNewAssetComponentTypeSelected)
	SLATE_END_ARGS()

	/** Constructs a new asset component combo button. 
	 *	@param InArgs slate arguments
	 *	@param InAssetComponentClass the base class of the asset component that will be selectable
	 */
	void Construct(const FArguments& InArgs, UVerseClass* InAssetComponentClass);

private:
	TSharedRef<SComboButton> ConstructSwapComponentButton();
	
	TSharedRef<SWidget> ConstructSubclassSelectorMenu();
	
	void OnComponentClassSelected(UClass* SelectedComponentClass, EVerseClassCreateAction::Type InCreateAction);

private:
	TWeakObjectPtr<UClass> TargetAssetClassWeak;
	TWeakObjectPtr<UClass> AssetComponentBaseClassWeak;
	FText ToolTipText;

	TWeakPtr<SVerseSubclassPicker> SubclassPicker;
	TSharedPtr<SComboButton> ComboButton;
	FOnNewAssetComponentTypeSelected OnNewAssetComponentTypeSelected;

	static const float IconSize;
	static const float ThumbnailSizeHeader;
	static const float ThumbnailSizeTooltip;
};