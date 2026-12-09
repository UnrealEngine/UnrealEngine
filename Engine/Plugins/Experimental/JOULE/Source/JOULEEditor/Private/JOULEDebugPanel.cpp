// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULEDebugPanel.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorModule.h"
#include "JOULE/Viz/JouleVizServer.h"
#include "JOULEVizModule.h"
#include "JOULE/Viz/JouleVizCapture.h"
#include "JOULE/Viz/JouleVizHistory.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "HAL/Platform.h"
#include "IStructureDetailsView.h"
#include "Internationalization/Text.h"
#include "Misc/ScopeLock.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/AppStyle.h"
#include "SWebBrowser.h"
#include "WebBrowserModule.h"
#include "IWebBrowserWindow.h"
#include "UObject/StructOnScope.h"
#include "JOULE/Optimizer.h"
#include "IDesktopPlatform.h"
#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/IConsoleManager.h"

#define LOCTEXT_NAMESPACE "JOULEEditor"

static constexpr const TCHAR* GConfigDialogDir = TEXT("JOULE/Input");
static constexpr const TCHAR* GConfigFileFilter = TEXT("JOULE config (*.cfg)|*.cfg");
static constexpr const TCHAR* GRebuildMeshPartitionsCommand = TEXT("MeshPartition.RebuildAllSections");

static JOULE::FJouleVizHistory& History()
{
	return FJOULEVizModule::Get().History();
}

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

	TSharedRef<SWidget> SettingsDrawer = SNew(SVerticalBox)

		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[ SNew(SButton).Text(LOCTEXT("LoadConfig", "Load config...")).OnClicked(this, &SJOULEDebugPanel::OnLoadConfigClicked) ]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[ SNew(SButton).Text(LOCTEXT("SaveConfig", "Save config...")).OnClicked(this, &SJOULEDebugPanel::OnSaveConfigClicked) ]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("RebuildMeshPartitions", "Rebuild mesh partitions"))
				.ToolTipText(LOCTEXT("RebuildMeshPartitionsTip", "Rebuild every mesh partition in the editor world under the current settings"))
				.IsEnabled(this, &SJOULEDebugPanel::CanRebuildMeshPartitions)
				.OnClicked(this, &SJOULEDebugPanel::OnRebuildMeshPartitionsClicked)
			]
		]

		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()
			[ ConfigView->GetWidget().ToSharedRef() ]
		];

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
					.IsEnabled_Lambda([this]()
					{
						return !FJOULEEditorModule::Get().IsRunInFlight() && SelectedCapture.IsValid()
							&& SelectedCapture->SourceMesh.Vertices.Num() > 0;
					})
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
						[ SettingsDrawer ]
					]
				]
			]
		]
	];

	HistoryHandle = History().OnChanged.AddLambda([this]() { RefreshCaptures(/*bSwitchToNewest*/ true); });
	RefreshCaptures(/*bSwitchToNewest*/ false);
}

// The panel holds no run handle: closing the tab neither waits nor orphans a run the module owns
SJOULEDebugPanel::~SJOULEDebugPanel()
{
	History().OnChanged.Remove(HistoryHandle);
	Server.Reset();
}

void SJOULEDebugPanel::RefreshCaptures(bool bSwitchToNewest)
{
	Items = History().GetCaptures();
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

	Server = MakeUnique<JOULE::FJouleVizServer>(Item);
	if (!Server->IsValid())
	{
		JOULE_LOG(Display, Panel, "Capture server failed to start; viewer not opened");
		BrowserContainer->SetContent(
			SNew(STextBlock).Text(LOCTEXT("ServerFailed", "Failed to start the capture server (see log).")));
		return;
	}

	const FString Url = Server->GetUrl();
	JOULE_LOG(Display, Panel, "Opening capture viewer at %ls", *Url);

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
	if (!BrowserWindow.IsValid())
	{
		JOULE_LOG(Display, Panel, "Could not create a browser window; cannot open viewer");
		BrowserContainer->SetContent(
			SNew(STextBlock).Text(LOCTEXT("NoBrowserWindow", "Could not create a web browser window.")));
		return;
	}

	TSharedRef<SWebBrowser> Viewer = SNew(SWebBrowser, BrowserWindow)
		.ShowControls(false)
		.ShowErrorMessage(false)
		.SupportsTransparency(false)
		.ShowInitialThrobber(false)
		.OnLoadCompleted(FSimpleDelegate::CreateLambda([Url]() { JOULE_LOG(Display, Panel, "Viewer loaded: %ls", *Url); }))
		.OnLoadError(FSimpleDelegate::CreateLambda([Url]() { JOULE_LOG(Display, Panel, "Viewer load ERROR: %ls", *Url); }));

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

	History().Clear();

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
	FJOULEEditorModule& Module = FJOULEEditorModule::Get();
	if (Module.IsRunInFlight() || !SelectedCapture.IsValid() || SelectedCapture->SourceMesh.Vertices.Num() == 0)
	{
		return FReply::Handled();
	}

	// The capture goes into the history first, so the picker switches to it and the server streams it while the solve fills it
	FJOULEConfig Config = FJOULEConfig::Default;
	Config.Run.bRecordViz = true;
	TSharedRef<JOULE::FJouleVizCapture> Capture = MakeShared<JOULE::FJouleVizCapture>();
	Capture->Label = FString::Printf(TEXT("JOULE res=%d cuts=%d"), Config.Run.Res, Config.Run.MaxCuts);
	Capture->SourceMesh = SelectedCapture->SourceMesh;
	History().Add(Capture);

	TSharedRef<JOULE::FJOULECancel> Cancel = MakeShared<JOULE::FJOULECancel>();
	Module.StartRun(Capture->SourceMesh, Config, Capture, Cancel, SharedThis(this));

	return FReply::Handled();
}

