// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULEDebugPanel.h"
#include "JOULECore/Public/Viz/JouleVizCapture.h"
#include "JOULECore/Public/Core/JouleConfig.h"
#include "JOULECore/Internal/Core/Mesh.h"
#include "JOULECore/Internal/Core/JOULE.h"
#include "IStructureDetailsView.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/AppStyle.h"
#include "SWebBrowser.h"
#include "WebBrowserModule.h"
#include "IWebBrowserWindow.h"
#include "UObject/StructOnScope.h"
#include "JOULECore/Public/Optimizer.h"
#include "IDesktopPlatform.h"
#include "Async/Async.h"

#define LOCTEXT_NAMESPACE "JOULEEditor"

void SJOULEDebugPanel::Construct(const FArguments&)
{
	FPropertyEditorModule& PropEd = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	FDetailsViewArgs DetailsArgs;
	DetailsArgs.bAllowSearch = true;
	DetailsArgs.bHideSelectionTip = true;
	FStructureDetailsViewArgs StructArgs;

	ConfigStruct = MakeShared<FStructOnScope>(FJOULEConfig::StaticStruct(), reinterpret_cast<uint8*>(&FJOULEConfig::Default));
	ConfigView = PropEd.CreateStructureDetailView(DetailsArgs, StructArgs, ConfigStruct, LOCTEXT("ConfigHeader", "JOULE Config"));

	CaptureCombo = SNew(SComboBox<TSharedPtr<JOULE::FJouleVizCapture>>)
		.OptionsSource(&Items)
		.OnGenerateWidget(this, &SJOULEDebugPanel::MakeCaptureComboRow)
		.OnSelectionChanged(this, &SJOULEDebugPanel::OnCaptureSelected)
		[
			SNew(STextBlock).Text_Lambda([this]() { return FText::FromString(SelectedLabel); })
		];

	TSharedRef<SWidget> SettingsDrawer = SNew(SScrollBox)
		+ SScrollBox::Slot()
		[ ConfigView->GetWidget().ToSharedRef() ];

	TSharedRef<SWidgetSwitcher> DrawerBody = SNew(SWidgetSwitcher)
		.WidgetIndex_Lambda([this]() { return ActiveDrawer == EJoulePanelDrawer::Settings ? 1 : 0; })
		+ SWidgetSwitcher::Slot()[ SettingsDrawer ];

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
			.Padding(FMargin(8, 4))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
				[ SNew(STextBlock).Text(LOCTEXT("Brand", "JOULE")) ]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Fill).Padding(0, 0, 8, 0)
				[ SNew(SSeparator).Orientation(Orient_Vertical) ]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[ CaptureCombo.ToSharedRef() ]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 0, 0)
				[
					SNew(SButton)
					.Text(LOCTEXT("Play", "Play"))
					.ToolTipText(LOCTEXT("PlayTip", "Recompute this capture under the current global settings (always records a new live capture)"))
					.IsEnabled_Lambda([this]() { return SelectedCapture.IsValid() && SelectedCapture->SourceMesh.Vertices.Num() > 0; })
					.OnClicked(this, &SJOULEDebugPanel::OnPlayClicked)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 0, 0)
				[ SNew(SButton).Text(LOCTEXT("Reload", "Reload")).OnClicked(this, &SJOULEDebugPanel::OnReloadClicked) ]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 0, 0)
				[ SNew(SButton).Text(LOCTEXT("Clear", "Clear")).OnClicked(this, &SJOULEDebugPanel::OnClearClicked) ]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Fill).Padding(8, 0, 4, 0)
				[ SNew(SSeparator).Orientation(Orient_Vertical) ]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2, 0)
				[ MakeDrawerToggle(EJoulePanelDrawer::Build, LOCTEXT("BuildTab", "Build")) ]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2, 0)
				[ MakeDrawerToggle(EJoulePanelDrawer::Settings, LOCTEXT("SettingsTab", "Settings")) ]
			]
		]

		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			SNew(SOverlay)

			+ SOverlay::Slot()
			[
				SAssignNew(BrowserContainer, SBox)
				[
					SNew(STextBlock).Text(LOCTEXT("NoCapture", "Select a capture to view its recording."))
				]
			]

			+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Fill)
			[
				SNew(SBox)
				.WidthOverride(320.0f)
				.Visibility_Lambda([this]()
				{
					return ActiveDrawer == EJoulePanelDrawer::None ? EVisibility::Collapsed : EVisibility::Visible;
				})
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
					.Padding(10)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
							[
								SNew(STextBlock).Text_Lambda([this]()
								{
									return ActiveDrawer == EJoulePanelDrawer::Settings
										? LOCTEXT("SettingsTab", "Settings") : LOCTEXT("BuildTab", "Build");
								})
							]
							+ SHorizontalBox::Slot().AutoWidth()
							[
								SNew(SButton).Text(LOCTEXT("CloseDrawer", "X"))
								.OnClicked_Lambda([this]() { ActiveDrawer = EJoulePanelDrawer::None; return FReply::Handled(); })
							]
						]
						+ SVerticalBox::Slot().FillHeight(1.0f)
						[ DrawerBody ]
					]
				]
			]
		]
	];

	HistoryHandle = JOULE::FJouleVizHistory::Get().OnChanged.AddLambda([this]() { RefreshCaptures(/*bSwitchToNewest*/ true); });
	RefreshCaptures(/*bSwitchToNewest*/ false);
}

SJOULEDebugPanel::~SJOULEDebugPanel()
{
	JOULE::FJouleVizHistory::Get().OnChanged.Remove(HistoryHandle);
	Server.Reset();
}

