// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NiagaraAssetBrowserPreview.h"
#include "SNiagaraAssetBrowserContent.h"
#include "NiagaraMenuFilters.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SItemSelector.h"
#include "NiagaraAssetTagDefinitions.h"
#include "SAssetEditorViewport.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "MRUFavoritesList.h"
#include "Editor/EditorEngine.h"

#define UE_API NIAGARAEDITOR_API

class FNiagaraSystemViewModel;

class SNiagaraAssetBrowser : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraAssetBrowser)
		: _RecentAndFavoritesList(GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->GetRecentlyOpenedAssets())
		, _SaveSettingsName("NiagaraAssetBrowser")
		, _AssetSelectionMode(ESelectionMode::Single)
		{
		}
		SLATE_ARGUMENT(TArray<UClass*>, AvailableClasses)
		SLATE_ATTRIBUTE(const FMainMRUFavoritesList*, RecentAndFavoritesList)
		SLATE_ARGUMENT(TOptional<FName>, SaveSettingsName)
		SLATE_ARGUMENT(TOptional<FText>, EmptySelectionMessage)
		SLATE_ARGUMENT(ESelectionMode::Type, AssetSelectionMode)
		SLATE_EVENT(FOnAssetSelected, OnAssetSelected)
		SLATE_EVENT(FOnAssetsActivated, OnAssetsActivated)
		SLATE_ARGUMENT(TSharedPtr<SWidget>, AdditionalWidget)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs);
	UE_API virtual ~SNiagaraAssetBrowser() override;

	UE_API void RefreshBackendFilter() const;

	UE_API TArray<FAssetData> GetSelectedAssets() const;
	
	UE_API TArray<UClass*> GetDisplayedAssetTypes() const;

	UE_API void InitContextMenu();
private:
	/** This function should take into account all the different widgets states that could affect the FARFilter. */
	UE_API FARFilter GetCurrentBackendFilter() const;
	
	UE_API bool ShouldFilterAsset(const FAssetData& AssetData) const;
	
	UE_API void PopulateFiltersSlot();
	UE_API void PopulateAssetBrowserContentSlot();
	UE_API void PopulateAssetBrowserDetailsSlot();
	
	UE_API TArray<TSharedRef<FNiagaraAssetBrowserMainFilter>> GetMainFilters() const;
	UE_API TArray<TSharedRef<FNiagaraAssetBrowserMainFilter>> GetAllFilters() const;

private:
	/** This has to be called whenever any kind of filtering changes and refreshes the actual asset view */
	UE_API void OnFilterChanged() const;

	struct FSearchItem
	{
		TArray<TSharedRef<FNiagaraAssetBrowserMainFilter>> Path;

		TSharedPtr<FNiagaraAssetBrowserMainFilter> GetEntry() const
		{
			TSharedPtr<FNiagaraAssetBrowserMainFilter> Entry = nullptr;
			
			if(Path.Num() > 0)
			{
				Entry = Path[Path.Num() - 1];
			}
			
			return Entry;
		}

		bool operator==(const FSearchItem& Item) const
		{
			return Path == Item.Path;
		}
	};
	
	UE_API void OnFilterSearchTextChanged(const FText& Text);
	UE_API void OnSearchButtonClicked(SSearchBox::SearchDirection SearchDirection);
	UE_API void OnFilterSearchTextCommitted(const FText& Text, ETextCommit::Type Arg);
	UE_API TOptional<SSearchBox::FSearchResultData> GetSearchResultData() const;
	UE_API void GenerateSearchItems(TSharedRef<FNiagaraAssetBrowserMainFilter> Root, TArray<TSharedRef<FNiagaraAssetBrowserMainFilter>> ParentChain, TArray<FSearchItem>& OutSearchItems) const;
	UE_API void ExpandMainFilterSearchResults();
	UE_API void SelectNextMainFilterSearchResult();
	UE_API void SelectPreviousMainFilterSearchResult();

	UE_API void OnGetChildFiltersForFilter(TSharedRef<FNiagaraAssetBrowserMainFilter> NiagaraAssetBrowserMainFilter, TArray<TSharedRef<FNiagaraAssetBrowserMainFilter>>& OutChildren) const;
	UE_API bool OnCompareMainFiltersForEquality(const FNiagaraAssetBrowserMainFilter& NiagaraAssetBrowserMainFilter, const FNiagaraAssetBrowserMainFilter& NiagaraAssetBrowserMainFilter1) const;
	
	UE_API TSharedRef<ITableRow> GenerateWidgetRowForMainFilter(TSharedRef<FNiagaraAssetBrowserMainFilter> MainFilter, const TSharedRef<STableViewBase>& OwningTable) const;
	
	UE_API void OnAssetSelected(const FAssetData& AssetData);
	UE_API void OnAssetsActivated(const TArray<FAssetData>& AssetData, EAssetTypeActivationMethod::Type) const;
	UE_API TSharedPtr<SWidget> OnGetAssetContextMenu(const TArray<FAssetData>& AssetData) const;
	UE_API TSharedRef<SToolTip> OnGetCustomAssetTooltip(FAssetData& AssetData);
	UE_API void OnMainFilterSelected(TSharedPtr<FNiagaraAssetBrowserMainFilter> MainFilter, ESelectInfo::Type Arg);
	
	UE_API void OnAssetTagActivated(const FNiagaraAssetTagDefinition& NiagaraAssetTagDefinition);

	UE_API TArray<TSharedRef<FFrontendFilter>> OnGetExtraFrontendFilters() const;
	UE_API void OnExtendAddFilterMenu(UToolMenu* ToolMenu) const;

	UE_API bool OnIsAssetRecent(const FAssetData& AssetCandidate) const;

	bool GetShouldDisplayViewport() const { return bShouldDisplayViewport; }
	
	UE_API EVisibility OnGetViewportVisibility() const;
	UE_API EVisibility OnGetThumbnailVisibility() const;
	UE_API EVisibility OnGetShouldDisplayVisibilityCheckbox() const;

	UE_API ECheckBoxState OnShouldDisplayViewport() const;
	UE_API void OnShouldDisplayViewportChanged(ECheckBoxState CheckBoxState);
	UE_API FText OnGetShouldDisplayViewportTooltip() const;

	UE_API void OnAssetBrowserConfigPropertyChanged(const FPropertyChangedEvent& PropertyChangedEvent);
	
	UE_API void SaveSettings() const;
	UE_API void LoadSettings();