void SJOULEDebugPanel::OnRunFinished()
{
	SelectedLabel = MakeCaptureLabel(SelectedCapture);
	if (CaptureCombo.IsValid())
	{
		CaptureCombo->RefreshOptions();
	}
}

FReply SJOULEDebugPanel::OnLoadConfigClicked()
{
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	if (!DesktopPlatform)
	{
		return FReply::Handled();
	}

	TArray<FString> OutFiles;
	const bool bPicked = DesktopPlatform->OpenFileDialog(
		FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
		LOCTEXT("LoadConfigTitle", "Load JOULE config").ToString(),
		GetConfigDialogDefaultPath(),
		FString(),
		GConfigFileFilter,
		EFileDialogFlags::None,
		OutFiles);

	if (!bPicked || OutFiles.Num() == 0)
	{
		return FReply::Handled();
	}

	const FString& Path = OutFiles[0];
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		JOULE_LOG(Warning, Panel, "Load config FAILED: could not read %ls", *Path);
		return FReply::Handled();
	}

	const bool bAllApplied = JOULE::ConfigFromText(Text, FJOULEConfig::Default);
	if (ConfigView.IsValid())
	{
		ConfigView->SetStructureData(ConfigStruct);
	}

	if (!bAllApplied)
	{
		JOULE_LOG(Warning, Panel, "Load config: some knobs did not apply from %ls (see log)", *Path);
		return FReply::Handled();
	}

	JOULE_LOG(Display, Panel, "Loaded config <- %ls", *Path);

	return FReply::Handled();
}

FReply SJOULEDebugPanel::OnRebuildMeshPartitionsClicked()
{
	IConsoleObject* Object = IConsoleManager::Get().FindConsoleObject(GRebuildMeshPartitionsCommand);
	if (IConsoleCommand* Command = Object != nullptr ? Object->AsCommand() : nullptr)
	{
		Command->Execute({}, nullptr, *GLog);
	}

	return FReply::Handled();
}

bool SJOULEDebugPanel::CanRebuildMeshPartitions() const
{
	IConsoleObject* Object = IConsoleManager::Get().FindConsoleObject(GRebuildMeshPartitionsCommand);

	return Object != nullptr && Object->AsCommand() != nullptr;
}

FReply SJOULEDebugPanel::OnSaveConfigClicked()
{
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	if (!DesktopPlatform)
	{
		return FReply::Handled();
	}

	TArray<FString> OutFiles;
	const bool bPicked = DesktopPlatform->SaveFileDialog(
		FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
		LOCTEXT("SaveConfigTitle", "Save JOULE config").ToString(),
		GetConfigDialogDefaultPath(),
		FString(),
		GConfigFileFilter,
		EFileDialogFlags::None,
		OutFiles);

	if (!bPicked || OutFiles.Num() == 0)
	{
		return FReply::Handled();
	}

	const FString& Path = OutFiles[0];
	const FString Text = JOULE::ConfigToText(FJOULEConfig::Default);
	if (!FFileHelper::SaveStringToFile(Text, *Path))
	{
		JOULE_LOG(Warning, Panel, "Save config FAILED: could not write %ls", *Path);
		return FReply::Handled();
	}

	JOULE_LOG(Display, Panel, "Saved config -> %ls", *Path);

	return FReply::Handled();
}

FString SJOULEDebugPanel::GetConfigDialogDefaultPath() const
{
	const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), GConfigDialogDir);

	return FPaths::DirectoryExists(Dir) ? Dir : FString();
}

#undef LOCTEXT_NAMESPACE
