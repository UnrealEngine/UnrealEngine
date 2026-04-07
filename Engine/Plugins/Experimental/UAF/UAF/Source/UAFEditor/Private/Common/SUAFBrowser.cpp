// Copyright Epic Games, Inc. All Rights Reserved.

#include "SUAFBrowser.h"

#include "AnimNextRigVMAsset.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "Assets/TaggedAssetBrowserConfiguration.h"
#include "Common/AssetPreview/AnimSequenceAssetPreview.h"
#include "Common/AssetPreview/IUAFAssetPreview.h"
#include "Common/AssetPreview/UAFAssetPreviewFactorySubsystem.h"
#include "Common/UAFBrowserTabSummoner.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "IWorkspaceEditor.h"
#include "IWorkspaceEditorModule.h"
#include "Misc/ConfigCacheIni.h"
#include "SAssetView.h"
#include "Sound/SoundWave.h"
#include "Settings/UAFEditorProjectSettings.h"
#include "Settings/UAFEditorUserSettings.h"
#include "StatusBarSubsystem.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UncookedOnlyUtils.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/STaggedAssetBrowser.h"

#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"

#define LOCTEXT_NAMESPACE "SUAFBrowser"

namespace UE::UAF::Editor
{


SUAFBrowser::~SUAFBrowser()
{
	if (UUAFEditorUserSettings* UAFSettings = GetMutableDefault<UUAFEditorUserSettings>())
	{
		UAFSettings->OnBrowserHiddenColumnsChanged.RemoveAll(this);
	}
}

void SUAFBrowser::Construct(const FArguments& InArgs, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp, ETabState::Type InTabState)
{
	WeakHostingApp = InHostingApp;
	TabState = InTabState;

	if (UUAFEditorUserSettings* UAFSettings = GetMutableDefault<UUAFEditorUserSettings>())
	{
		UAFSettings->OnBrowserHiddenColumnsChanged.AddSP(this, &SUAFBrowser::OnExternalColumnVisibilityChanged);
	}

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
				Construct_GetMainBrowserContents()
			]
		]
	];
}

TSharedRef<SWidget> SUAFBrowser::Construct_GetMainBrowserContents()
{
	bool bIsOrientedHorizontally = TabState != ETabState::SidebarTab;
	EOrientation Orientation = bIsOrientedHorizontally ? EOrientation::Orient_Horizontal : EOrientation::Orient_Vertical;

	return SNew(SSplitter)
		.Orientation(Orientation)
		+SSplitter::Slot()
		.Value(bIsOrientedHorizontally ? 0.85f : 0.15f)
		[
			bIsOrientedHorizontally
				? Construct_GetTaggedAssetBrowser()
				: Construct_GetAssetPreviewWidget()
		]
		+SSplitter::Slot()
		.Value(bIsOrientedHorizontally ? 0.15f : 0.85f)
		[
			bIsOrientedHorizontally
				? Construct_GetAssetPreviewWidget()
				: Construct_GetTaggedAssetBrowser()
		];
}

TSharedRef<SWidget> SUAFBrowser::Construct_GetTaggedAssetBrowser()
{
	// Setup tagged asset browser config
	STaggedAssetBrowser::FInterfaceOverrideProfiles OverrideProfiles;
	OverrideProfiles.AssetViewOptionsProfileName = FName("TaggedAssetBrowser");
	OverrideProfiles.DefaultFilterMenuExpansion = EAssetTypeCategories::Animation;
	OverrideProfiles.FilterBarSaveName = FName("TaggedAssetBrowser.UAFBrowser");

	FDefaultDetailsTabConfiguration DefaultDetailsTabConfiguration;
	DefaultDetailsTabConfiguration.bUseDefaultDetailsTab = false;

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
			.OnOverrideAssetPickerConfig(STaggedAssetBrowser::FOnOverrideAssetPickerConfig::CreateSP(this, &SUAFBrowser::OnOverrideAssetPickerConfig));
	}

	return SNullWidget::NullWidget;
}

TSharedRef<SWidget> SUAFBrowser::Construct_GetAssetPreviewWidget()
{
	// This is typically customized via the exposed AssetPreviewSlot. See: OnAssetSelected.
	return SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		.Expose(AssetPreviewSlot)
		[
			Construct_GetAssetPreviewNotSupportedWidget()
		];
}

