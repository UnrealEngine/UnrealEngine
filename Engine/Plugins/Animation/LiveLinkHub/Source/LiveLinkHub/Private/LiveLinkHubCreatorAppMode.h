// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Clients/LiveLinkHubClientsController.h"
#include "Features/IModularFeatures.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDetailsView.h"
#include "ILiveLinkClient.h"
#include "LiveLinkClientPanelViews.h"
#include "LiveLinkClientPanelToolbar.h"
#include "LiveLinkHub.h"
#include "LiveLinkHubApplicationMode.h"
#include "LiveLinkHubCommands.h"
#include "LiveLinkHubModule.h"
#include "LiveLinkPanelController.h"
#include "LiveLinkTypes.h"
#include "Modules/ModuleManager.h"
#include "Recording/LiveLinkHubRecordingListController.h"
#include "Subjects/LiveLinkHubSubjectController.h"
#include "ToolMenus.h"
#include "ToolMenuSection.h"
#include "UI/Widgets/SLiveLinkHubSettings.h"
#include "UI/Widgets/SLiveLinkRecordingSessionInfo.h"
#include "UI/Widgets/SLiveLinkTimecode.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Text/STextBlock.h"
#include "WorkflowOrientedApp/ApplicationMode.h"
#include "WorkflowOrientedApp/WorkflowTabFactory.h"
#include "WorkflowOrientedApp/WorkflowTabManager.h"


#define LOCTEXT_NAMESPACE "LiveLinkHubCreatorMode"

namespace UE::LiveLinkHub
{
	static const FName LiveLinkStyleName = "LiveLinkStyle";

	static const FName SourcesTabId = "SourcesTabId";
	static const FName SourceDetailsTabId = "SourceDetailsTabId";
	static const FName SubjectsTabId = "SubjectsTabId";
	static const FName PlaybackTabId = "PlaybackTabId";
	static const FName ClientsTabId = "ClientsTabId";
	static const FName ClientDetailsTabId = "ClientDetailsTabId";
}

struct FLiveLinkHubSourcesTabSummoner : public FWorkflowTabFactory
{
public:
	FLiveLinkHubSourcesTabSummoner(TSharedPtr<class FAssetEditorToolkit> InHostingApp, const TSharedPtr<FLiveLinkPanelController>& InPanelController)
		: FWorkflowTabFactory(UE::LiveLinkHub::SourcesTabId, MoveTemp(InHostingApp))
		, WeakPanelController(InPanelController)
	{
		TabLabel = LOCTEXT("SourcesTabLabel", "Sources");
		TabIcon = FSlateIcon(UE::LiveLinkHub::LiveLinkStyleName, TEXT("LiveLinkHub.Subjects.Icon"));

		bIsSingleton = true;
	}

	virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override
	{
		FLiveLinkClient* Client = (FLiveLinkClient*)&IModularFeatures::Get().GetModularFeature<ILiveLinkClient>(ILiveLinkClient::ModularFeatureName);
		FLiveLinkHubModule& LiveLinkHubModule = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub");

		TSharedRef<SWidget> SourcesListView = SNullWidget::NullWidget;
		if (TSharedPtr<FLiveLinkPanelController> PanelController = WeakPanelController.Pin())
		{
			SourcesListView = PanelController->SourcesView->SourcesListView.ToSharedRef();
		}

		TSharedRef<SWidget> CustomToolbarHeader = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 5.f, 0.f, 5.f)
			[
				SNew(SImage)
					.ColorAndOpacity(FSlateColor::UseForeground())
					.Image(FSlateIcon("LiveLinkStyle", "LiveLinkHub.Sources.Icon").GetIcon())
			]
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
			.Padding(FMargin(4.0, 2.0))
			[
				SNew(STextBlock)
					.Font(DEFAULT_FONT("Regular", 14))
					.Text(LOCTEXT("SourcesHeaderText", "Sources"))
			];


		return SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.Padding(FMargin(4.0f, 0.f, 0.f, 0.f))
			.AutoHeight()
			[
				SNew(SLiveLinkClientPanelToolbar, Client)
					.SourceButtonAlignment(HAlign_Right)
					.ParentWindow(LiveLinkHubModule.GetLiveLinkHub()->GetRootWindow())
					.ShowPresetPicker(false)
					.ShowSettings(false)
					.CustomHeader(CustomToolbarHeader)
					.IsEnabled_Lambda([this]()
						{
							const FLiveLinkHubModule& LiveLinkHubModule = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub");
							return !LiveLinkHubModule.GetPlaybackController()->IsInPlayback() && !LiveLinkHubModule.GetRecordingController()->IsRecording();
						})
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			.Padding(FMargin(0.0f, 4.0f, 0.0f, 0.0f))
			[
				SourcesListView
			];
	}

