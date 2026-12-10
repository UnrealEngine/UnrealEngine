// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SStateTreeSimulationView.h"

#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"
#include "IStructureDetailsView.h"
#include "PropertyEditorModule.h"
#include "StateTreeSimulationExecution.h"
#include "StateTree.h"
#include "StateTreeDelegates.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditorStyle.h"
#include "StateTreeEvents.h"
#include "StateTreeState.h"
#include "StateTreeViewModel.h"
#include "CommonFrameRates.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Modules/ModuleManager.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "Styling/AppStyle.h"
#include "SWarningOrErrorBox.h"
#include "TextStyleDecorator.h"
#include "UObject/StructOnScope.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SFrameRatePicker.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "StateTreeSimulationView"

namespace UE::StateTree::Editor::Simulation::Private
{
	static const FName EventTag("EventTag");
	static const FName EventPayload("EventPayload");
	static const FName EventAction("EventAction");
	static const FName DelegateName("DelegateName");
	static const FName DelegateAction("DelegateAction");

	/**
		* Generic multi-column row that delegates per-column widget creation back to the owner widget.
		* Used by all three simulation lists so each list only needs to provide a column factory.
		*/
	template<typename ItemType>
	class SSimColumnRow : public SMultiColumnTableRow<TSharedPtr<ItemType>>
	{
	public:
		DECLARE_DELEGATE_RetVal_TwoParams(TSharedRef<SWidget>, FOnGenerateColumn, const FName& /*ColumnName*/, TSharedPtr<ItemType> /*Item*/);

		SLATE_BEGIN_ARGS(SSimColumnRow) {}
			SLATE_ARGUMENT(TSharedPtr<ItemType>, Item)
			SLATE_EVENT(FOnGenerateColumn, OnGenerateColumn)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView)
		{
			Item = InArgs._Item;
			OnGenerateColumn = InArgs._OnGenerateColumn;

			SMultiColumnTableRow<TSharedPtr<ItemType>>::Construct(
				typename SMultiColumnTableRow<TSharedPtr<ItemType>>::FArguments().Padding(1.0f),
				InOwnerTableView);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
		{
			if (OnGenerateColumn.IsBound())
			{
				return OnGenerateColumn.Execute(ColumnName, Item);
			}
			return SNullWidget::NullWidget;
		}

	private:
		TSharedPtr<ItemType> Item;
		FOnGenerateColumn OnGenerateColumn;
	};
} // namespace UE::StateTree::Editor::Simulation::Private

namespace UE::StateTree::Editor::Simulation
{
// Defined here (where FSimulationExecution is complete) so the TUniquePtr member can be forward-declared in the header. = default keeps the member-wise behaviour.
SSimulationView::SSimulationView() = default;

void SSimulationView::Construct(const FArguments& InArgs, TSharedRef<FStateTreeViewModel> InStateTreeViewModel)
{
	StateTreeViewModel = InStateTreeViewModel;

	// Stop any running simulation when PIE starts; PIE and simulation are mutually exclusive.
	BeginPIEHandle = UE::Editor::PIE::OnBegin.AddSP(this, &SSimulationView::HandlePIEStarted);

	// Compiling any StateTree asset cancels a running simulation.
	PostCompileHandle = UE::StateTree::Delegates::OnPostCompile.AddSP(this, &SSimulationView::HandleStateTreeCompile);

	// Editing the asset being simulated (e.g. undo/redo) invalidates the simulation, so stop it.
	AssetChangedHandle = StateTreeViewModel->GetOnAssetChanged().AddSP(this, &SSimulationView::HandleAssetChanged);

	ChildSlot
	[
		SNew(SVerticalBox)

#if WITH_STATETREE_DEBUG
		// Simulate / Terminate toggle button.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(8.0f)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
			.HAlign(HAlign_Center)
			.IsEnabled(this, &SSimulationView::IsSimulateButtonEnabled)
			.OnClicked(this, &SSimulationView::OnSimulateClicked)
			.ToolTipText(LOCTEXT("SimulateTooltip", "Start a simulation.\nThe StateTree asset needs to be compiled and not dirty.\nTerminating the simulation will not Stop the execution context."))
			[
				SNew(STextBlock)
				.Text(this, &SSimulationView::GetSimulateButtonText)
			]
		]

		// Task completion, Event injection, Delegate broadcast. Collapsed when not simulating.
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		.Padding(8.0f, 0.0f, 8.0f, 8.0f)
		[
			SNew(SScrollBox)
			.Orientation(Orient_Vertical)
			.ScrollBarAlwaysVisible(true)
			.Visibility(this, &SSimulationView::GetSimulatingSectionVisibility)
			+ SScrollBox::Slot()
			[
				BuildActionSection()
			]
		]

		// Terminate + Tick controls. Collapsed when not simulating.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.VAlign(VAlign_Bottom)
		.HAlign(HAlign_Center)
		.Padding(8.0f)
		[
			SNew(SHorizontalBox)
			.Visibility(this, &SSimulationView::GetSimulatingSectionVisibility)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				BuildActionToolbarSection()
			]
		]
#else
		// WITH_STATETREE_DEBUG is required for the execution context hooks that drive the simulation.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.0f, 8.0f, 8.0f, 0.0f)
		[
			SNew(SWarningOrErrorBox)
			.MessageStyle(EMessageStyle::Warning)
			.Message(LOCTEXT("SimulationRequiresDebug", "Simulation requires WITH_STATETREE_DEBUG to be enabled."))
		]
#endif // WITH_STATETREE_DEBUG
	];
}

