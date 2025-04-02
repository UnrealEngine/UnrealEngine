// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SAssetView.h"
#include "Widgets/SCompoundWidget.h"

struct FAssetData;
class FAssetTextFilter;
class FAssetViewItem;
struct FContentBrowserItem;
class SAssetView;
class SSearchBox;
class SVerticalBox;
class UMetaHumanCharacter;

/** Displays a selection of presets from specified classes/folders sorted into editor asset views. */
class SMetaHumanCharacterEditorPresetsView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorPresetsView)
		{}

		/** The additional asset classes to search for as asset view filters. */
		SLATE_ARGUMENT(TArray<UClass*>, AdditionalPresetClasses)

		/** The additional directory paths to add in the view. */
		SLATE_ARGUMENT(TArray<FName>, AdditionalPresetPaths)

		/** List of assets to exclude from the view. */
		SLATE_ARGUMENT(TArray<UObject*>, ExcludedObjects)

		/** Called when item selection has changed. */
		SLATE_EVENT(FOnContentBrowserItemSelectionChanged, OnSelectionChanged)

		/** Called when item have been activated. */
		SLATE_EVENT(FOnContentBrowserItemsActivated, OnItemsActivated)

	SLATE_END_ARGS()

	/** Constructs the widget. */
	void Construct(const FArguments& InArgs);

	/** Gets the array of selected presets of this view. */
	TArray<TSharedPtr<FAssetViewItem>> GetSelectedPresets() const;

private:
	/** Makes the preset view, using the stored parameters. */
	void MakePresetView();

	/** Populates the preset paths array, using informations from editor Project Setting and specified additional paths. */
	void PopulatePresetPaths();

	/** Called when the settings button is clicked. */
	FReply OnSettingsButtonClicked();

	/** Called when the search box text has changed. */
	void OnSearchBoxTextChanged(const FText& InText);

	/** Called when the Project Settings selected directory paths have been changed. */
	void OnPresetsDirectoriesChanged();

	/** Called when the item selection of and asset view has changed. */
	void OnItemSelectionChanged(const FContentBrowserItem& InSelectedItem, ESelectInfo::Type InSelectInfo);

	/** Called when the item selection has been activated. */
	void OnItemsActivated(TArrayView<const FContentBrowserItem> ActivatedItems, EAssetTypeActivationMethod::Type ActivationMethod);

	/** Gets the allowed classes the asset views will display assets from. */
	TArray<FTopLevelAssetPath> GetAllowedClassPaths() const;

	/** Gets the name of the pointed folder using the given path string. */
	FString GetFolderNameFromPath(const FString& InPath) const;

	/** The delegate to execute when item selection has changed. */
	FOnContentBrowserItemSelectionChanged OnSelectionChangedDelegate;

	/** The delegate to execute when items have been activated. */
	FOnContentBrowserItemsActivated OnItemsActivatedDelegate;

	/** Reference to the search box used for filtering assets. */
	TSharedPtr<SSearchBox> SearchBox;

	/** Reference to the text filter shared by all asset views. */
	TSharedPtr<FAssetTextFilter> TextFilter;

	/** Reference to the box container widget for the asset views. */
	TSharedPtr<SVerticalBox> AssetViewsBox;

	/** The array of asset views, one for each directory path in the PresetPaths array. */
	TArray<TSharedPtr<SAssetView>> AssetViews;

	/** The array of additional asset classes for asset view filters. */
	TArray<UClass*> AdditionalPresetClasses;

	/** The array of additional directory paths to display in the view. */
	TArray<FName> AdditionalPresetPaths;

	/** The array of all directory paths to display in the view. */
	TArray<FName> PresetPaths;

	/** List of objects to exclude from the presets view. */
	TArray<UObject*> ExcludedObjects;
};
