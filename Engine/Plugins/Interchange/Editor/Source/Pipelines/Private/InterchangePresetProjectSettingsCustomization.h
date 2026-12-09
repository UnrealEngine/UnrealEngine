// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorUndoClient.h"
#include "IDetailCustomization.h"
#include "InterchangePresetProjectSettings.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Views/SListView.h"

class IPropertyHandle;
class SInterchangePresetList;
class UInterchangeImportPresetAsset;

class FInterchangePresetSettingsCustomization : public IDetailCustomization, public FSelfRegisteringEditorUndoClient
{
public:

	~FInterchangePresetSettingsCustomization();

	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

	//~ Begin FSelfRegisteringEditorUndoClient interface
	virtual bool MatchesContext(const FTransactionContext& InContext, const TArray<TPair<UObject*, FTransactionObjectEvent>>& TransactionObjectContexts) const override;
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;
	//~ End FSelfRegisteringEditorUndoClient interface

private:

	// This function avoid calling an expensive and unresponsive ForceRefreshDetails on the DetailLayoutBuilder
	void RefreshProfileBar();

	// Rebuilds the cached widgets from the current settings state (shared by config reload and undo/redo).
	void RefreshWidgets();

	// Refreshes the cached widgets when the settings object is reloaded from config (e.g. Reset to Defaults).
	void HandleSettingsReloaded();

	TSharedRef<SWidget> BuildProfileBar();
	TSharedRef<SWidget> CreateProfileTab(int32 Index);
	TSharedRef<SWidget> BuildPresetWidget();

private:

	// Pointer given by GetDefault/GetMutableDefault that will always outlive this customization class
	TObjectPtr<UInterchangePresetProjectSettings> SettingsCDO;
	TSharedPtr<SHorizontalBox> ProfileBar;
	TSharedPtr<SListView<int32>> PresetListView;
	TSharedPtr<SInterchangePresetList> PresetWidget;

	// Handle to the Profiles array property in order for the settings editor to write them to config files
	TSharedPtr<IPropertyHandle> ProfilesHandle;

	// Handle to the DefaultProfile property so edits to the Default profile are notified and persisted the
	// same way Profiles entries are (it is a separate property from the Profiles array).
	TSharedPtr<IPropertyHandle> DefaultProfileHandle;

	// Tint "SegmentedCombo.Right" with the same Primary colors as the active left segment uses.
	FComboButtonStyle ActiveTabComboStyle;
	bool bActiveTabComboStyleInitialized = false;
};

class SInterchangePresetList : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SInterchangePresetList){}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UInterchangePresetProjectSettings* InSettings, TSharedPtr<IPropertyHandle> InProfilesHandle, TSharedPtr<IPropertyHandle> InDefaultProfileHandle);

	void Refresh();
	private:

	// Returns the property handle that owns the active profile (DefaultProfile when the Default profile is
	// active, otherwise the Profiles array) so preset edits notify and persist the correct property.
	TSharedPtr<IPropertyHandle> GetActiveProfileHandle() const;

	struct FRowItem
	{
		// Index into the active profile's PresetAssets array. 
		int32 Index = INDEX_NONE;
	};

	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FRowItem> Item, const TSharedRef<STableViewBase>& OwnerTable);
	void OnAddClicked();
	void OnEmptyClicked();
	void BuildSource();

	FOptionalSize GetListMaxHeight() const;

	// Resolves a FInterchangeImportPresetAssetSettings for a row index, or null if out of range
	// (e.g. after "Reset to Defaults" reallocates/shrinks the array).
	// Never returns a stale pointer.
	FInterchangeImportPresetAssetSettings* ResolvePresetAssetSettings(int32 Index) const;

	// Loads (or resolves if already in memory) the UInterchangeImportPresetAsset referenced by the row,
	// so read-only rows can display its translator class and import type. Null if unset or not loadable.
	const UInterchangeImportPresetAsset* ResolvePresetAssetObject(int32 Index) const;

private:

	UInterchangePresetProjectSettings* SettingsCDO;
	TSharedPtr<class IPropertyHandle> ProfilesHandle;
	TSharedPtr<class IPropertyHandle> DefaultProfileHandle;
	TSharedPtr<SListView<TSharedPtr<FRowItem>>> ListView;
	TSharedPtr<class SBox> ListContainer;
	TArray<TSharedPtr<FRowItem>> Items;
	TArray<TSharedPtr<EInterchangeImportPreset>> EnumOptions;
	TSharedPtr<class SSearchBox> SearchBox;
	FText SearchText;
};