SSimulationView::~SSimulationView()
{
	SimulationExecution.Reset();

	UE::Editor::PIE::OnBegin.Remove(BeginPIEHandle);
	UE::StateTree::Delegates::OnPostCompile.Remove(PostCompileHandle);
	StateTreeViewModel->GetOnAssetChanged().Remove(AssetChangedHandle);
}

void SSimulationView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// Editing the asset dirties its editor data, which invalidates the compiled data the simulation
	// runs against. Stop as soon as the asset becomes dirty, regardless of what edit caused it.
	if (IsSimulating())
	{
		const UStateTree* StateTree = StateTreeViewModel->GetStateTree();
		if (StateTree == nullptr || StateTree->IsEditorDataDirty())
		{
			DestroySimulation();
		}
	}
}

bool SSimulationView::CanStartSimulation() const
{
	if (IsSimulating())
	{
		return false;
	}

	// Cannot simulate while a play session is running.
	if (GEditor && GEditor->IsPlaySessionInProgress())
	{
		return false;
	}

	// The asset must be compiled and up to date (mirrors the "compile status good" condition
	// used by FStateTreeEditorModeToolkit::GetCompileStatusImage).
	const UStateTree* StateTree = StateTreeViewModel->GetStateTree();
	return StateTree != nullptr
		&& !StateTree->IsEditorDataDirty()
		&& StateTree->IsReadyToRun();
}

bool SSimulationView::IsSimulateButtonEnabled() const
{
	return IsSimulating() || CanStartSimulation();
}

FText SSimulationView::GetSimulateButtonText() const
{
	return IsSimulating() ? LOCTEXT("TerminateButton", "Terminate") : LOCTEXT("SimulateButton", "Simulate");
}

FReply SSimulationView::OnSimulateClicked()
{
	if (IsSimulating())
	{
		DestroySimulation();
	}
	else if (CanStartSimulation())
	{
		StartSimulation();
	}
	return FReply::Handled();
}

FReply SSimulationView::HandleStopClicked()
{
	StopSimulation();
	return FReply::Handled();
}

void SSimulationView::StartSimulation()
{
	const UStateTree* StateTree = StateTreeViewModel->GetStateTree();
	if (StateTree == nullptr)
	{
		return;
	}

	// The runtime object owns the simulation.
	SimulationExecution = MakeUnique<FSimulationExecution>(StateTree);
	SimulationExecution->GetOnActiveStatesChanged().AddSP(this, &SSimulationView::HandleActiveStatesChanged);

	SimulationExecution->Start();
}

void SSimulationView::StopSimulation()
{
	if (!IsSimulating())
	{
		return;
	}
	SimulationExecution->Stop();

	// The UI will be updated when the stop command is executed.
}

void SSimulationView::DestroySimulation()
{
	// Destroying the runtime object tears down the instance data and debug subscription.
	// will hitch if the execution thread is currently running (wait for the thread to complete)
	SimulationExecution.Reset();

	// Update the UI
	RefreshUI();
}

void SSimulationView::HighlightActiveStates()
{
	if (!SimulationExecution)
	{
		StateTreeViewModel->SetHighlight(TArray<TNotNull<const UStateTreeState*>>());
		return;
	}

	// Resolve the runtime's active-state GUIDs to editor states owned by this view model (linked-subtree
	// states from other assets won't resolve and are skipped).
	TArray<TNotNull<const UStateTreeState*>> ActiveStates;
	const UStateTree* StateTree = StateTreeViewModel->GetStateTree();
	for (const FActiveFrame& Frame : SimulationExecutionState.ActiveFrames)
	{
		// Skip frames from linked subtrees belonging to other assets.
		if (Frame.StateTree != StateTree)
		{
			continue;
		}

		for (const FActiveState& ActiveState : Frame.ActiveStates)
		{
			if (const UStateTreeState* State = StateTreeViewModel->GetStateByID(ActiveState.StateID))
			{
				ActiveStates.Add(State);
			}
		}
	}

	StateTreeViewModel->SetHighlight(ActiveStates);
}

void SSimulationView::RefreshUI()
{
	RefreshAllSimulationLists();
	HighlightActiveStates();
	const int32 ActionWidgetIndex = GetActionToolBarWidgetIndex();
	if (ActionSectionWidgetSwitcher)
	{
		ActionSectionWidgetSwitcher->SetActiveWidgetIndex(ActionWidgetIndex);
	}
	if (ActionToolbarWidgetSwitcher)
	{
		ActionToolbarWidgetSwitcher->SetActiveWidgetIndex(ActionWidgetIndex);
	}

	if (SimulationExecution && SimulationExecutionState.PendingNode.IsSet())
	{
		SimulationPendingConditionDescription = ::UE::StateTree::Editor::Simulation::GetPendingConditionDescription(SimulationExecutionState.PendingNode.GetValue());
		SimulationPendingConditionName = ::UE::StateTree::Editor::Simulation::GetNodeName(SimulationExecutionState.PendingNode.GetValue());
	}
	else
	{
		SimulationPendingConditionDescription = FText::GetEmpty();
		SimulationPendingConditionName = FText::GetEmpty();
	}
}

