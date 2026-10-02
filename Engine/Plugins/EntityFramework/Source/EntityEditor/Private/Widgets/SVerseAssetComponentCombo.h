// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "SVerseClassCombo.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SCompoundWidget.h"

class IAssetComponentEditorUtilities;
class IToolTip;
class SBox;
class SVerseSubclassPicker;

namespace verse
{
	class component;
}

class SVerseAssetComponentCombo;

template <>
struct TWidgetTypeTraits<SVerseAssetComponentCombo>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

/** A combo button for displaying and selecting asset component types which can replace a target asset component. */
class SVerseAssetComponentCombo : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_TwoParams(FOnNewAssetComponentTypeSelected, const verse::component& /* TargetComponent */, const TSubclassOf<verse::component> /* NewAssetComponentType */)

public:
	SLATE_BEGIN_ARGS(SVerseAssetComponentCombo) {}
		/** Occurs when the user selects an asset component type. */
		SLATE_EVENT(FOnNewAssetComponentTypeSelected, OnNewAssetComponentTypeSelected)
	SLATE_END_ARGS()

	/** Constructs a new asset component combo button. 
	 *	@param InArgs slate arguments
	 *	@param InTargetComponent the target component which will be used to generate the list of components which can be selected.
	 */
	void Construct(const FArguments& InArgs, TNotNull<verse::component*> InTargetComponent);

private:
	
	TSharedRef<SWidget> ConstructThunbnailWidget(TNotNull<UClass*> AssetComponentBaseClass, TNotNull<const UClass*> AssetType);
	TSharedRef<SComboButton> ConstructUtilityMenuButton(TNotNull<UClass*> AssetComponentBaseClass);
	TSharedRef<SComboButton> ConstructSwapComponentButton();

	TSharedRef<SWidget> ConstructUtilityMenu();
	TSharedRef<SWidget> ConstructSubclassSelectorMenu();

	TSharedPtr<IToolTip> GetCachedThumbnailToolTip() const;

	void GetTargetAssetDatas(TArray<FAssetData>& OutTargetAssetDatas) const;
	void GetTargetAssetObjects(TArray<TNotNull<UObject*>>& OutTargetAssetObjects) const;

	void OnBrowseToAsset();
	void OnOpenAsset();
	void OnReplaceComponent();
	void OnComponentClassSelected(UClass* SelectedComponentClass, EVerseClassCreateAction::Type InCreateAction);

private:
	TWeakObjectPtr<verse::component> TargetComponentWeak;
	TWeakObjectPtr<UClass> AssetComponentBaseClassWeak;
	TWeakObjectPtr<const UClass> TargetAssetClassWeak;
	FTopLevelAssetPath TargetAssetPath;
	FText ToolTipText;

	TWeakPtr<SVerseSubclassPicker> SubclassPicker;
	TSharedPtr<SComboButton> ComboButton;
	mutable TSharedPtr<IToolTip> ThumbnailToolTipCache;
	TSharedPtr<SBox> MenuContentContainer;
	FOnNewAssetComponentTypeSelected OnNewAssetComponentTypeSelected;

	static const float IconSize;
	static const float ThumbnailSizeHeader;
	static const float ThumbnailSizeTooltip;
};

class SVerseAssetComponentComboSimple;

template <>
struct TWidgetTypeTraits<SVerseAssetComponentComboSimple>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

// A button to open a combo menu for displaying and selecting asset component types */
// This is a simpler version of the SVerseAssetComponentCombo above and is used in the subobject editor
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