	virtual FText GetTabToolTipText(const FWorkflowTabSpawnInfo& Info) const override
	{
		return LOCTEXT("SourcesTabToolTip", "Displays the list of Live Link sources.");
	}

private:
	/** Panel controller used to fetch the list of sources. */
	TWeakPtr<FLiveLinkPanelController> WeakPanelController;
};


struct FLiveLinkHubSourceDetailsTabSummoner : public FWorkflowTabFactory
{
public:
	FLiveLinkHubSourceDetailsTabSummoner(TSharedPtr<class FAssetEditorToolkit> InHostingApp, const TSharedPtr<FLiveLinkPanelController>& InPanelController)
		: FWorkflowTabFactory(UE::LiveLinkHub::SourceDetailsTabId, MoveTemp(InHostingApp))
		, WeakPanelController(InPanelController)
	{
		TabLabel = LOCTEXT("SourceDetailsTabLabel", "Source Details");
		TabIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details");

		bIsSingleton = true;
	}

	virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override
	{
		TSharedRef<SWidget> SourcesDetails = SNullWidget::NullWidget;
		if (TSharedPtr<FLiveLinkPanelController> PanelController = WeakPanelController.Pin())
		{
			SourcesDetails = PanelController->SourcesDetailsView.ToSharedRef();
		}

		return SourcesDetails;
	}

	virtual FText GetTabToolTipText(const FWorkflowTabSpawnInfo& Info) const override
	{
		return LOCTEXT("SourceDetailisTabToolTip", "Displays details for the selected LiveLink source.");
	}

private:
	TWeakPtr<FLiveLinkPanelController> WeakPanelController;
};

struct FLiveLinkHubSubjectsTabSummoner : public FWorkflowTabFactory
{
public:
	FLiveLinkHubSubjectsTabSummoner(TSharedPtr<class FAssetEditorToolkit> InHostingApp, const TSharedPtr<FLiveLinkPanelController>& InPanelController)
		: FWorkflowTabFactory(UE::LiveLinkHub::SubjectsTabId, MoveTemp(InHostingApp))
		, WeakPanelController(InPanelController)
	{
		TabLabel = LOCTEXT("SubjectsTabLabel", "Subjects");
		TabIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details");

		bIsSingleton = true;
	}

	virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override
	{
		FLiveLinkHubModule& LiveLinkHubModule = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub");
		TSharedRef<SWidget> SubjectsView = SNullWidget::NullWidget;
		if (TSharedPtr<FLiveLinkPanelController> PanelController = WeakPanelController.Pin())
		{
			SubjectsView = PanelController->SubjectsView->SubjectsTreeView.ToSharedRef();
		}

		return SNew(SSplitter)
			.Orientation(EOrientation::Orient_Vertical)
			+ SSplitter::Slot()
			.Value(0.5f)
			[
				SubjectsView
			]
			+
			SSplitter::Slot()
			.Value(0.5f)
			[
				LiveLinkHubModule.GetSubjectController()->MakeSubjectView()
			];
	}

	virtual FText GetTabToolTipText(const FWorkflowTabSpawnInfo& Info) const override
	{
		return LOCTEXT("SubjectsTabToolTip", "View the list of Live Link subjects.");
	}

private:
	/** Panel controller used to get the list of subjects. */
	TWeakPtr<FLiveLinkPanelController> WeakPanelController;
};

struct FLiveLinkHubPlaybackTabSummoner : public FWorkflowTabFactory
{
public:
	FLiveLinkHubPlaybackTabSummoner(TSharedPtr<class FAssetEditorToolkit> InHostingApp)
		: FWorkflowTabFactory(UE::LiveLinkHub::PlaybackTabId, MoveTemp(InHostingApp))
	{
		TabLabel = LOCTEXT("PlaybackTabLabel", "Playback");
		TabIcon = FSlateIcon(UE::LiveLinkHub::LiveLinkStyleName, TEXT("LiveLinkHub.Playback.Icon"));

		bIsSingleton = true;
	}

	virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override
	{
		FLiveLinkHubModule& LiveLinkHubModule = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub");

		return SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				LiveLinkHubModule.GetRecordingListController()->MakeRecordingList()
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				LiveLinkHubModule.GetPlaybackController()->MakePlaybackWidget()
			];
	}

	virtual FText GetTabToolTipText(const FWorkflowTabSpawnInfo& Info) const override
	{
		return LOCTEXT("PlaybackTabToolTip", "Hosts the LiveLink recording playback functionality.");
	}
};

struct FLiveLinkHubClientsTabSummoner : public FWorkflowTabFactory
{
public:
	FLiveLinkHubClientsTabSummoner(TSharedPtr<class FAssetEditorToolkit> InHostingApp)
		: FWorkflowTabFactory(UE::LiveLinkHub::ClientsTabId, MoveTemp(InHostingApp))
	{
		TabLabel = LOCTEXT("ClientsTabLabel", "Clients");
		TabIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details");

		bIsSingleton = true;
	}

	virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override
	{
		FLiveLinkHubModule& LiveLinkHubModule = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub");
		TSharedPtr<FLiveLinkHubClientsController> ClientsController = LiveLinkHubModule.GetLiveLinkHub()->GetClientsController();

		return ClientsController->MakeClientsView();
	}

	virtual FText GetTabToolTipText(const FWorkflowTabSpawnInfo& Info) const override
	{
		return LOCTEXT("ClientsTabToolTip", "Displays the list of connected Unreal Editor instances.");
	}
};

struct FLiveLinkHubClientDetailsTabSummoner : public FWorkflowTabFactory
{
public:
	FLiveLinkHubClientDetailsTabSummoner(TSharedPtr<class FAssetEditorToolkit> InHostingApp)
		: FWorkflowTabFactory(UE::LiveLinkHub::ClientDetailsTabId, MoveTemp(InHostingApp))
	{
		TabLabel = LOCTEXT("ClientDetailsTabLabel", "Client Details");
		TabIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details");

		bIsSingleton = true;
	}

	virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override
	{
		FLiveLinkHubModule& LiveLinkHubModule = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub");
		TSharedPtr<FLiveLinkHubClientsController> ClientsController = LiveLinkHubModule.GetLiveLinkHub()->GetClientsController();

		return ClientsController->MakeClientDetailsView();
	}

	virtual FText GetTabToolTipText(const FWorkflowTabSpawnInfo& Info) const override
	{
		return LOCTEXT("ClientDetailsTabToolTip", "Displays details for the selected client.");
	}
};

/** Default application mode for the hub. Hosts the tabs necessary for viewing Sources, Subjects and clients. */
class FLiveLinkHubCreatorAppMode : public FLiveLinkHubApplicationMode
{
public:
	FLiveLinkHubCreatorAppMode(TSharedPtr<class FWorkflowCentricApplication> App)
		: FLiveLinkHubApplicationMode("CreatorMode", LOCTEXT("CreatorModeLabel", "Creator Mode"), App)
	{

		TabLayout = FTabManager::NewLayout("LiveLinkHubCreatorMode_v1.0");
		const TSharedRef<FTabManager::FArea> MainWindowArea = FTabManager::NewPrimaryArea()->SetOrientation(Orient_Horizontal);

		PanelController = MakeShared<FLiveLinkPanelController>(TAttribute<bool>::CreateRaw(this, &FLiveLinkHubCreatorAppMode::IsSourcePanelReadOnly));
		PanelController->OnSubjectSelectionChanged().AddRaw(this, &FLiveLinkHubCreatorAppMode::OnSubjectSelectionChanged);

		TabLayout->AddArea
		(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Vertical)
			->Split
			(
				FTabManager::NewSplitter()
				->SetSizeCoefficient(1.f)
				->SetOrientation(Orient_Horizontal)
				->Split
				(
					FTabManager::NewSplitter()
					->SetSizeCoefficient(0.25f)
					->SetOrientation(Orient_Vertical)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.5f)
						->SetHideTabWell(true)
						->AddTab(UE::LiveLinkHub::SourcesTabId, ETabState::OpenedTab)
					)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.5f)
						->AddTab(UE::LiveLinkHub::SourceDetailsTabId, ETabState::OpenedTab)
					)
				)
				->Split
				(
					FTabManager::NewSplitter()
					->SetSizeCoefficient(0.25f)
					->SetOrientation(Orient_Vertical)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.5f)
						->AddTab(UE::LiveLinkHub::SubjectsTabId, ETabState::OpenedTab)
						->AddTab(UE::LiveLinkHub::PlaybackTabId, ETabState::OpenedTab)
						->SetForegroundTab(UE::LiveLinkHub::SubjectsTabId)
					)
				)
				->Split
				(
					FTabManager::NewSplitter()
					->SetSizeCoefficient(0.25f)
					->SetOrientation(Orient_Vertical)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.5f)
						->SetHideTabWell(true)
						->AddTab(UE::LiveLinkHub::ClientsTabId, ETabState::OpenedTab)
					)
					->Split
					(
						FTabManager::NewStack()
						->SetSizeCoefficient(0.5f)
						->SetHideTabWell(true)
						->AddTab(UE::LiveLinkHub::ClientDetailsTabId, ETabState::OpenedTab)
					)
				)
			)
		);
		
		ToolbarExtender->AddToolBarExtension("Asset", EExtensionHook::After, App->GetToolkitCommands(), FToolBarExtensionDelegate::CreateRaw(this, &FLiveLinkHubCreatorAppMode::AddRecordingInfoToolbarExtension));

		TabFactories.RegisterFactory(MakeShared<FLiveLinkHubSourcesTabSummoner>(App, PanelController));
		TabFactories.RegisterFactory(MakeShared<FLiveLinkHubSourceDetailsTabSummoner>(App, PanelController));
		TabFactories.RegisterFactory(MakeShared<FLiveLinkHubSubjectsTabSummoner>(App, PanelController));
		TabFactories.RegisterFactory(MakeShared<FLiveLinkHubPlaybackTabSummoner>(App));
		TabFactories.RegisterFactory(MakeShared<FLiveLinkHubClientsTabSummoner>(App));
		TabFactories.RegisterFactory(MakeShared<FLiveLinkHubClientDetailsTabSummoner>(App));
	}

	virtual ~FLiveLinkHubCreatorAppMode()
	{
		if (PanelController)
		{
			PanelController->OnSubjectSelectionChanged().RemoveAll(this);
		}

		PanelController.Reset();
	}

	//~ Begin FLiveLinkHubApplicationMode interface
	virtual FSlateIcon GetModeIcon() const
	{
		return FSlateIcon("LiveLinkStyle", TEXT("LiveLinkHub.Subjects.Icon"));
	}


	virtual TArray<TSharedRef<SWidget>> GetToolbarWidgets_Impl() override
	{
		FLiveLinkHubModule& LiveLinkHubModule = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub");
		return {
			LiveLinkHubModule.GetRecordingController()->MakeRecordToolbarEntry(),
			SNew(SLiveLinkTimecode)
		}; 
	}

	virtual TArray<TSharedRef<SWidget>> GetStatusBarWidgets_Impl() override
	{
		UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(TEXT("LiveLinkHub.ToolBar"));

		FToolMenuSection& SessionConfigSection = Menu->AddSection(TEXT("SessionConfig"), FText::GetEmpty(), FToolMenuInsert(NAME_None, EToolMenuInsertType::First));

		return {
			SNew(SBox)
			.Padding(0, 4.0, 0, 0)
			[
				SNew(STextBlock)
				.Text_Raw(this, &FLiveLinkHubCreatorAppMode::GetLoadedConfigText)
			]
		};
	}

	virtual void RegisterTabFactories(TSharedPtr<FTabManager> InTabManager) override
	{
		if (TSharedPtr<FWorkflowCentricApplication> App = WeakApp.Pin())
		{
			// Pushing the tab factories will register the tab spwaners for the current mode.
			App->PushTabFactories(TabFactories);
		}

		FApplicationMode::RegisterTabFactories(InTabManager);
	}
	//~ End FLiveLinkHubApplicationMode interface