void SSimulationView::RefreshAllSimulationLists()
{
	RefreshTaskItems();
	RefreshEventItems();
	RefreshDelegateItems();
}

void SSimulationView::RefreshEventItems()
{
	if (!SimulationExecution)
	{
		EventItems.Reset();
		if (EventListView)
		{
			EventListView->RequestListRefresh();
		}
		return;
	}

	const TArray<FCompactEventDesc> Descs = GatherActiveStateEvents(SimulationExecutionState.ActiveFrames);

	TArray<TSharedPtr<FSimEventItem>> NewItems;
	NewItems.Reserve(Descs.Num());

	for (const FCompactEventDesc& Desc : Descs)
	{
		// Reuse a matching existing item so an in-progress payload edit (EventScope) is preserved.
		TSharedPtr<FSimEventItem>* Existing = EventItems.FindByPredicate(
			[&Desc](const TSharedPtr<FSimEventItem>& It)
			{
				return It->Tag == Desc.Tag && It->PayloadStruct == Desc.PayloadStruct;
			});

		if (Existing)
		{
			NewItems.Add(*Existing);
		}
		else
		{
			TSharedPtr<FSimEventItem> Item = MakeShared<FSimEventItem>();
			Item->Tag = Desc.Tag;
			Item->PayloadStruct = Desc.PayloadStruct;
			NewItems.Add(Item);
		}
	}

	EventItems = MoveTemp(NewItems);
	if (EventListView)
	{
		EventListView->RequestListRefresh();
	}
}

void SSimulationView::RefreshTaskItems()
{
	if (!SimulationExecution)
	{
		TaskItems.Reset();
		if (TaskListView)
		{
			TaskListView->RequestListRefresh();
		}
		return;
	}

	using namespace UE::StateTree::ExecutionContext;

	// Each FStateCompletionInfo entry corresponds to one active state (or global tasks when StateHandle is invalid).
	// Emit a header row for the state, then one task row per enabled task within it.
	TaskItems.Reset();
	for (const FStateCompletionInfo& StateInfo : SimulationExecutionState.CompletionStatus)
	{
		const UStateTree* StateTree = StateInfo.StateTree.Get();

		FString StatePath;
		if (!StateInfo.StateHandle.IsValid())
		{
			TStringBuilder<128> PathBuilder;
			if (StateTree)
			{
				PathBuilder << StateTree->GetFName() << TEXT(":");
			}
			PathBuilder << TEXT("Global");
			StatePath = FString(PathBuilder);
		}
		else if (ensure(StateTree))
		{
			TStringBuilder<128> PathBuilder;
			PathBuilder << StateTree->GetFName() << TEXT(":") << BuildStatePath(StateTree, StateInfo.StateHandle);
			StatePath = FString(PathBuilder);
		}

		TSharedPtr<FSimTaskListRow> Header = MakeShared<FSimTaskListRow>();
		Header->StatePath = MoveTemp(StatePath);
		TaskItems.Add(Header);

		for (const FTaskCompletionInfo& TaskInfo : StateInfo.Tasks)
		{
			if (!TaskInfo.bTaskEnabled)
			{
				continue;
			}
			TSharedPtr<FSimTaskListRow> TaskRow = MakeShared<FSimTaskListRow>();
			TaskRow->Task = TaskInfo;
			TaskRow->TaskStateTree = StateInfo.StateTree;
			TaskItems.Add(TaskRow);
		}
	}

	if (TaskListView)
	{
		TaskListView->RequestListRefresh();
	}
}

void SSimulationView::RefreshDelegateItems()
{
	if (!SimulationExecution)
	{
		DelegateItems.Reset();
		if (DelegateListView)
		{
			DelegateListView->RequestListRefresh();
		}
		return;
	}

	const TArray<FActiveDelegateDispatcher> Dispatchers = GatherActiveStateDelegateListeners(SimulationExecutionState.ActiveFrames);

	DelegateItems.Reset(Dispatchers.Num());
	for (const FActiveDelegateDispatcher& Dispatcher : Dispatchers)
	{
		TSharedPtr<FSimDelegateItem> Item = MakeShared<FSimDelegateItem>();
		Item->StateTree = Dispatcher.StateTree;
		Item->Dispatcher = Dispatcher.DelegateDispatcher;
		Item->DisplayName = ResolveDispatcherDisplayName(Dispatcher.DelegateDispatcher);
		DelegateItems.Add(Item);
	}

	if (DelegateListView)
	{
		DelegateListView->RequestListRefresh();
	}
}

EVisibility SSimulationView::GetSimulatingSectionVisibility() const
{
	return IsSimulating() ? EVisibility::Visible : EVisibility::Collapsed;
}

