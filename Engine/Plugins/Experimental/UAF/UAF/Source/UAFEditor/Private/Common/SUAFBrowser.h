// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ContentBrowserDelegates.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Workspace
{
	class IWorkspaceEditor;
}	// end namespace UE::Workspace

namespace UE::UAF::Editor
{
	class IUAFAssetPreview;
};

struct FAssetPickerConfig;
class SHorizontalBox;

namespace UE::UAF::Editor
{

/** 
 * Experimental. Widget for searching for UAF related assets
 * 
 * Note: The implementation of this widget may change in the future as we move to use an in-progress capability of the content
 * browser to preview assets.
 */
class SUAFBrowser : public SCompoundWidget
{

public:

	SLATE_BEGIN_ARGS(SUAFBrowser)
	{}

	SLATE_END_ARGS()

public:

	virtual ~SUAFBrowser() override;

	void Construct(const FArguments& InArgs, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp, ETabState::Type InTabState);

private:

	/** Builds the top level of the UAF Browser, including preview splitter. Contents need to be ordered dynamically based on orientation. */
	TSharedRef<SWidget> Construct_GetMainBrowserContents();

	/** Builds the tagged asset browser part of the UAF browser. IE: Asset picker */
	TSharedRef<SWidget> Construct_GetTaggedAssetBrowser();

	/** Builds the tagged asset preview part of the UAF browser. Ex: Viewport. In the future this may get replaced by a native content browser API. */
	TSharedRef<SWidget> Construct_GetAssetPreviewWidget();

	/** Builds fallack when preview not supported by type in UAF browser Preview. */
	TSharedRef<SWidget> Construct_GetAssetPreviewNotSupportedWidget();

private:

	/** Callback to override asset picker configs for our tagged asset browser */
	void OnOverrideAssetPickerConfig(FAssetPickerConfig& Config);

	/** Callback to customize top bar of our asset browser. To add layout control buttons. */
	void OnExtendAssetPickerTopBar(TSharedRef<SHorizontalBox> InAssetPickerTopBar);

	/** Builds button for docking the UAF Browser. This just unhides the in-layout browser tab. */
	TSharedRef<SWidget> OnExtendAssetPickerTopBar_GetDrawerDockButton();

	/** Builds button for swapping hotkey behavior (sidebar to statusbar). */
	TSharedRef<SWidget> OnExtendAssetPickerTopBar_GetToggleSwapHotkeyButton();

	/** Callback for when swap hotkey is pressed. Changes hotkey behavior in project settings & hides all drawers. */
	FReply OnSwapHotkeyButtonClicked();

	/** Callback for when dock to drawer button is pressed. Hides all drawers and invokes docked browser tab. */
	FReply OnDockDrawerButtonClicked();

private:

	/** Callback for when an asset is selected. */
	void OnAssetSelected(const FAssetData& InAssetData);

	/** Callback for when assets are dragged */
	void OnAssetsDragged(const TArray<FAssetData>& InAssetData);

	/** Callback to sync settings changes across UAF Browser instances */
	void OnExternalColumnVisibilityChanged(const TArray<FString>& HiddenColumnIds);

	/** Callback to write column visibility changes to .ini & UAF settings */
	void OnBrowserColumnVisibilityChanged(const TArray<FString>& HiddenColumnIds);

private:

	/** App Hosting this Browser, to query settings against */
	TWeakPtr<UE::Workspace::IWorkspaceEditor> WeakHostingApp = nullptr;

	/** Current Tab host type, so we can resturucture layout based on how this tab is being hosted (Sidebar / statusbar / etc). */
	ETabState::Type TabState = ETabState::ClosedTab;

	/** 
	 * Experimental. Slot used to swap between different asset preview widgets. 
	 * Note: Long term this functionality will get replaced by the generic IAssetPreviewCustomization API.
	 */
	SVerticalBox::FSlot* AssetPreviewSlot = nullptr;

	/**
	 * Experimental. Widget used to preview an asset. Persisted weakly here so that we can tell it to just
	 * update if swapping betweeen assets of the same type
	 */
	TWeakPtr<IUAFAssetPreview> AssetPreviewWidgetWeak = nullptr;

	/** Delegate write asset browser config .ini  whenever changes occur. */
	FSaveAssetViewSettingsDelegate SaveAssetViewSettingsDelegate;

	/** Delegate fired to refresh asset browser whenever config .ini changes occur. */
	FLoadAssetViewSettingsDelegate LoadAssetViewSettingsDelegate;
};

} // namespace UE::UAF::Editor