private:
	/** Handles updating the active subject in the subject controller. */
	void OnSubjectSelectionChanged(const FLiveLinkSubjectKey& SubjectKey)
	{
		FLiveLinkHubModule& LiveLinkHubModule = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub");
		LiveLinkHubModule.GetSubjectController()->SetSubject(SubjectKey);
	}

	/** Returns whether the source panel is read only (such as when we're playing back a recording) */
	bool IsSourcePanelReadOnly() const
	{
		FLiveLinkHubModule& LiveLinkHubModule = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub");
		return LiveLinkHubModule.GetPlaybackController()->IsInPlayback() || LiveLinkHubModule.GetRecordingController()->IsRecording();
	}

	/** Returns the name of the active session. */
	FText GetLoadedConfigText() const
	{
		if (TSharedPtr<ILiveLinkHubSessionManager> SessionManager = FModuleManager::Get().GetModuleChecked<FLiveLinkHubModule>("LiveLinkHub").GetLiveLinkHub()->GetSessionManager())
		{
			const FString FileName = FPaths::GetBaseFilename(SessionManager->GetLastConfigPath());
			return FileName.IsEmpty() ? LOCTEXT("UntitledConfig", "Untitled") : FText::FromString(FileName);
		}

		return FText::GetEmpty();
	}

	/** Adds the take and slate widgets to the toolbar.  */
	void AddRecordingInfoToolbarExtension(FToolBarBuilder& Builder)
	{
		Builder.AddWidget(
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0)
			.VAlign(VAlign_Fill)
			[
				SNew(SLiveLinkRecordingSessionInfo)
			], /*TutorialHighlightName*/NAME_None, /*bSearchable*/ false, EHorizontalAlignment::HAlign_Right
		);
	}


protected:
	/** Set of spawnable tabs in the mode */
	FWorkflowAllowedTabSet TabFactories;

	/** Holds the livelink panel controller responsible for creating sources and subjects tabs. */
	TSharedPtr<FLiveLinkPanelController> PanelController;
};

#undef LOCTEXT_NAMESPACE