TSharedRef<SWidget> SSimulationView::BuildActionSection()
{
	TSharedRef<SWidget> TickingAction = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.0f)
		[
			BuildTaskCompletionSection()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SSeparator)
			.Orientation(Orient_Horizontal)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.0f)
		[
			BuildEventInjectionSection()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SSeparator)
			.Orientation(Orient_Horizontal)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.0f)
		[
			BuildDelegateBroadcastSection()
		];

	TSharedRef<SWidget> SimulatingContent = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.Padding(8.0f)
		[
			SNew(SBox)
		];

	TSharedRef<SWidget> ExecutionCompletionContent = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.Padding(8.0f)
		[
			SNew(SBox)
		];

	return SAssignNew(ActionSectionWidgetSwitcher, SWidgetSwitcher)
		.WidgetIndex(GetActionToolBarWidgetIndex())

		// Slot 0: Tick (+ rate combo) - the action has completed and the simulation can advance.
		+ SWidgetSwitcher::Slot()
		[
			TickingAction
		]

		// Slot 1: Resume - an action is pending and must be driven to completion.
		+ SWidgetSwitcher::Slot()
		[
			SimulatingContent
		]
		
		// Slot 2: Completed execution.
		+ SWidgetSwitcher::Slot()
		[
			ExecutionCompletionContent
		];
}

TSharedRef<SWidget> SSimulationView::BuildEventInjectionSection()
{
	if (!CustomEventItem)
	{
		CustomEventItem = MakeShared<FSimEventItem>();
	}

	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 4.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("EventInjectionHeader", "Event Injection"))
			.Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SAssignNew(EventListView, SListView<TSharedPtr<FSimEventItem>>)
			.ListItemsSource(&EventItems)
			.OnGenerateRow(this, &SSimulationView::GenerateEventRow)
			.SelectionMode(ESelectionMode::None)
			.HeaderRow(
				SNew(SHeaderRow)

				+ SHeaderRow::Column(Private::EventTag)
				.DefaultLabel(LOCTEXT("EventTagHeader", "Event Tag"))
				.FillWidth(2.0f)

				+ SHeaderRow::Column(Private::EventPayload)
				.DefaultLabel(LOCTEXT("PayloadHeader", "Payload"))
				.FillWidth(2.0f)

				+ SHeaderRow::Column(Private::EventAction)
				.DefaultLabel(FText::GetEmpty())
				.FixedWidth(32.0f)
			)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(0.0f, 4.0f, 0.0f, 0.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoEventTriggers", "No active event triggers"))
			.Visibility_Lambda([this]()
				{
					return EventItems.IsEmpty() ? EVisibility::Visible : EVisibility::Hidden;
				})
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(0.0f, 4.0f, 0.0f, 4.0f)
		[
			SNew(SComboButton)
			.ButtonStyle(FAppStyle::Get(), "Button")
			.ToolTipText(LOCTEXT("SendCustomEventTooltip", "Configure and send a custom event"))
			.OnGetMenuContent_Lambda([this]()
				{
					return BuildEventPopupContent(CustomEventItem);
				})
			.ButtonContent()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("SendCustomEventButton", "Send Event"))
			]
		];
}

TSharedRef<SWidget> SSimulationView::BuildTaskCompletionSection()
{
	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 4.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("TaskCompletionHeader", "Task Completion"))
			.Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			// Categorised by state path: GenerateTaskRow emits a header row per path then its tasks.
			SAssignNew(TaskListView, SListView<TSharedPtr<FSimTaskListRow>>)
			.ListItemsSource(&TaskItems)
			.OnGenerateRow(this, &SSimulationView::GenerateTaskRow)
			.SelectionMode(ESelectionMode::None)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(0.0f, 4.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoActiveTasks", "No active tasks"))
			.Visibility_Lambda([this]()
				{
					return TaskItems.IsEmpty() ? EVisibility::Visible : EVisibility::Hidden;
				})
		];
}

TSharedRef<SWidget> SSimulationView::BuildDelegateBroadcastSection()
{
	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 4.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("DelegateBroadcastHeader", "Delegate Broadcast"))
			.Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SAssignNew(DelegateListView, SListView<TSharedPtr<FSimDelegateItem>>)
			.ListItemsSource(&DelegateItems)
			.OnGenerateRow(this, &SSimulationView::GenerateDelegateRow)
			.SelectionMode(ESelectionMode::None)
			.HeaderRow(
				SNew(SHeaderRow)

				+ SHeaderRow::Column(Private::DelegateName)
				.DefaultLabel(LOCTEXT("DelegateHeader", "Delegate"))
				.FillWidth(1.0f)

				+ SHeaderRow::Column(Private::DelegateAction)
				.DefaultLabel(FText::GetEmpty())
				.FixedWidth(32.0f)
			)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(0.0f, 4.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoDelegateListeners", "No active delegate listener triggers"))
			.Visibility_Lambda([this]()
				{
					return DelegateItems.IsEmpty() ? EVisibility::Visible : EVisibility::Hidden;
				})
		];
}