TSharedRef<SWidget> SUAFBrowser::Construct_GetAssetPreviewNotSupportedWidget()
{
	return SNew(STextBlock)
		.Justification(ETextJustify::Center)
		.AutoWrapText(true)
		.Text(LOCTEXT("AssetPreviewNotSetup", "Asset Preview Not Setup for Type"));
}

void SUAFBrowser::OnOverrideAssetPickerConfig(FAssetPickerConfig& Config)
{
	static const FString ContentBrowserIniSection = TEXT("ContentBrowser");
	static const FString UAFBrowserConfigName = TEXT("UAFBrowser");

	Config.OnExtendAssetPickerTopBar.BindSP(this, &SUAFBrowser::OnExtendAssetPickerTopBar);
	Config.bAddFilterUI = true;
	Config.bAllowDragging = true;
	Config.bShowPathInColumnView = true;
	Config.SaveSettingsName = UAFBrowserConfigName;

	// Apply user-configurable defaults from UUAFEditorUserSettings.
	if (const UUAFEditorUserSettings* UAFSettings = GetDefault<UUAFEditorUserSettings>())
	{
		// If the user hasn't set any view type, default to column view
		int32 ViewType_Discarded = INDEX_NONE;
		if (!GConfig->GetInt(*ContentBrowserIniSection, *(UAFBrowserConfigName + TEXT(".CurrentViewType")), ViewType_Discarded, GEditorPerProjectIni))
		{
			Config.InitialAssetViewType = EAssetViewType::Column;
		}

		Config.HiddenColumnNames = UAFSettings->UAFBrowserHiddenColumns;
	}

	Config.OnGetAssetContextMenu.Unbind();
	Config.OnAssetsActivated.Unbind();
	Config.OnGetCustomAssetToolTip.Unbind();

	auto OpenAssetCallback = [](const FAssetData& AssetData)
	{
		if (UAssetEditorSubsystem* EditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			EditorSubsystem->OpenEditorForAsset(AssetData.ToSoftObjectPath());
		}
	};
	Config.OnAssetDoubleClicked.BindLambda(OpenAssetCallback);

	Config.OnAssetSelected.BindSP(this, &SUAFBrowser::OnAssetSelected);
	Config.OnAssetsDragged.BindSP(this, &SUAFBrowser::OnAssetsDragged);
	Config.OnColumnVisibilityChanged.BindSP(this, &SUAFBrowser::OnBrowserColumnVisibilityChanged);
	Config.SaveAssetViewSettingsDelegates.Add(&SaveAssetViewSettingsDelegate);
	Config.LoadAssetViewSettingsDelegates.Add(&LoadAssetViewSettingsDelegate);
}

void SUAFBrowser::OnExtendAssetPickerTopBar(TSharedRef<SHorizontalBox> InAssetPickerTopBar)
{
	if (TabState == ETabState::SidebarTab || TabState == ETabState::StatusbarTab)
	{
		// Note: Value from `FAssetPickerConfig::OnExtendAssetPickerTopBar`. 
		// We could make it expose those indicies, but given expected usage that feels over-engineered for now.

		const int ShowDeveloperContentIndex = 2;

		InAssetPickerTopBar->InsertSlot(ShowDeveloperContentIndex + 1)
		.AutoWidth()
		[
			OnExtendAssetPickerTopBar_GetDrawerDockButton()
		];

		InAssetPickerTopBar->InsertSlot(ShowDeveloperContentIndex + 2)
		.AutoWidth()
		[
			OnExtendAssetPickerTopBar_GetToggleSwapHotkeyButton()
		];
	}
}

TSharedRef<SWidget> SUAFBrowser::OnExtendAssetPickerTopBar_GetDrawerDockButton()
{
	if (TabState == ETabState::SidebarTab || TabState == ETabState::StatusbarTab)
	{
		return
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("DockInLayout_Tooltip", "Docks UAF Browser in Tab."))
			.ContentPadding(FMargin(2.f, 4.0f, 2.0f, 4.0f))
			.OnClicked(this, &SUAFBrowser::OnDockDrawerButtonClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(FAppStyle::Get().GetBrush("Icons.Layout"))
			];
	}
	
	return SNullWidget::NullWidget; 
}

