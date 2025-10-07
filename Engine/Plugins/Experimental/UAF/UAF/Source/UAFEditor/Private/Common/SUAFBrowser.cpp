// Copyright Epic Games, Inc. All Rights Reserved.

#include "SUAFBrowser.h"

#include "AnimNextRigVMAsset.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "Assets/TaggedAssetBrowserConfiguration.h"
#include "Common/UAFBrowserTabSummoner.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "IWorkspaceEditor.h"
#include "IWorkspaceEditorModule.h"
#include "Sound/SoundWave.h"
#include "Settings/UAFEditorProjectSettings.h"
#include "Settings/UAFEditorUserSettings.h"
#include "StatusBarSubsystem.h"
#include "UncookedOnlyUtils.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/STaggedAssetBrowser.h"

#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"

#define LOCTEXT_NAMESPACE "SUAFBrowser"

namespace UE::UAF::Editor
{

void SUAFBrowser::Construct(const FArguments& InArgs, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp, ETabState::Type InTabState)
{
	WeakHostingApp = InHostingApp;
	TabState = InTabState;

	// Note: The layout & implementation of this widget may change drastically in future revisions.
	// Please consider widget implementation details as placeholder for now.

	// @TODO: Configure filter / content browser, will require updating content browser to add new extension points for UAF Browser view
	FContentBrowserModule& ContentBrowserModule = FModuleManager::Get().LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));

	bool bIsOrientedHorizontally = TabState != ETabState::SidebarTab;

	EOrientation Orientation = bIsOrientedHorizontally ? EOrientation::Orient_Horizontal : EOrientation::Orient_Vertical;

	TWeakPtr<SWidget> ThisWeak = AsShared();
	auto CreateToggleSwapHotkeyButton = [ThisWeak]() -> TSharedRef<SWidget>
	{
		if (TSharedPtr<SUAFBrowser> ThisPinned = StaticCastSharedPtr<SUAFBrowser>(ThisWeak.Pin()))
		{	
			if (ThisPinned->TabState == ETabState::SidebarTab || ThisPinned->TabState == ETabState::StatusbarTab)
			{
				auto GetSwapBrowserIcon = []() -> const FSlateBrush*
				{
					if (UUAFEditorUserSettings* UAFEditorUserSettings = GetMutableDefault<UUAFEditorUserSettings>())
					{
						return FAppStyle::Get().GetBrush(UAFEditorUserSettings->bSummonUAFBrowserHotkeyOpensSidebar
							? "EditorViewport.Right"
							: "EditorViewport.Bottom");
					}

					return nullptr;
				};

				return
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("SwapHotkey_Tooltip", "Swaps UAF Browser Hotkey Between Sidebar & StatusBar."))
					.ContentPadding(FMargin(2.f, 4.0f, 2.0f, 4.0f))
					.OnClicked(ThisPinned.Get(), &SUAFBrowser::SwapHotkeyButtonClicked)
					[
						SNew(SImage)
						.ColorAndOpacity(FSlateColor::UseForeground())
						.Image(TAttribute<const FSlateBrush*>::CreateLambda(GetSwapBrowserIcon))
					];
			}
		}
		return SNullWidget::NullWidget;
	};
	auto CreateDrawerDockButton = [ThisWeak]() -> TSharedRef<SWidget>
	{
		if (TSharedPtr<SUAFBrowser> ThisPinned = StaticCastSharedPtr<SUAFBrowser>(ThisWeak.Pin()))
		{
			if (ThisPinned->TabState == ETabState::SidebarTab || ThisPinned->TabState == ETabState::StatusbarTab)
			{
				return
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("DockInLayout_Tooltip", "Docks UAF Browser in Tab."))
					.ContentPadding(FMargin(2.f, 4.0f, 2.0f, 4.0f))
					.OnClicked(ThisPinned.Get(), &SUAFBrowser::DockDrawerButtonClicked)
					[
						SNew(SImage)
						.ColorAndOpacity(FSlateColor::UseForeground())
						.Image(FAppStyle::Get().GetBrush("Icons.Layout"))
					];
			}
		}
		return SNullWidget::NullWidget;
	};
	auto ExtendAssetPickerTopBar = [ThisWeak, CreateToggleSwapHotkeyButton, CreateDrawerDockButton](TSharedRef<SHorizontalBox> InAssetPickerTopBar)
	{
		if (TSharedPtr<SUAFBrowser> ThisPinned = StaticCastSharedPtr<SUAFBrowser>(ThisWeak.Pin()))
		{
			if (ThisPinned->TabState == ETabState::SidebarTab || ThisPinned->TabState == ETabState::StatusbarTab)
			{
				// Note: Value from `FAssetPickerConfig::OnExtendAssetPickerTopBar`. 
				// We could make it expose those indicies, but given expected usage that feels over-engineered for now.
				const int ShowDeveloperContentIndex = 2;

				InAssetPickerTopBar->InsertSlot(ShowDeveloperContentIndex + 1)
				.AutoWidth()
				[
					CreateDrawerDockButton()
				];

				InAssetPickerTopBar->InsertSlot(ShowDeveloperContentIndex + 2)
				.AutoWidth()
				[
					CreateToggleSwapHotkeyButton()
				];
			}
		}
	};

	auto CustomizeAssetPicker = [&](FAssetPickerConfig& Config)
	{
		Config.OnExtendAssetPickerTopBar.BindLambda(ExtendAssetPickerTopBar);
		Config.InitialAssetViewType = EAssetViewType::Column;
		Config.bAddFilterUI = true;
		//Config.bShowPathInColumnView = true;
		//Config.bSortByPathInColumnView = true;
		Config.bAllowDragging = true;

		Config.OnGetAssetContextMenu.Unbind();
		Config.OnAssetSelected.Unbind();
		Config.OnAssetsActivated.Unbind();
		Config.OnGetCustomAssetToolTip.Unbind();
	};
		
	STaggedAssetBrowser::FInterfaceOverrideProfiles OverrideProfiles;
	OverrideProfiles.AssetViewOptionsProfileName = FName("TaggedAssetBrowser");
	OverrideProfiles.DefaultFilterMenuExpansion = EAssetTypeCategories::Animation;
	OverrideProfiles.FilterBarSaveName = FName("TaggedAssetBrowser.UAFBrowser");

	FDefaultDetailsTabConfiguration DefaultDetailsTabConfiguration;
	DefaultDetailsTabConfiguration.bUseDefaultDetailsTab = false;

	auto GetAssetPreviewWidget = [&]()
	{
		return SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.FillHeight(1.0f)
			[
				SNew(STextBlock)
				.Justification(ETextJustify::Center)
				.AutoWrapText(true)
				.Text(LOCTEXT("TempAssetPreviewText", "Asset Preview Here"))
			];
	};
	auto GetAssetBrowser = [&]() -> TSharedRef<SWidget>
	{
		FSoftObjectPath CategoryConfigurationPath = GetDefault<UUAFEditorProjectSettings>()->UAFBrowserCategoryConfiguration;
		UObject* CategoryConfigurationObject = CategoryConfigurationPath.TryLoad();
		if (UTaggedAssetBrowserConfiguration* CategoryConfiguration = Cast<UTaggedAssetBrowserConfiguration>(CategoryConfigurationObject))
		{
			// We intentionally do not restrict AvailableClasses as this will filter types we may not know about from beind displayed
			// Ex: Even in contexts such as filtering by tag
			return SNew(STaggedAssetBrowser, *CategoryConfiguration)
				.AvailableClasses({})
				.DefaultDetailsTabConfiguration(DefaultDetailsTabConfiguration)
				.InterfaceOverrideProfiles(OverrideProfiles)
				.OnOverrideAssetPickerConfig(STaggedAssetBrowser::FOnOverrideAssetPickerConfig::CreateLambda(CustomizeAssetPicker));
		}

		return SNullWidget::NullWidget;
	};
	auto GetMainBrowserContents = [&]()
	{
		return SNew(SSplitter)
			.Orientation(Orientation)
			+SSplitter::Slot()
			.Value(bIsOrientedHorizontally ? 0.85f : 0.15f)
			[
				bIsOrientedHorizontally
					? GetAssetBrowser()
					: GetAssetPreviewWidget()
			]
			+SSplitter::Slot()
			.Value(bIsOrientedHorizontally ? 0.15f : 0.85f)
			[
				bIsOrientedHorizontally
					? GetAssetPreviewWidget()
					: GetAssetBrowser()
			];
	};
	
	FMargin DrawerPadding = TabState == ETabState::SidebarTab || TabState == ETabState::StatusbarTab
		? 4.0f
		: 0.0f;

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(DrawerPadding)
		[
			SNew(SOverlay)
			+SOverlay::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.Padding(DrawerPadding)
			[
				GetMainBrowserContents()
			]
		]
	];
}