TSharedRef<SWidget> SSimulationView::BuildActionToolbarSection()
{
	// Build a "Tick" toolbar button with an attached options combo button (the tick-rate menu),
	// mirroring FMoviePipelineQuickRenderMenu::AddQuickRenderButtonToToolMenu.
	FSlimHorizontalToolBarBuilder TickToolBarBuilder(/*CommandList*/nullptr, FMultiBoxCustomization::None);

	TickToolBarBuilder.AddToolBarButton(
		FUIAction(FExecuteAction::CreateLambda([this]() { HandleTickClicked(); })),
		NAME_None,
		LOCTEXT("TickButton", "Tick"),
		LOCTEXT("TickButtonTooltip", "Advance the simulation by a single tick"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "PlayWorld.SingleFrameAdvance"));

	TickToolBarBuilder.AddComboButton(
		FUIAction(),
		FOnGetContent::CreateSP(this, &SSimulationView::BuildTickRateMenu),
		FText::GetEmpty(),
		LOCTEXT("TickRateTooltip", "Set the tick delta time"),
		FSlateIcon(),
		/*bInSimpleComboBox*/ true);

	TickToolBarBuilder.AddToolBarButton(
		FUIAction(FExecuteAction::CreateLambda([this]() { HandleStopClicked(); })),
		NAME_None,
		LOCTEXT("StopButton", "Stop"),
		LOCTEXT("StopButtonTooltip", "Stop the simulation."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "PlayWorld.StopPlaySession"));

	// Condition breakpoint controls shown in place of the Tick toolbar while Action == Pending.
	//   Slot 0: bold header "A condition is evaluating:"
	//   Slot 1: location + index + name, e.g. "Root/StateA: Condition 0: MyCondition"
	//   Slot 2: Accept (✓) and Reject (✗) buttons
	TSharedRef<SWidget> ConditionControls =
		SNew(SVerticalBox)

		// Slot 0: section header.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ConditionEvaluatingHeader", "A condition is evaluating:"))
			.Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"))
		]

		// Slot 1: location description (state/transition path + condition index + name).
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 4.0f)
		[
			SNew(STextBlock)
			.Text(this, &SSimulationView::GetPendingConditionDescription)
		]

		// Slot 2: Accept and Reject buttons.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Right)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.ButtonStyle(FStateTreeEditorStyle::Get(), "StateTree.Simulation.FinishTask")
				.ToolTipText(LOCTEXT("AcceptConditionTooltip", "Accept — evaluate the condition as true"))
				.IsEnabled(this, &SSimulationView::IsConditionResponseEnabled)
				.OnClicked(this, &SSimulationView::HandleCondition, true)
				[
					SNew(SImage)
					.Image(FStateTreeEditorStyle::Get().GetBrush("StateTreeEditor.Transition.Succeeded"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.ButtonStyle(FStateTreeEditorStyle::Get(), "StateTree.Simulation.FinishTask")
				.ToolTipText(LOCTEXT("RejectConditionTooltip", "Reject — evaluate the condition as false"))
				.IsEnabled(this, &SSimulationView::IsConditionResponseEnabled)
				.OnClicked(this, &SSimulationView::HandleCondition, false)
				[
					SNew(SImage)
					.Image(FStateTreeEditorStyle::Get().GetBrush("StateTreeEditor.Transition.Failed"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		];

	// When the execution stopped.
	TSharedRef<SWidget> ExecutionCompleted =
		SNew(SHorizontalBox)
		
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 0.0f, 0.0f, 2.0f)
		[
			SNew(SRichTextBlock)
			.Text(this, &SSimulationView::GetExecutionCompletedDescription)
			.TextStyle(&FStateTreeEditorStyle::Get().GetWidgetStyle<FTextBlockStyle>("StateTree.Task.Title"))
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			.Clipping(EWidgetClipping::OnDemand)
			+ SRichTextBlock::Decorator(FTextStyleDecorator::Create(TEXT(""), FStateTreeEditorStyle::Get().GetWidgetStyle<FTextBlockStyle>("StateTree.Task.Title")))
			+ SRichTextBlock::Decorator(FTextStyleDecorator::Create(TEXT("b"), FStateTreeEditorStyle::Get().GetWidgetStyle<FTextBlockStyle>("StateTree.Task.Title.Bold")))
		];

	// While the action is Pending the simulation is stopped at a condition breakpoint: show the
	// condition controls instead of the Tick toolbar so the user can resolve it before advancing.
	return SAssignNew(ActionToolbarWidgetSwitcher, SWidgetSwitcher)
		.WidgetIndex(GetActionToolBarWidgetIndex())

		// Slot 0: Tick (+ rate combo) - the action has completed and the simulation can advance.
		+ SWidgetSwitcher::Slot()
		[
			TickToolBarBuilder.MakeWidget()
		]

		// Slot 1: Condition breakpoint - accept or reject the condition before resuming.
		+ SWidgetSwitcher::Slot()
		[
			ConditionControls
		]
		
		// Slot 2: Execution completed.
		+ SWidgetSwitcher::Slot()
		[
			ExecutionCompleted
		];
}

TSharedRef<ITableRow> SSimulationView::GenerateEventRow(TSharedPtr<FSimEventItem> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(Private::SSimColumnRow<FSimEventItem>, OwnerTable)
		.Item(Item)
		.OnGenerateColumn(Private::SSimColumnRow<FSimEventItem>::FOnGenerateColumn::CreateSP(this, &SSimulationView::MakeEventColumnWidget));
}

TSharedRef<ITableRow> SSimulationView::GenerateTaskRow(TSharedPtr<FSimTaskListRow> Row, const TSharedRef<STableViewBase>& OwnerTable)
{
	// Category header row: just the state path.
	if (Row->IsHeader())
	{
		return SNew(STableRow<TSharedPtr<FSimTaskListRow>>, OwnerTable)
			.ShowSelection(false)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Row->StatePath))
				.Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"))
			];
	}

	class STableSimTaskListRow : public STableRow<TSharedPtr<FSimTaskListRow>>
	{
	private:
		using Super = STableRow<TSharedPtr<FSimTaskListRow>>;

	public:
		void Construct(const Super::FArguments& InArgs, TSharedPtr<SSimulationView> InSimulation, TSharedPtr<FSimTaskListRow> InRow, const TSharedRef<STableViewBase>& InOwnerTableView)
		{
			SimulationView = InSimulation;
			RowItem = InRow;

			Super::FArguments Args = InArgs;
			Args._ShowSelection = false;
			Super::Construct(Args, InOwnerTableView);

			ChildSlot
			[
				SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					.Padding(16.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(FText::FromName(RowItem->Task.Name))
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SWidgetSwitcher)
						.WidgetIndex(this, &STableSimTaskListRow::GetWidgetSwitcherIndex)

						// Case 1: completed — single read-only image reflecting the finish type.
						+ SWidgetSwitcher::Slot()
						[
							SNew(SImage)
							.Image(this, &STableSimTaskListRow::GetCompletedBrush)
						]

						// Case 2: enabled, not yet completed — Succeeded and Failed buttons.
						+ SWidgetSwitcher::Slot()
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							[
								SNew(SButton)
								.ButtonStyle(FStateTreeEditorStyle::Get(), "StateTree.Simulation.FinishTask")
								.ToolTipText(LOCTEXT("MarkSucceededTooltip", "Mark task as Succeeded"))
								.OnClicked(this, &STableSimTaskListRow::HandleMarkTaskStateSucceeded)
								[
									SNew(SImage)
									.Image(FStateTreeEditorStyle::Get().GetBrush("StateTreeEditor.Transition.Succeeded"))
									.ColorAndOpacity(FSlateColor::UseForeground())
								]
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							[
								SNew(SButton)
								.ButtonStyle(FStateTreeEditorStyle::Get(), "StateTree.Simulation.FinishTask")
								.ToolTipText(LOCTEXT("MarkFailedTooltip", "Mark task as Failed"))
								.OnClicked(this, &STableSimTaskListRow::HandleMarkTaskStateFailed)
								[
									SNew(SImage)
									.Image(FStateTreeEditorStyle::Get().GetBrush("StateTreeEditor.Transition.Failed"))
									.ColorAndOpacity(FSlateColor::UseForeground())
								]
							]
						]

						// Case 3: not considered for completion — disabled indicator.
						+ SWidgetSwitcher::Slot()
						[
							SNew(SImage)
							.Image(FStateTreeEditorStyle::Get().GetBrush("StateTreeEditor.TasksCompletion.Disabled"))
							.ToolTipText(LOCTEXT("MarkDisabledTooltip", "The task is not considered from completion."))
						]
					]
			];
		}

		int32 GetWidgetSwitcherIndex() const
		{
			if (!RowItem->Task.bConsideredForCompletion)
			{
				return 2;
			}
			return RowItem->CachedFinishType.IsSet() ? 0 : 1;
		}

		const FSlateBrush* GetCompletedBrush() const
		{
			const bool bSucceeded = RowItem->CachedFinishType.Get(EStateTreeFinishTaskType::Succeeded) == EStateTreeFinishTaskType::Succeeded;
			return FStateTreeEditorStyle::Get().GetBrush(bSucceeded ? "StateTreeEditor.Transition.Succeeded" : "StateTreeEditor.Transition.Failed");
		}

		FReply HandleMarkTaskStateSucceeded()
		{
			if (TSharedPtr<SSimulationView> SimulationViewPinned = SimulationView.Pin())
			{
				return SimulationViewPinned->HandleMarkTaskStateCompleted(RowItem.ToSharedRef(), EStateTreeFinishTaskType::Succeeded);
			}
			return FReply::Handled();
		}

		FReply HandleMarkTaskStateFailed()
		{
			if (TSharedPtr<SSimulationView> SimulationViewPinned = SimulationView.Pin())
			{
				return SimulationViewPinned->HandleMarkTaskStateCompleted(RowItem.ToSharedRef(), EStateTreeFinishTaskType::Failed);
			}
			return FReply::Handled();
		}

	private:
		TSharedPtr<FSimTaskListRow> RowItem;
		TWeakPtr<SSimulationView> SimulationView;
	};

	// Task row: the task name plus the mark-completed action icon, indented under its header.
	return SNew(STableSimTaskListRow, SharedThis(this), Row, OwnerTable);
}

