// Copyright Epic Games, Inc. All Rights Reserved.

#include "CurveEditorWidgetOwner.h"

#include "IPropertyRowGenerator.h"
#include "IStructureDetailsView.h"
#include "SCurveEditorPanel.h"
#include "SCurveEditorToolProperties.h"
#include "SCurveKeyDetailPanel.h"
#include "Sequencer.h"
#include "SequencerCommands.h"
#include "SOldCurveTreeContent.h"
#include "Filters/SCurveEditorFilterPanel.h"
#include "MVVM/CurveEditorExtension.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/CurveEditor/SSequencerCurveEditor.h"
#include "Widgets/Docking/SDockTab.h"

struct FTimeSliderArgs;

#define LOCTEXT_NAMESPACE "FSequencerCurveEditorPresenter"

namespace UE::Sequencer
{
namespace PresenterDetail
{
static FCurveEditorWidgets MakePresenterWidgets(
	const TSharedRef<FSequencer>& InSequencer, 
	const TSharedRef<FCurveEditor>& InCurveEditor, 
	const TSharedRef<ITimeSliderController>& InTimeSliderController,
	const TSharedPtr<FTabManager> InTabManager
	)
{
	const TSharedRef<SOldCurveTreeContent> OldContent = SNew(SOldCurveTreeContent, InSequencer, InCurveEditor)
		.TabManager(InTabManager);
	// TODO UE-363527: Create a new widget here and then hook it up using SWidgetSwitcher driven by the new CVar.
	
	const TSharedRef<SCurveEditorPanel> CurveEditorPanel = SNew(SCurveEditorPanel, InCurveEditor)
		// Grid lines match the color specified in FSequencerTimeSliderController::OnPaintViewArea
		.GridLineTint(FLinearColor(0.f, 0.f, 0.f, 0.3f))
		.ExternalTimeSliderController(InTimeSliderController)
		.MinimumViewPanelHeight(0.f)
		.TabManager(InTabManager)
		.DisabledTimeSnapTooltip(LOCTEXT("CurveEditorTimeSnapDisabledTooltip", "Time Snapping is currently driven by Sequencer."))
		.TreeContent()
		[
			OldContent
		];
	
	const TSharedRef<SSequencerCurveEditor> RootWidget = SNew(SSequencerCurveEditor, CurveEditorPanel, InSequencer);
	return FCurveEditorWidgets(RootWidget, CurveEditorPanel, OldContent);
}
}

FCurveEditorWidgetOwner::FCurveEditorWidgetOwner(
	const TSharedRef<FSequencer>& InSequencer,
	const TSharedRef<FCurveEditor>& InCurveEditor,
	const TSharedRef<ITimeSliderController>& InTimeSliderController
	)
	: WeakSequencer(InSequencer)
	, CurveEditor(InCurveEditor)
	, Widgets(PresenterDetail::MakePresenterWidgets(InSequencer, InCurveEditor, InTimeSliderController, GetTabManager()))
{
	BindCommands();
	InitFrameNumberPropertyLayout(InSequencer);
	
	const TSharedPtr<FTabManager> TabManager = GetTabManager();
	if (const TSharedPtr<SDockTab> ExistingCurveEditorTab = TabManager->FindExistingLiveTab(FCurveEditorExtension::CurveEditorTabName))
	{
		ExistingCurveEditorTab->SetContent(Widgets.RootWidget);
	}
}

FCurveEditorWidgetOwner::~FCurveEditorWidgetOwner()
{
	// It should not happen defensively prevent crash in case the widget outlives FSequencerCurveEditorPresenter.
	Widgets.CurveEditorPanel->OnFilterClassChanged.Unbind();
}

bool FCurveEditorWidgetOwner::IsCurveEditorOpen() const
{
	const TSharedPtr<FTabManager> TabManager = GetTabManager();
	return TabManager && TabManager->FindExistingLiveTab(FCurveEditorExtension::CurveEditorTabName).IsValid();
}

void FCurveEditorWidgetOwner::OpenCurveEditor()
{
	const TSharedPtr<FTabManager> TabManager = GetTabManager();
	if (!ensure(TabManager))
	{
		return;
	}

	// Request the Tab Manager invoke the tab. This will spawn the tab if needed, otherwise pull it to focus. This assumes
	// that the Toolkit Host's Tab Manager has already registered a tab with a NullWidget for content.
	if (const TSharedPtr<SDockTab> CurveEditorTab = TabManager->TryInvokeTab(FCurveEditorExtension::CurveEditorTabName))
	{
		CurveEditorTab->SetContent(Widgets.RootWidget);

		const FSlateIcon SequencerGraphIcon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCurveEditor.TabIcon");
		CurveEditorTab->SetTabIcon(SequencerGraphIcon.GetIcon());
		CurveEditorTab->SetLabel(LOCTEXT("SequencerMainGraphEditorTitle", "Sequencer Curves"));

		CurveEditor->ZoomToFit();
	}
}

void FCurveEditorWidgetOwner::CloseCurveEditor()
{
	const TSharedPtr<FTabManager> TabManager = GetTabManager();
	if (!TabManager.IsValid())
	{
		return;
	}

	if (const TSharedPtr<SDockTab> CurveEditorTab = TabManager->FindExistingLiveTab(FCurveEditorExtension::CurveEditorTabName))
	{
		CurveEditorTab->RequestCloseTab();
	}
}

void FCurveEditorWidgetOwner::SyncSelection() const
{
	// TODO UE-363527: Depending on the new CVar, reroute the selection sync to the correct widget.
	Widgets.OldTreeContent->SyncSelection();
}

TSharedPtr<SCurveEditorTree> FCurveEditorWidgetOwner::GetTreeView() const
{
	// TODO UE-363527: Depending on the new CVar, reroute to the correct widget.
	return Widgets.OldTreeContent->GetCurveEditorTreeView();
}

USequencerSettings* FCurveEditorWidgetOwner::GetSequencerSettings() const
{
	const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
	return Sequencer ? Sequencer->GetSequencerSettings() : nullptr;
}

TSharedPtr<FTabManager> FCurveEditorWidgetOwner::GetTabManager() const
{
	const TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
	const TSharedPtr<IToolkitHost> ToolkitHost = Sequencer ? Sequencer->GetToolkitHost() : nullptr;
	return ToolkitHost.IsValid() ? ToolkitHost->GetTabManager() : nullptr;
}

void FCurveEditorWidgetOwner::BindCommands()
{
	const TSharedPtr<FUICommandList> CurveEditorCommandList = CurveEditor->GetCommands();
	if (!ensure(CurveEditorCommandList))
	{
		return;
	}
	
	// TODO UE-363527: Depending on the new CVar, reroute the commands to the correct widget.
	CurveEditorCommandList->MapAction(
		FSequencerCommands::Get().QuickTreeSearch,
		FExecuteAction::CreateLambda([this] { Widgets.OldTreeContent->FocusSearchBox(); })
	);
	CurveEditorCommandList->MapAction(
		FSequencerCommands::Get().ToggleShowGotoBox,
		FExecuteAction::CreateLambda([this] { Widgets.OldTreeContent->FocusPlayTimeDisplay(); })
	);
}

void FCurveEditorWidgetOwner::InitFrameNumberPropertyLayout(const TSharedRef<FSequencer>& InSequencer)
{
	const TSharedRef<SCurveEditorPanel>& CurveEditorPanel = Widgets.CurveEditorPanel;
	
	CurveEditorPanel->GetKeyDetailsView()->GetPropertyRowGenerator()->RegisterInstancedCustomPropertyTypeLayout(
		"FrameNumber", 
		FOnGetPropertyTypeCustomizationInstance::CreateSP(InSequencer, &FSequencer::MakeFrameNumberDetailsCustomization));
	CurveEditorPanel->GetToolPropertiesPanel()->GetStructureDetailsView()->GetDetailsView()->RegisterInstancedCustomPropertyTypeLayout(
		"FrameNumber",
		FOnGetPropertyTypeCustomizationInstance::CreateSP(InSequencer, &FSequencer::MakeFrameNumberDetailsCustomization));
	
	Widgets.CurveEditorPanel->OnFilterClassChanged.BindRaw(this, &FCurveEditorWidgetOwner::OnFilterClassChanged);
}

void FCurveEditorWidgetOwner::OnFilterClassChanged()
{
	const TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin();
	const TSharedPtr<SCurveEditorFilterPanel> FilterPanel = Widgets.CurveEditorPanel->GetFilterPanel();
	if (Sequencer && FilterPanel)
	{
		FilterPanel->GetDetailsView()->RegisterInstancedCustomPropertyTypeLayout(
			TEXT("FrameNumber"),
			FOnGetPropertyTypeCustomizationInstance::CreateSP(Sequencer.ToSharedRef(), &FSequencer::MakeFrameNumberDetailsCustomization));
	}
}
} // namespace UE::Sequencer

#undef LOCTEXT_NAMESPACE