TSharedRef<SWidget> SUAFBrowser::OnExtendAssetPickerTopBar_GetToggleSwapHotkeyButton()
{
	if (TabState == ETabState::SidebarTab || TabState == ETabState::StatusbarTab)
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
			.OnClicked(this, &SUAFBrowser::OnSwapHotkeyButtonClicked)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(TAttribute<const FSlateBrush*>::CreateLambda(GetSwapBrowserIcon))
			];
	}

	return SNullWidget::NullWidget;
}

FReply SUAFBrowser::OnSwapHotkeyButtonClicked()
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

FReply SUAFBrowser::OnDockDrawerButtonClicked()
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

void SUAFBrowser::OnAssetSelected(const FAssetData& InAssetData)
{
	if (UClass* AssetClass = InAssetData.GetClass())
	{
		// Handle selection of same types
		if (TSharedPtr<IUAFAssetPreview> AssetPreviewWidget = AssetPreviewWidgetWeak.Pin())
		{
			if (AssetClass == AssetPreviewWidget->GetAssetPreviewType())
			{
				AssetPreviewWidget->OnSameTypeAssetSelectedAsync(InAssetData);
				return;
			}
		}

		// Handle selection of different or unsupported types
		if (TSharedPtr<FUAFAssetPreviewFactory> AssetPreviewFactory = GEditor->GetEditorSubsystem<UUAFAssetPreviewFactorySubsystem>()->GetAssetPreviewFactory(AssetClass))
		{
			TSharedPtr<IUAFAssetPreview> AssetPreview = AssetPreviewFactory->CreateAssetPreviewWidget(WeakHostingApp.Pin(), InAssetData);
			AssetPreviewSlot->AttachWidget(
				AssetPreview.ToSharedRef()
			);
			AssetPreviewSlot->SetHorizontalAlignment(HAlign_Fill);
			AssetPreviewSlot->SetVerticalAlignment(VAlign_Fill);

			// We don't attempt to persist the preview between different asset type clicks. Doing so would save perf if clicking:
			// type -> unsupported preview type -> previous type. But that is an edge case w/ overall low cost.
			AssetPreviewWidgetWeak = AssetPreview;
		}
		else
		{
			AssetPreviewSlot->AttachWidget(
				Construct_GetAssetPreviewNotSupportedWidget()
			);
			AssetPreviewSlot->SetHorizontalAlignment(HAlign_Center);
			AssetPreviewSlot->SetVerticalAlignment(VAlign_Center);

			AssetPreviewWidgetWeak = nullptr;
		}
	}
}

void SUAFBrowser::OnAssetsDragged(const TArray<FAssetData>& InAssetData)
{
	// Dismiss all drawers immediately on drag, our workflow involves sidebar drawers that will cover the details panel
	if (TSharedPtr<UE::Workspace::IWorkspaceEditor> HostingApp = WeakHostingApp.Pin())
	{
		GEditor->GetEditorSubsystem<UStatusBarSubsystem>()->ForceDismissDrawer();
		HostingApp->GetTabManager()->TryDismissSidebarTab(FUAFBrowserTabSummoner::SidebarTabID);
	}
}

void SUAFBrowser::OnBrowserColumnVisibilityChanged(const TArray<FString>& HiddenColumnIds)
{
	if (UUAFEditorUserSettings* UAFSettings = GetMutableDefault<UUAFEditorUserSettings>())
	{
		UAFSettings->UAFBrowserHiddenColumns = HiddenColumnIds;
		UAFSettings->SaveConfig();

		// Write to .ini
		SaveAssetViewSettingsDelegate.ExecuteIfBound();

		UAFSettings->OnBrowserHiddenColumnsChanged.Broadcast(HiddenColumnIds);
	}
}

void SUAFBrowser::OnExternalColumnVisibilityChanged(const TArray<FString>& HiddenColumnIds)
{
	// Read from .ini
	LoadAssetViewSettingsDelegate.ExecuteIfBound();
}

} // namespace UE::UAF::Editor

#undef LOCTEXT_NAMESPACE