TSharedRef<ITableRow> SSimulationView::GenerateDelegateRow(TSharedPtr<FSimDelegateItem> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(Private::SSimColumnRow<FSimDelegateItem>, OwnerTable)
		.Item(Item)
		.OnGenerateColumn(Private::SSimColumnRow<FSimDelegateItem>::FOnGenerateColumn::CreateSP(this, &SSimulationView::MakeDelegateColumnWidget));
}

TSharedRef<SWidget> SSimulationView::MakeEventColumnWidget(const FName& ColumnName, TSharedPtr<FSimEventItem> Item)
{
	if (ColumnName == Private::EventTag)
	{
		return SNew(STextBlock)
			.Text(FText::FromString(Item->Tag.IsValid() ? Item->Tag.ToString() : TEXT("(any)")));
	}

	if (ColumnName == Private::EventPayload)
	{
		return SNew(STextBlock)
			.Text(Item->PayloadStruct ? FText::FromName(Item->PayloadStruct->GetFName()) : LOCTEXT("NoPayload", "(None)"));
	}

	if (ColumnName == Private::EventAction)
	{
		return SNew(SComboButton)
			.HasDownArrow(false)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("SendEventTooltip", "Set payload and send this event"))
			.OnGetMenuContent_Lambda([this, Item]()
				{
					return BuildEventPopupContent(Item);
				})
			.ButtonContent()
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.ArrowRight"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			];
	}

	return SNullWidget::NullWidget;
}