private:
	TArray<UClass*> AvailableClasses;
	TAttribute<const FMainMRUFavoritesList*> RecentAndFavoritesList;
	TOptional<FName> SaveSettingsName;
	TOptional<FText> EmptySelectionMessage;
	FOnAssetSelected OnAssetSelectedDelegate;
	FOnAssetsActivated OnAssetsActivatedDelegate;
	ESelectionMode::Type AssetSelectionMode = ESelectionMode::Single;
	bool bShouldDisplayViewport = false;

	mutable TMap<FNiagaraAssetTagDefinition, TSharedRef<FFrontendFilter>> DropdownFilterCache;
	TArray<TSharedRef<FNiagaraAssetBrowserMainFilter>> AssetBrowserMainFilters;

	TArray<FSearchItem> SourceSearchResults;
	TOptional<FSearchItem> FocusedSearchResult;
private:
	TSharedPtr<STreeView<TSharedRef<FNiagaraAssetBrowserMainFilter>>> MainFilterSelector;
	TSharedPtr<SNiagaraAssetBrowserContent> AssetBrowserContent;
	TSharedPtr<SWidget> DetailsContainer;
	TSharedPtr<SWidgetSwitcher> DetailsSwitcher;
	TSharedPtr<SNiagaraAssetBrowserPreview> PreviewViewport;

	SSplitter::FSlot* FiltersSlot = nullptr;
	SSplitter::FSlot* AssetBrowserContentSlot = nullptr;
	SSplitter::FSlot* AssetBrowserDetailsAreaSlot = nullptr;
	SWidgetSwitcher::FSlot* AssetBrowserDetailsSlot = nullptr;
	SVerticalBox::FSlot* AdditionalWidgetSlot = nullptr;

	/** Used to temporarily stop saving & loading config state.
	 * This is used for initialization where setting the default state should not be saved into config.*/
	bool bSuppressSaveAndLoad = false;
	
	/** We use this fallback as a means to save our last selected filter, in case we have no valid active selections anymore. */
	mutable FName LastSelectedMainFilterIdentifierFallback = NAME_None;
};

class SNiagaraAssetBrowserWindow : public SWindow
{
public:
	SLATE_BEGIN_ARGS(SNiagaraAssetBrowserWindow)
		{
		}
		SLATE_ARGUMENT(SNiagaraAssetBrowser::FArguments, AssetBrowserArgs)
		SLATE_ARGUMENT(TOptional<FText>, WindowTitle)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs);

	UE_API bool HasSelectedAssets() const;
	UE_API TArray<FAssetData> GetSelectedAssets() const;
	
protected:	
	UE_API void OnAssetsActivated(const TArray<FAssetData>& AssetData, EAssetTypeActivationMethod::Type ActivationType);

	UE_API virtual void OnFocusLost(const FFocusEvent& InFocusEvent) override;
	UE_API virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
protected:
	TSharedPtr<SNiagaraAssetBrowser> AssetBrowser;
private:
	FOnAssetsActivated OnAssetsActivatedDelegate;
};

class SNiagaraCreateAssetWindow : public SNiagaraAssetBrowserWindow
{
	SLATE_BEGIN_ARGS(SNiagaraCreateAssetWindow)
		{
		}
		SLATE_ARGUMENT(SNiagaraAssetBrowserWindow::FArguments, AssetBrowserWindowArgs)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs, UClass& CreatedClass);

	bool ShouldProceedWithAction() const { return bProceedWithAction; }
private:
	/** The function that will be called by our buttons or by the asset picker itself if double-clicking, hitting enter etc. */
	UE_API void OnAssetsActivatedInternal(const TArray<FAssetData>& AssetData, EAssetTypeActivationMethod::Type);
	
	UE_API FReply Proceed();
	UE_API FReply Cancel();

	UE_API FText GetCreateButtonTooltip() const;
private:
	TWeakObjectPtr<UClass> CreatedClass;
	bool bProceedWithAction = false;
};

class SNiagaraAddEmitterToSystemWindow : public SNiagaraAssetBrowserWindow
{
	SLATE_BEGIN_ARGS(SNiagaraAddEmitterToSystemWindow)
	{
	}
		SLATE_ARGUMENT(SNiagaraAssetBrowserWindow::FArguments, AssetBrowserWindowArgs)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs, TSharedRef<FNiagaraSystemViewModel> SystemViewModel);
private:
	/** The function that will be called by our buttons or by the asset picker itself if double-clicking, hitting enter etc. */
	UE_API void OnAssetsActivatedInternal(const TArray<FAssetData>& AssetData, EAssetTypeActivationMethod::Type) const;

	UE_API FReply AddEmptyEmitter();
	UE_API FReply AddSelectedEmitters();
	UE_API FReply Cancel();
	
	UE_API FText GetAddButtonTooltip() const;
private:
	TWeakPtr<FNiagaraSystemViewModel> WeakSystemViewModel;
};

#undef UE_API
