// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "LocalizationDescriptor.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class IPlugin;
class ITableRow;
class STableViewBase;
class SVerticalBox;

/**
 * Plugin list on the left, and the selected plugin's .uplugin "LocalizationTargets" on the right.
 * Edits are applied to a working copy and written with IPlugin::UpdateDescriptor on Save
 * (the .uplugin is checked out first). Plugins that can't be edited in this editor
 * (engine plugins in an installed engine, Fab/Marketplace plugins) are shown read-only.
 */
class SPluginLocalizationTargetsWindow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPluginLocalizationTargetsWindow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Determines if the window can safely close. Prompts the user to discard unsaved changes if needed. */
	bool CanCloseWindow() const;

private:
	struct FPluginItem
	{
		explicit FPluginItem(const TSharedRef<IPlugin>& InPlugin) : Plugin(InPlugin) {}
		TSharedRef<IPlugin> Plugin;
	};

	using FPluginItemPtr = TSharedPtr<FPluginItem>;
	using FTargetPtr = TSharedPtr<FLocalizationTargetDescriptor>;
	using FPolicyPtr = TSharedPtr<ELocalizationTargetDescriptorLoadingPolicy::Type>;
	using FGenerationPolicyPtr = TSharedPtr<ELocalizationConfigGenerationPolicy::Type>;

	// Plugin list
	void RefreshPluginList();
	void ApplyFilter(bool bRefresh = true);
	TSharedRef<ITableRow> OnGeneratePluginRow(FPluginItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
	void OnPluginSelectionChanged(FPluginItemPtr Item, ESelectInfo::Type SelectInfo);
	TSharedRef<SWidget> MakeFilterToggle(bool* bValue, const FText& Label, const FText& ToolTip);

	// Target editor
	void LoadSelectedPluginTargets();
	void RebuildTargetsPanel();
	TSharedRef<SWidget> MakeTargetRow(FTargetPtr Target);
	TSharedRef<SWidget> MakeAddTargetMenu();
	void AddTarget(const FString& Name);
	bool HasEditedTarget(const FString& Name) const;
	TArray<FString> FindTargetNamesOnDisk() const;
	bool ValidateEditedTargets(FText& OutError) const;
	FReply OnSaveClicked();
	FReply OnRevertClicked();
	FReply OnFixAllClicked();

	FText GetSelectedPluginTitle() const;
	FText GetSelectedPluginPath() const;
	bool IsSelectedPluginEditable() const;
	FText GetReadOnlyReason() const;
	bool FilterBySettings() const;

	bool DiscardChangesAndContinue(const FText DiscardReason) const;

	static FText PolicyToText(ELocalizationTargetDescriptorLoadingPolicy::Type Policy);
	static FText GenerationPolicyToText(ELocalizationConfigGenerationPolicy::Type Policy);
	static FText DescribeTargets(const IPlugin& Plugin);

	/**
	* All the plugins
	*/
	TArray<FPluginItemPtr> AllItems;
	/**
	* The list of plugins that are viewed (filtered from FilteredItemsView by the search text)
	*/
	TArray<FPluginItemPtr> FilteredItems;
	/**
	* The filtered list of plugins, according to the settings and the checkboxes.
	*/
	TArray<FPluginItemPtr> FilteredItemsView;

	TSharedPtr<SListView<FPluginItemPtr>> PluginListView;
	TSharedPtr<SVerticalBox> TargetsBox;
	TArray<FPolicyPtr> PolicyOptions;
	TArray<FGenerationPolicyPtr> GenerationPolicyOptions;

	TSharedPtr<IPlugin> SelectedPlugin;
	TArray<FTargetPtr> EditedTargets;

	TArray<FString> TargetsOnDisk;

	FString FilterString;
	bool bShowEnginePlugins = false;
	bool bOnlyContentPlugins = true;
	bool bOnlyMissingTargets = false;
	bool bFilterBySettings = false;
	bool bDirty = false;
	bool bIgnoreSelectionChange = false;

	bool bOnlyGameFeaturePlugins = false;
};