TSharedRef<SWidget> SSimulationView::MakeDelegateColumnWidget(const FName& ColumnName, TSharedPtr<FSimDelegateItem> Item)
{
	if (ColumnName == Private::DelegateName)
	{
		return SNew(STextBlock)
			.Text(Item->DisplayName);
	}

	if (ColumnName == Private::DelegateAction)
	{
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("BroadcastTooltip", "Broadcast this delegate"))
			.OnClicked(this, &SSimulationView::HandleBroadcastDelegate, Item)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.ArrowRight"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			];
	}

	return SNullWidget::NullWidget;
}

TSharedRef<SWidget> SSimulationView::BuildEventPopupContent(TSharedPtr<FSimEventItem> Item)
{
	// Lazily allocate the editable event (source of truth) and a non-owning struct-on-scope over it
	// for the details view. Both are kept on the item so edits survive popup close/refresh.
	if (!Item->EventData.IsValid())
	{
		Item->EventData.InitializeAs(FStateTreeEvent::StaticStruct());
		FStateTreeEvent& Event = Item->EventData.GetMutable<FStateTreeEvent>();
		Event.Tag = Item->Tag;
		if (Item->PayloadStruct)
		{
			Event.Payload.InitializeAs(Item->PayloadStruct);
		}
		Event.Origin = FName(TEXT("Simulation"));
	}

	if (!Item->EventScope.IsValid())
	{
		// References EventData's memory without owning it; the details view edits it in place.
		Item->EventScope = MakeShared<FStructOnScope>(Item->EventData.GetScriptStruct(), Item->EventData.GetMutableMemory());
	}

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bShowOptions = false;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

	FStructureDetailsViewArgs StructureViewArgs;

	const TSharedRef<IStructureDetailsView> StructDetailsView = PropertyEditorModule.CreateStructureDetailView(
		DetailsViewArgs, StructureViewArgs, Item->EventScope, LOCTEXT("EventDetailsName", "Event"));

	return SNew(SBox)
		.MinDesiredWidth(320.0f)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				StructDetailsView->GetWidget().ToSharedRef()
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Right)
			.Padding(4.0f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
				.Text(LOCTEXT("SendEventButton", "Send Event"))
				.OnClicked_Lambda([this, Item]()
				{
					HandleSendEvent(Item);
					return FReply::Handled();
				})
			]
		];
}

void SSimulationView::HandleSendEvent(TSharedPtr<FSimEventItem> Item)
{
	if (SimulationExecution && Item.IsValid() && Item->EventData.IsValid())
	{
		const FStateTreeEvent& Event = Item->EventData.Get<FStateTreeEvent>();
		const FConstStructView Payload = Event.Payload.IsValid()
			? FConstStructView(Event.Payload.GetScriptStruct(), Event.Payload.GetMemory())
			: FConstStructView();

		SimulationExecution->SendEvent(Event.Tag, Payload, Event.Origin);
	}

	FSlateApplication::Get().DismissAllMenus();
}

FReply SSimulationView::HandleBroadcastDelegate(TSharedPtr<FSimDelegateItem> Item)
{
	if (SimulationExecution && Item.IsValid())
	{
		if (const UStateTree* StateTree = Item->StateTree.Get())
		{
			SimulationExecution->BroadcastDelegate(StateTree, Item->Dispatcher);
		}
	}

	return FReply::Handled();
}

FText SSimulationView::ResolveDispatcherDisplayName(const FStateTreeDelegateDispatcher& Dispatcher) const
{
	const UStateTreeEditorData* EditorData = StateTreeViewModel->GetStateTreeEditorData();
	if (EditorData)
	{
		for (const FStateTreeEditorDelegateDispatcherCompiledBinding& Binding : EditorData->CompiledDispatchers)
		{
			if (Binding.ID == Dispatcher)
			{
				return FText::FromString(Binding.DispatcherPath.ToString());
			}
		}
	}

	return LOCTEXT("UnknownDispatcher", "(unknown)");
}