void SJOULEDebugPanel::RefreshCaptures(bool bSwitchToNewest)
{
	Items = JOULE::FJouleVizHistory::Get().GetCaptures();
	if (CaptureCombo.IsValid())
	{
		CaptureCombo->RefreshOptions();
	}

	TSharedPtr<JOULE::FJouleVizCapture> Newest = Items.Num() > 0 ? Items.Last() : nullptr;
	if (bSwitchToNewest && Newest.IsValid() && Newest != SelectedCapture && CaptureCombo.IsValid())
	{
		CaptureCombo->SetSelectedItem(Newest);
		return;
	}

	if (SelectedCapture.IsValid() && !Items.Contains(SelectedCapture))
	{
		SelectedCapture.Reset();
		SelectedLabel = MakeCaptureLabel(nullptr);
	}
}

FString SJOULEDebugPanel::MakeCaptureLabel(const TSharedPtr<JOULE::FJouleVizCapture>& Item) const
{
	if (!Item.IsValid())
	{
		return TEXT("Select a capture...");
	}

	int32 NumEvents;
	{
		FScopeLock Lock(&Item->LogCs);
		NumEvents = (int32)Item->Log.size();
	}

	return FString::Printf(TEXT("%s   [%d events]   %s"),
		*Item->Label, NumEvents, *Item->Timestamp.ToString());
}

TSharedRef<SWidget> SJOULEDebugPanel::MakeCaptureComboRow(TSharedPtr<JOULE::FJouleVizCapture> Item)
{
	return SNew(STextBlock).Text(FText::FromString(MakeCaptureLabel(Item)));
}

TSharedRef<SWidget> SJOULEDebugPanel::MakeDrawerToggle(EJoulePanelDrawer Which, FText Label)
{
	return SNew(SButton)
		.Text(Label)
		.OnClicked_Lambda([this, Which]()
		{
			ActiveDrawer = (ActiveDrawer == Which) ? EJoulePanelDrawer::None : Which;
			return FReply::Handled();
		});
}

void SJOULEDebugPanel::OnCaptureSelected(TSharedPtr<JOULE::FJouleVizCapture> Item, ESelectInfo::Type)
{
	SelectedCapture = Item;
	SelectedLabel = MakeCaptureLabel(Item);

	if (!Item.IsValid() || !BrowserContainer.IsValid())
	{
		return;
	}

	Server = MakeUnique<FJouleVizServer>(Item);
	if (!Server->IsValid())
	{
		JOULE_LOG(Display, Panel, "Capture server failed to start; viewer not opened");
		BrowserContainer->SetContent(
			SNew(STextBlock).Text(LOCTEXT("ServerFailed", "Failed to start the capture server (see log).")));
		return;
	}

	const FString Url = Server->GetUrl();
	JOULE_LOG(Display, Panel, "Opening capture viewer at %hs", TCHAR_TO_UTF8(*Url));

	IWebBrowserModule& WebBrowserModule = IWebBrowserModule::Get();
	if (!IWebBrowserModule::IsAvailable() || !WebBrowserModule.IsWebModuleAvailable())
	{
		JOULE_LOG(Display, Panel, "Web browser module unavailable; cannot open viewer");
		BrowserContainer->SetContent(
			SNew(STextBlock).Text(LOCTEXT("NoWebModule", "Web browser module is unavailable.")));
		return;
	}

	TSharedPtr<IWebBrowserWindow> BrowserWindow =
		WebBrowserModule.GetSingleton()->CreateBrowserWindow(FCreateBrowserWindowSettings());

	TSharedRef<SWebBrowser> Viewer = SNew(SWebBrowser, BrowserWindow)
		.ShowControls(false)
		.ShowErrorMessage(false)
		.SupportsTransparency(false)
		.ShowInitialThrobber(false)
		.OnLoadCompleted(FSimpleDelegate::CreateLambda([Url]() { JOULE_LOG(Display, Panel, "Viewer loaded: %hs", TCHAR_TO_UTF8(*Url)); }))
		.OnLoadError(FSimpleDelegate::CreateLambda([Url]() { JOULE_LOG(Display, Panel, "Viewer load ERROR: %hs", TCHAR_TO_UTF8(*Url)); }));

	BrowserContainer->SetContent(Viewer);
	Viewer->LoadURL(Url);
}

FReply SJOULEDebugPanel::OnClearClicked()
{
	SelectedCapture.Reset();
	SelectedLabel = MakeCaptureLabel(nullptr);
	Server.Reset();

	if (BrowserContainer.IsValid())
	{
		BrowserContainer->SetContent(
			SNew(STextBlock).Text(LOCTEXT("NoCapture", "Select a capture to view its recording.")));
	}

	JOULE::FJouleVizHistory::Get().Clear();

	return FReply::Handled();
}

FReply SJOULEDebugPanel::OnReloadClicked()
{
	if (SelectedCapture.IsValid())
	{
		OnCaptureSelected(SelectedCapture, ESelectInfo::Direct);
	}

	return FReply::Handled();
}

FReply SJOULEDebugPanel::OnPlayClicked()
{
	if (!SelectedCapture.IsValid() || SelectedCapture->SourceMesh.Vertices.Num() == 0)
	{
		return FReply::Handled();
	}

	TSharedPtr<JOULE::FJouleVizCapture> Source = SelectedCapture;
	FJOULEConfig Config = FJOULEConfig::Default;
	Config.Run.bRecordViz = true;

	Async(EAsyncExecution::Thread, [Source, Config]()
	{
		(void)JOULE::JOULEOptimize(Source->SourceMesh, Config);
	});

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