FReply SUAFBrowser::SwapHotkeyButtonClicked()
{
	if (TSharedPtr<UE::Workspace::IWorkspaceEditor> HostingApp = WeakHostingApp.Pin())
	{
		GEditor->GetEditorSubsystem<UStatusBarSubsystem>()->ForceDismissDrawer();
		HostingApp->GetTabManager()->TryDismissSidebarTab(FUAFBrowserTabSummoner::SidebarTabID);

		if (UUAFEditorUserSettings* UAFEditorUserSettings = GetMutableDefault<UUAFEditorUserSettings>())
		{
			UAFEditorUserSettings->bSummonUAFBrowserHotkeyOpensSidebar = !UAFEditorUserSettings->bSummonUAFBrowserHotkeyOpensSidebar;
		}
	}
	return FReply::Handled();
}

FReply SUAFBrowser::DockDrawerButtonClicked()
{
	if (TSharedPtr<UE::Workspace::IWorkspaceEditor> HostingApp = WeakHostingApp.Pin())
	{
		GEditor->GetEditorSubsystem<UStatusBarSubsystem>()->ForceDismissDrawer();
		HostingApp->GetTabManager()->TryDismissSidebarTab(FUAFBrowserTabSummoner::SidebarTabID);

		if (TSharedPtr<SDockTab> ExistingTab = HostingApp->GetTabManager()->TryInvokeTab(FUAFBrowserTabSummoner::DockedTabID))
		{
			ExistingTab->ActivateInParent(ETabActivationCause::SetDirectly);
		}
	}
	return FReply::Handled();
}

} // namespace UE::UAF::Editor

#undef LOCTEXT_NAMESPACE