FReply SSimulationView::HandleMarkTaskStateCompleted(TSharedRef<FSimTaskListRow> Row, EStateTreeFinishTaskType FinishType)
{
	if (Row->CachedFinishType.IsSet() || SimulationExecution == nullptr)
	{
		return FReply::Handled();
	}

	const UStateTree* FrameStateTree = Row->TaskStateTree.Get();
	const FStateTreeIndex16 TaskIndex(Row->Task.TaskNodeIndex);
	if (FrameStateTree == nullptr || !TaskIndex.IsValid())
	{
		return FReply::Handled();
	}

	Row->CachedFinishType = FinishType;
	SimulationExecution->FinishTask(FrameStateTree, TaskIndex, FinishType);
	return FReply::Handled();
}

FReply SSimulationView::HandleTickClicked()
{
	if (ensure(SimulationExecution) && SimulationExecutionState.Action == EActionStatus::Completed)
	{
		// The configured frame rate's interval (seconds per frame) is the simulation tick delta time.
		const float DeltaTime = TickFrameRate.IsValid() ? static_cast<float>(TickFrameRate.AsInterval()) : 1.0f / 60.0f;
		SimulationExecution->Tick(DeltaTime);
	}

	return FReply::Handled();
}

FText SSimulationView::GetPendingConditionName() const
{
	return SimulationPendingConditionName;
}

FText SSimulationView::GetPendingConditionDescription() const
{
	return SimulationPendingConditionDescription;
}

bool SSimulationView::IsConditionResponseEnabled() const
{
	return !bConditionResponseSent;
}

FReply SSimulationView::HandleCondition(bool bAccepted)
{
	if (ensure(SimulationExecution) && !bConditionResponseSent)
	{
		bConditionResponseSent = true;
		if (SimulationExecutionState.PendingNode.IsSet())
		{
			SimulationExecution->ResumeCondition(SimulationExecutionState.PendingNode.GetValue(), bAccepted);
		}
	}
	return FReply::Handled();
}

FText SSimulationView::GetExecutionCompletedDescription() const
{
	const FText RunStatusText = StaticEnum<EStateTreeRunStatus>()->GetDisplayNameTextByValue((int64)SimulationExecutionState.RunStatus);
	return FText::Format(LOCTEXT("ExecutionCompletedDescription", "<b>Execution Completed with result:</> {0}"), RunStatusText);
}

int32 SSimulationView::GetActionToolBarWidgetIndex() const
{
	if (SimulationExecution)
	{
		if (SimulationExecutionState.RunStatus != EStateTreeRunStatus::Running
			&& SimulationExecutionState.RunStatus != EStateTreeRunStatus::Unset)
		{
			return 2; // Execution completed
		}
		if (SimulationExecutionState.Action == EActionStatus::Pending)
		{
			return 1; // Condition
		}
	}
	return 0; // Ticking
}

TSharedRef<SWidget> SSimulationView::BuildTickRateMenu()
{
	FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/true, /*CommandList*/nullptr);

	MenuBuilder.BeginSection(NAME_None, LOCTEXT("TickRateSection", "Tick Rate"));

	MenuBuilder.AddWidget(
		SNew(SBox)
		.MinDesiredWidth(150.0f)
		.Padding(8.0f, 2.0f)
		[
			SNew(SFrameRatePicker)
			.PresetValues(TArray<FCommonFrameRateInfo>(FCommonFrameRates::GetAll()))
			.Value(this, &SSimulationView::GetTickFrameRate)
			.OnValueChanged(this, &SSimulationView::SetTickFrameRate)
		],
		LOCTEXT("TickRateLabel", "Rate"));

	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

void SSimulationView::SetTickFrameRate(FFrameRate InFrameRate)
{
	if (InFrameRate.IsValid())
	{
		TickFrameRate = InFrameRate;
	}
}

void SSimulationView::HandlePIEStarted(bool bIsSimulatingInEditor)
{
	// Starting a play session always cancels a running simulation.
	DestroySimulation();
}

void SSimulationView::HandleStateTreeCompile(const UStateTree& StateTree)
{
	// Compiling any StateTree asset invalidates the data the simulation runs against, so stop it.
	DestroySimulation();
}

void SSimulationView::HandleAssetChanged()
{
	// The edited asset changed (e.g. undo/redo), which can invalidate the simulation, so stop it.
	DestroySimulation();
}

// Runs on the gamethread
void SSimulationView::HandleActiveStatesChanged(const FActiveStatesChangedArgs& Args)
{
	bConditionResponseSent = false;
	SimulationExecutionState = Args;

	if (SimulationExecutionState.Action == EActionStatus::Stopped)
	{
		DestroySimulation();
	}
	else
	{
		RefreshUI();
	}
}

} //namespace UE::StateTree::Editor::Simulation

#undef LOCTEXT_NAMESPACE
