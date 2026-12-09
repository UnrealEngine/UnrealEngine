// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SStateGraphUX.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Application/SlateApplication.h"
#include "SGraphPanel.h"
#include "SStateTreeUXPill.h"
#include "StateTree.h"
#include "StateTreeState.h"
#include "StateTreeUXBinding.h"
#include "StateTreeUXCommands.h"
#include "StateTreeUXGraph.h"
#include "StateTreeUXGraphLayout.h"
#include "StateTreeUXSettings.h"
#include "StateTreeUXSelection.h"
#include "StateTreeViewModel.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Types/ISlateMetaData.h"
#include "UAFSandboxStateTreeUXEdits.h"
#include "UAFSandboxStateTreeUXModel.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "UAFSandboxStateTreeUXWidgets.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SStateGraphUX"

namespace UE::UAF::StateTreeUX
{
namespace Private
{
	constexpr float MinZoom = 0.035f;
	constexpr float MaxZoom = 3.0f;
	constexpr float ZoomStep = 1.12f;

	/** The design's zoom: 0.035 to 3 in x1.12 steps through 1:1. No overlay text; the toolbar shows the percentage. */
	struct FStateGraphZoomLevels : public FZoomLevelsContainer
	{
		FStateGraphZoomLevels()
		{
			Levels.Add(MinZoom);
			for (int32 Step = -40; Step <= 20; ++Step)
			{
				const float Amount = FMath::Pow(ZoomStep, static_cast<float>(Step));
				if (Amount > MinZoom * 1.01f && Amount < MaxZoom * 0.99f)
				{
					if (Step == 0)
					{
						DefaultLevel = Levels.Num();
					}
					Levels.Add(Amount);
				}
			}
			Levels.Add(MaxZoom);
		}

		virtual float GetZoomAmount(int32 InZoomLevel) const override
		{
			return Levels[FMath::Clamp(InZoomLevel, 0, Levels.Num() - 1)];
		}

		// The level at or just below the amount, so a fit never overshoots the box it was asked to fit
		virtual int32 GetNearestZoomLevel(float InZoomAmount) const override
		{
			int32 Nearest = 0;
			for (int32 Index = 0; Index < Levels.Num(); ++Index)
			{
				if (Levels[Index] <= InZoomAmount * 1.0001f)
				{
					Nearest = Index;
				}
			}
			return Nearest;
		}

		virtual FText GetZoomText(int32 InZoomLevel) const override
		{
			return FText::GetEmpty();
		}

		virtual int32 GetNumZoomLevels() const override
		{
			return Levels.Num();
		}

		virtual int32 GetDefaultZoomLevel() const override
		{
			return DefaultLevel;
		}

		virtual EGraphRenderingLOD::Type GetLOD(int32 InZoomLevel) const override
		{
			const float Amount = GetZoomAmount(InZoomLevel);
			return Amount < 0.2f ? EGraphRenderingLOD::LowestDetail
				: Amount < 0.3f ? EGraphRenderingLOD::LowDetail
				: Amount < 0.7f ? EGraphRenderingLOD::MediumDetail
				: Amount < 1.5f ? EGraphRenderingLOD::DefaultDetail
				: EGraphRenderingLOD::FullyZoomedIn;
		}

		TArray<float> Levels;
		int32 DefaultLevel = 0;
	};

	const TArray<TPair<FName, FText>>& GetFilterKinds()
	{
		static const TArray<TPair<FName, FText>> Kinds = {
			{ FName("State"), LOCTEXT("StateTransitions", "State transitions") },
			{ FName("Conduit"), LOCTEXT("ConduitTransitions", "Conduit transitions") },
			{ FName("Group"), LOCTEXT("GroupTransitions", "Group transitions") },
		};
		return Kinds;
	}

	TSharedRef<SWidget> MakeToolbarButton(FName Tag, const FText& Label, const FText& ToolTip, FOnClicked OnClicked)
	{
		return SNew(SButton)
			.AddMetaData<FTagMetaData>(FTagMetaData(Tag))
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ContentPadding(FMargin(6.0f, 2.0f))
			.ToolTipText(ToolTip)
			.OnClicked(OnClicked)
			[
				SNew(STextBlock).Text(Label)
			];
	}
}

void SStateGraphUX::Construct(const FArguments& InArgs, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InWorkspaceEditor)
{
	Graph.Reset(NewObject<UUAFSandboxStateTreeUXGraph>(GetTransientPackage(), NAME_None, RF_Transient));
	Graph->Schema = UUAFSandboxStateTreeUXGraphSchema::StaticClass();
	Graph->bShowArrows = UUAFSandboxStateTreeUXSettings::Get().bShowArrows;
	Graph->HiddenKinds = TSet<FName>(UUAFSandboxStateTreeUXSettings::Get().HiddenKinds);

	SGraphEditor::FGraphEditorEvents Events;
	Events.OnSelectionChanged = SGraphEditor::FOnSelectionChanged::CreateSP(this, &SStateGraphUX::HandleGraphSelectionChanged);
	Events.OnNodeDoubleClicked = FSingleNodeEvent::CreateSP(this, &SStateGraphUX::HandleNodeDoubleClicked);
	Events.OnCreateNodeOrPinMenu = SGraphEditor::FOnCreateNodeOrPinMenu::CreateSP(this, &SStateGraphUX::HandleCreateNodeMenu);

	FGraphAppearanceInfo Appearance;

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakeToolbar()
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SAssignNew(GraphEditor, SGraphEditor)
				.AddMetaData<FTagMetaData>(FTagMetaData("UX.GraphEditor"))
				.GraphToEdit(Graph.Get())
				.GraphEvents(Events)
				.Appearance(Appearance)
				.IsEditable(true)
				.ShowGraphStateOverlay(false)
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Visibility_Lambda([this]() { return Binding.IsValid() && Binding->GetViewModel().IsValid() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
				.Text(LOCTEXT("NoStateTreeCanvas", "Open a State Tree in this workspace to see it here."))
				.ColorAndOpacity(FStyle::Color("TextFaint"))
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakeFooter()
		]
	];

	if (SGraphPanel* Panel = GraphEditor->GetGraphPanel())
	{
		Panel->SetZoomLevelsContainer<Private::FStateGraphZoomLevels>();
	}
	// Cards and headers have their own tooltips; over a wire the graph shows the wire's
	GraphEditor->SetToolTipText(TAttribute<FText>::CreateSP(this, &SStateGraphUX::GetWireToolTip));

	Binding = MakeShared<FStateTreeUXBinding>();
	FStateTreeUXBinding::FCallbacks Callbacks;
	Callbacks.OnStateTreeChanged = FSimpleDelegate::CreateSPLambda(this, [this]()
	{
		bFramedOnce = false;
		bAutoFit = true;
		// A connection started in the previous tree must not finish in this one
		PendingConnectSource.Reset();
		Rebuild();
	});
	Callbacks.OnContentChanged = FSimpleDelegate::CreateSP(this, &SStateGraphUX::RequestRebuild);
	Callbacks.OnSelectionChanged = FSimpleDelegate::CreateSP(this, &SStateGraphUX::SyncSelectionFromViewModel);
	Callbacks.OnViewStateChanged = FSimpleDelegate::CreateSP(this, &SStateGraphUX::SyncSelectionFromViewModel);
	Binding->Initialize(InWorkspaceEditor, MoveTemp(Callbacks));
}

void SStateGraphUX::ShowStateTree(UStateTree* InStateTree)
{
	Binding->ShowStateTree(InStateTree);
}

void SStateGraphUX::RequestRebuild()
{
	// Edits arrive as bursts of notifications; rebuild once on the next frame
	if (bRebuildPending)
	{
		return;
	}
	bRebuildPending = true;
	RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSPLambda(this, [this](double, float)
	{
		bRebuildPending = false;
		Rebuild();
		return EActiveTimerReturnType::Stop;
	}));
}

void SStateGraphUX::Rebuild()
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	if (ViewModel.IsValid())
	{
		Graph->Rebuild(ViewModel.ToSharedRef());
	}
	else
	{
		Graph->Nodes.Reset();
		Graph->Wires.Reset();
	}

	if (GraphEditor.IsValid())
	{
		GraphEditor->NotifyGraphChanged();
		SyncSelectionFromViewModel();
		if (!bFramedOnce && ViewModel.IsValid())
		{
			bFramedOnce = true;
			// Frame once the new cards have been arranged, which takes a frame
			RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSPLambda(this, [this](double, float)
			{
				FitAll();
				return EActiveTimerReturnType::Stop;
			}));
		}
	}
}

void SStateGraphUX::SyncSelectionFromViewModel()
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	if (!GraphEditor.IsValid() || !ViewModel.IsValid() || bSyncingSelection)
	{
		return;
	}

	TGuardValue<bool> Guard(bSyncingSelection, true);
	GraphEditor->ClearSelectionSet();
	TArray<UStateTreeState*> Selected;
	ViewModel->GetSelectedStates(Selected);
	for (const UStateTreeState* State : Selected)
	{
		if (UUAFSandboxStateTreeUXGraphNode* Node = Graph->FindNode(State))
		{
			GraphEditor->SetNodeSelection(Node, true);
		}
	}
}

void SStateGraphUX::HandleGraphSelectionChanged(const FGraphPanelSelectionSet& Selection)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	if (!ViewModel.IsValid() || bSyncingSelection)
	{
		return;
	}

	TGuardValue<bool> Guard(bSyncingSelection, true);
	TArray<TWeakObjectPtr<UStateTreeState>> States;
	for (UObject* Object : Selection)
	{
		if (const UUAFSandboxStateTreeUXGraphNode* Node = Cast<UUAFSandboxStateTreeUXGraphNode>(Object))
		{
			States.Add(Node->State);
		}
	}

	// Selecting in the graph never moves the State Centric View; double-click frames instead
	FStateTreeViewModel::FSelectInfo SelectInfo;
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	SelectInfo.bSkipUpdatingViewState = true;
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	ViewModel->SetSelection(States, SelectInfo);
}

void SStateGraphUX::HandleNodeDoubleClicked(UEdGraphNode* Node)
{
	FrameNode(Node);
}

void SStateGraphUX::FrameNode(UEdGraphNode* Node)
{
	// The selection is left as it is; framing only moves the camera
	const UUAFSandboxStateTreeUXGraphNode* StateNode = Cast<UUAFSandboxStateTreeUXGraphNode>(Node);
	if (GraphEditor.IsValid() && StateNode)
	{
		const FVector2D Position(StateNode->NodePosX, StateNode->NodePosY);
		FrameBox(FBox2D(Position, Position + StateNode->Size), 56.0f, 2.0f);
	}
}

void SStateGraphUX::FitAll()
{
	FBox2D Bounds(ForceInit);
	for (const UEdGraphNode* Node : Graph->Nodes)
	{
		if (const UUAFSandboxStateTreeUXGraphNode* StateNode = Cast<UUAFSandboxStateTreeUXGraphNode>(Node))
		{
			const FVector2D Position(StateNode->NodePosX, StateNode->NodePosY);
			Bounds += FBox2D(Position, Position + StateNode->Size);
		}
	}
	if (Bounds.bIsValid)
	{
		FrameBox(Bounds, 16.0f, 1.0f);
		bAutoFit = true;
	}
}

void SStateGraphUX::FrameBox(const FBox2D& Box, float Margin, float MaxZoom)
{
	if (!GraphEditor.IsValid())
	{
		return;
	}
	const FVector2f ViewSize = GraphEditor->GetCachedGeometry().GetLocalSize();
	const FVector2D BoxSize = Box.GetSize();
	if (ViewSize.X <= 2.0f * Margin || ViewSize.Y <= 2.0f * Margin || BoxSize.X <= 0.0 || BoxSize.Y <= 0.0)
	{
		return;
	}

	const float WantedZoom = FMath::Clamp(FMath::Min((ViewSize.X - 2.0f * Margin) / BoxSize.X, (ViewSize.Y - 2.0f * Margin) / BoxSize.Y), Private::MinZoom, MaxZoom);
	FVector2f Location;
	float Zoom = 1.0f;

	// The panel settles on one of its zoom levels; read it back so the box is centred at the zoom actually used
	GraphEditor->SetViewLocation(FVector2f(Box.GetCenter()), WantedZoom);
	GraphEditor->GetViewLocation(Location, Zoom);
	const FVector2f Centre(Box.GetCenter());
	Location = Centre - ViewSize * (0.5f / Zoom);
	GraphEditor->SetViewLocation(Location, Zoom);
	LastViewLocation = Location;
	LastViewZoom = Zoom;
}

bool SStateGraphUX::HitTestWireAt(const FVector2D& ScreenPosition, int32& OutWire, int32& OutPip) const
{
	OutWire = INDEX_NONE;
	OutPip = INDEX_NONE;
	SGraphPanel* Panel = GraphEditor.IsValid() ? GraphEditor->GetGraphPanel() : nullptr;
	if (Panel == nullptr || !Panel->GetCachedGeometry().IsUnderLocation(FVector2f(ScreenPosition)))
	{
		return false;
	}

	// Cards and container headers sit above wires: a press on either is theirs
	const FVector2D GraphPoint(Panel->PanelCoordToGraphCoord(Panel->GetCachedGeometry().AbsoluteToLocal(FVector2f(ScreenPosition))));
	for (const UEdGraphNode* Node : Graph->Nodes)
	{
		const UUAFSandboxStateTreeUXGraphNode* StateNode = Cast<UUAFSandboxStateTreeUXGraphNode>(Node);
		if (StateNode)
		{
			const FVector2D Origin(StateNode->NodePosX, StateNode->NodePosY);
			const FVector2D Extent = StateNode->bContainer ? FVector2D(StateNode->Size.X, GraphLayout::ContainerHeaderHeight) : FVector2D(StateNode->Size);
			const FBox2D Box(Origin, Origin + Extent);
			if (Box.IsInside(GraphPoint))
			{
				return false;
			}
		}
	}

	// A fixed screen distance, so the wire is as easy to hit zoomed out as in
	const double Tolerance = 7.0 / FMath::Max(Panel->GetZoomAmount(), 0.05f);
	return Graph->HitTestWire(GraphPoint, Tolerance, OutWire, OutPip);
}

FReply SStateGraphUX::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bCtrlPanning && GraphEditor.IsValid())
	{
		FVector2f Location;
		float Zoom = 1.0f;
		GraphEditor->GetViewLocation(Location, Zoom);
		const FVector2f Position(MouseEvent.GetScreenSpacePosition());
		Location -= (Position - LastPanPosition) / FMath::Max(Zoom, 0.01f);
		LastPanPosition = Position;
		GraphEditor->SetViewLocation(Location, Zoom);
		return FReply::Handled();
	}
	return SCompoundWidget::OnMouseMove(MyGeometry, MouseEvent);
}

FReply SStateGraphUX::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bCtrlPanning && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bCtrlPanning = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	return SCompoundWidget::OnMouseButtonUp(MyGeometry, MouseEvent);
}

void SStateGraphUX::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	bCtrlPanning = false;
}

FReply SStateGraphUX::OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// Ctrl+left-drag on the canvas pans; on a card it is still the card's (Ctrl+click toggles selection there)
	SGraphPanel* Panel = GraphEditor.IsValid() ? GraphEditor->GetGraphPanel() : nullptr;
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && MouseEvent.IsControlDown() && Panel && Panel->GetCachedGeometry().IsUnderLocation(MouseEvent.GetScreenSpacePosition()))
	{
		const FVector2D GraphPoint(Panel->PanelCoordToGraphCoord(Panel->GetCachedGeometry().AbsoluteToLocal(MouseEvent.GetScreenSpacePosition())));
		const bool bOnLeaf = Graph->Nodes.ContainsByPredicate([&GraphPoint](const UEdGraphNode* Node)
		{
			const UUAFSandboxStateTreeUXGraphNode* StateNode = Cast<UUAFSandboxStateTreeUXGraphNode>(Node);
			return StateNode && FBox2D(FVector2D(StateNode->NodePosX, StateNode->NodePosY), FVector2D(StateNode->NodePosX, StateNode->NodePosY) + StateNode->Size).IsInside(GraphPoint)
				&& (!StateNode->bContainer || GraphPoint.Y < StateNode->NodePosY + GraphLayout::ContainerHeaderHeight);
		});
		if (!bOnLeaf)
		{
			bCtrlPanning = true;
			LastPanPosition = FVector2f(MouseEvent.GetScreenSpacePosition());
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
	}

	int32 WireIndex = INDEX_NONE;
	int32 PipIndex = INDEX_NONE;
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding.IsValid() ? Binding->GetViewModel() : nullptr;
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !ViewModel.IsValid() || !HitTestWireAt(FVector2D(MouseEvent.GetScreenSpacePosition()), WireIndex, PipIndex))
	{
		return SCompoundWidget::OnPreviewMouseButtonDown(MyGeometry, MouseEvent);
	}

	// A pip is one transition; the wire between pips is all of them, so a click on the wire picks the first (the one tested first)
	const FStateTreeUXGraphWire& Wire = Graph->Wires[WireIndex];
	UStateTreeState* Owner = Wire.Source.Get();
	const int32 Member = PipIndex != INDEX_NONE ? PipIndex : 0;
	if (Owner && Wire.TransitionIDs.IsValidIndex(Member))
	{
		TransitionSelection::Select(*ViewModel, *Owner, Wire.TransitionIDs[Member]);
		FSlateApplication::Get().SetKeyboardFocus(SharedThis(this), EFocusCause::Mouse);
		return FReply::Handled();
	}
	return SCompoundWidget::OnPreviewMouseButtonDown(MyGeometry, MouseEvent);
}

FText SStateGraphUX::GetWireToolTip() const
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding.IsValid() ? Binding->GetViewModel() : nullptr;
	if (!ViewModel.IsValid() || !Graph->Wires.IsValidIndex(Graph->HoveredWire))
	{
		return FText::GetEmpty();
	}
	const FStateTreeUXGraphWire& Wire = Graph->Wires[Graph->HoveredWire];
	const UStateTreeState* Source = Wire.Source.Get();
	const UStateTreeState* Target = Wire.Target.Get();
	if (Source == nullptr || Target == nullptr)
	{
		return FText::GetEmpty();
	}

	const FText Arrow = MakeGlyph(0x2192);
	const FText Dot = MakeGlyph(0x00B7);
	const bool bOne = Wire.TransitionIDs.Num() == 1 || Graph->HoveredPip != INDEX_NONE;
	if (!bOne)
	{
		return FText::Format(LOCTEXT("WireBundleTip", "{0} {1} {2} {3} {4} transitions {3} click for the first, or a number for one"), FText::FromName(Source->Name), Arrow, FText::FromName(Target->Name), Dot, Wire.TransitionIDs.Num());
	}

	const int32 Member = Graph->HoveredPip != INDEX_NONE ? Graph->HoveredPip : 0;
	const FGuid TransitionID = Wire.TransitionIDs.IsValidIndex(Member) ? Wire.TransitionIDs[Member] : FGuid();
	const FStateTreeTransition* Transition = Source->Transitions.FindByPredicate([&TransitionID](const FStateTreeTransition& Candidate) { return Candidate.ID == TransitionID; });
	if (Transition == nullptr)
	{
		return FText::GetEmpty();
	}
	FText Tip = FText::Format(LOCTEXT("WireTip", "{0} {1} {2} {3} P{4}"), FText::FromName(Source->Name), Arrow, FText::FromName(Target->Name), Dot, Wire.PriorityNumbers.IsValidIndex(Member) ? Wire.PriorityNumbers[Member] : 0);
	if (!Transition->Conditions.IsEmpty())
	{
		Tip = FText::Format(LOCTEXT("WireTipConditions", "{0} {1} {2} {2}|plural(one=condition,other=conditions)"), Tip, Dot, Transition->Conditions.Num());
	}
	if (Transition->bDelayTransition)
	{
		Tip = FText::Format(LOCTEXT("WireTipDelay", "{0} {1} {2}s delay"), Tip, Dot, FText::AsNumber(Transition->DelayDuration));
	}
	return FText::Format(LOCTEXT("WireTipClick", "{0}\nClick to select it"), Tip);
}

void SStateGraphUX::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	if (!GraphEditor.IsValid())
	{
		return;
	}

	// Wires are drawn, not widgets, so hover is worked out here from the pointer each frame
	int32 HoveredWire = INDEX_NONE;
	int32 HoveredPip = INDEX_NONE;
	if (!FSlateApplication::Get().IsDragDropping())
	{
		HitTestWireAt(FVector2D(FSlateApplication::Get().GetCursorPos()), HoveredWire, HoveredPip);
	}
	Graph->HoveredWire = HoveredWire;
	Graph->HoveredPip = HoveredPip;

	// Any camera move not made by a fit is the user's, and ends automatic framing until Fit is pressed again
	FVector2f Location;
	float Zoom = 1.0f;
	GraphEditor->GetViewLocation(Location, Zoom);
	if (bAutoFit && LastViewZoom > 0.0f && (!Location.Equals(LastViewLocation, 0.5f) || !FMath::IsNearlyEqual(Zoom, LastViewZoom)))
	{
		bAutoFit = false;
	}

	const FVector2f GraphSize = GraphEditor->GetCachedGeometry().GetLocalSize();
	if (!GraphSize.Equals(LastGraphSize, 1.0f))
	{
		LastGraphSize = GraphSize;
		if (bAutoFit && bFramedOnce)
		{
			FitAll();
		}
	}
}

FActionMenuContent SStateGraphUX::HandleCreateNodeMenu(UEdGraph* InGraph, const UEdGraphNode* InNode, const UEdGraphPin* InPin, FMenuBuilder* MenuBuilder, bool bIsDebugging)
{
	const UUAFSandboxStateTreeUXGraphNode* Node = Cast<UUAFSandboxStateTreeUXGraphNode>(InNode);
	UStateTreeState* State = Node ? Node->State.Get() : nullptr;
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	if (State == nullptr || !ViewModel.IsValid() || MenuBuilder == nullptr)
	{
		return FActionMenuContent();
	}

	const TWeakObjectPtr<UStateTreeState> WeakState = State;
	MenuBuilder->BeginSection(NAME_None, FText::FromName(State->Name));
	MenuBuilder->AddMenuEntry(LOCTEXT("SelectEntry", "Select"), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([WeakViewModel = TWeakPtr<FStateTreeViewModel>(ViewModel), WeakState]()
	{
		const TSharedPtr<FStateTreeViewModel> MenuViewModel = WeakViewModel.Pin();
		if (MenuViewModel.IsValid() && WeakState.IsValid())
		{
			SelectState(*MenuViewModel, WeakState.Get());
		}
	})));
	MenuBuilder->AddMenuEntry(LOCTEXT("OpenInScv", "Open in State Centric View"), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([WeakViewModel = TWeakPtr<FStateTreeViewModel>(ViewModel), WeakState]()
	{
		const TSharedPtr<FStateTreeViewModel> MenuViewModel = WeakViewModel.Pin();
		if (MenuViewModel.IsValid() && WeakState.IsValid())
		{
			CentreOnState(*MenuViewModel, WeakState.Get());
		}
	})));
	MenuBuilder->AddMenuEntry(LOCTEXT("FrameEntry", "Frame"), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateSPLambda(this, [this, WeakNode = TWeakObjectPtr<UEdGraphNode>(const_cast<UEdGraphNode*>(InNode))]()
	{
		FrameNode(WeakNode.Get());
	})));
	MenuBuilder->AddSeparator();
	// Per D-02 A: a state with children is a Group, so adding one to a State card is allowed here as in the Outliner
	MenuBuilder->AddMenuEntry(LOCTEXT("AddChildState", "Add child state"), LOCTEXT("AddChildStateTip", "A state with children draws as a Group"), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([WeakViewModel = TWeakPtr<FStateTreeViewModel>(ViewModel), WeakState]()
	{
		const TSharedPtr<FStateTreeViewModel> MenuViewModel = WeakViewModel.Pin();
		if (MenuViewModel.IsValid() && WeakState.IsValid())
		{
			Commands::AddChild(*MenuViewModel, *WeakState.Get(), false);
		}
	})));
	MenuBuilder->EndSection();
	return FActionMenuContent(MenuBuilder->MakeWidget());
}

FReply SStateGraphUX::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	const bool bPlain = !InKeyEvent.IsControlDown() && !InKeyEvent.IsAltDown() && !InKeyEvent.IsCommandDown();
	if (bPlain && InKeyEvent.GetKey() == EKeys::F && GraphEditor.IsValid())
	{
		FitAll();
		return FReply::Handled();
	}
	if (!ViewModel.IsValid())
	{
		return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
	}

	if (bPlain && InKeyEvent.GetKey() == EKeys::Escape && PendingConnectSource.IsValid())
	{
		PendingConnectSource.Reset();
		return FReply::Handled();
	}
	if (bPlain && (InKeyEvent.GetKey() == EKeys::Enter || InKeyEvent.GetKey() == EKeys::SpaceBar))
	{
		TArray<UStateTreeState*> Selected;
		ViewModel->GetSelectedStates(Selected);
		UStateTreeState* Card = Selected.Num() == 1 ? Selected[0] : nullptr;
		if (Card && !PendingConnectSource.IsValid())
		{
			if (Card->Parent == nullptr)
			{
				ShowToast(LOCTEXT("RootConnectRefusal", "The root is the tree itself \u2014 transitions run between states."));
			}
			else
			{
				PendingConnectSource = Card;
			}
			return FReply::Handled();
		}
		if (Card && PendingConnectSource.IsValid())
		{
			UStateTreeState* Source = PendingConnectSource.Get();
			PendingConnectSource.Reset();
			if (Card->Parent == nullptr)
			{
				ShowToast(LOCTEXT("RootTargetRefusal", "The root is the tree itself \u2014 transitions run between states."));
				return FReply::Handled();
			}
			Edits::AddTransition(*ViewModel, *Source, Card);
			ShowToast(FText::Format(LOCTEXT("KeyConnectToast", "New transition: {0} \u2192 {1}"), FText::FromName(Source->Name), FText::FromName(Card->Name)));
			return FReply::Handled();
		}
	}

	Commands::FViewHooks Hooks;
	Hooks.MenuParent = SharedThis(this);
	Hooks.BeginRename = [this, WeakViewModel = ViewModel.ToWeakPtr()](UStateTreeState& State)
	{
		if (const TSharedPtr<FStateTreeViewModel> PinnedViewModel = WeakViewModel.Pin())
		{
			Edits::ShowRenamePopup(SharedThis(this), *PinnedViewModel, State);
		}
	};
	Hooks.AfterAdd = Hooks.BeginRename;
	const FReply Reply = Commands::HandleKey(*ViewModel, InKeyEvent, Hooks);
	return Reply.IsEventHandled() ? Reply : SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}



TSharedRef<SWidget> SStateGraphUX::MakeToolbar()
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
		.Padding(FMargin(8.0f, 4.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(LOCTEXT("Title", "State Graph")).Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(10.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("StableLayout", "{0} Stable auto layout"), MakeGlyph(0x25CF)))
				.ToolTipText(LOCTEXT("StableLayoutTip", "The hierarchy is arranged automatically. Transition edits preserve state positions and reroute only changed arrows."))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity(FStyle::Color("State"))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 10.0f, 0.0f)
			[
				SNew(SComboButton)
				.AddMetaData<FTagMetaData>(FTagMetaData("UX.GraphFilters"))
				.ButtonStyle(&FStyle::FilterButtonStyle())
				.HasDownArrow(false)
				.ContentPadding(FMargin(7.0f, 2.0f))
				.ToolTipText(LOCTEXT("FiltersTip", "Show or hide transitions by the kind of state they leave from"))
				.OnGetMenuContent(this, &SStateGraphUX::MakeFiltersMenu)
				.ButtonContent()
				[
					SNew(STextBlock)
					.Text(this, &SStateGraphUX::GetFiltersLabel)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
					.ColorAndOpacity_Lambda([this]() { return FSlateColor(Graph->HiddenKinds.IsEmpty() ? FStyle::Color("SelectRing") : FLinearColor::White); })
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 10.0f, 0.0f)
			[
				SNew(SCheckBox)
					.AddMetaData<FTagMetaData>(FTagMetaData("UX.GraphArrows"))
				.IsChecked_Lambda([this]() { return Graph->bShowArrows ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					Graph->bShowArrows = NewState == ECheckBoxState::Checked;
					UUAFSandboxStateTreeUXSettings::Get().bShowArrows = Graph->bShowArrows;
					UUAFSandboxStateTreeUXSettings::Get().Save();
				})
				.ToolTipText(LOCTEXT("ArrowsTip", "Chevrons at both ends, and along any long run, pointing the way the line runs. Off: plain lines, arrowhead only."))
				[
					SNew(STextBlock).Text(LOCTEXT("Arrows", "Arrows"))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				Private::MakeToolbarButton("UX.GraphZoomOut", FText::FromString(TEXT("-")), LOCTEXT("ZoomOutTip", "Zoom out"), FOnClicked::CreateSPLambda(this, [this]() { Zoom(1.0f / 1.2f); return FReply::Handled(); }))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(44.0f)
				.HAlign(HAlign_Center)
				[
					SNew(STextBlock).Text(this, &SStateGraphUX::GetZoomText)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				Private::MakeToolbarButton("UX.GraphZoomIn", FText::FromString(TEXT("+")), LOCTEXT("ZoomInTip", "Zoom in"), FOnClicked::CreateSPLambda(this, [this]() { Zoom(1.2f); return FReply::Handled(); }))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.0f, 0.0f, 0.0f, 0.0f)
			[
				Private::MakeToolbarButton("UX.GraphArrange", LOCTEXT("Arrange", "Arrange"), LOCTEXT("ArrangeTip", "Reoptimize the whole graph. Unlike transition edits, this may move states."), FOnClicked::CreateSPLambda(this, [this]()
				{
					if (const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel())
					{
						bFramedOnce = false;
						Graph->Rearrange(ViewModel.ToSharedRef());
						Rebuild();
					}
					return FReply::Handled();
				}))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				Private::MakeToolbarButton("UX.GraphFit", LOCTEXT("Fit", "Fit"), LOCTEXT("FitTip", "Fit the whole graph (F). Re-enables automatic framing."), FOnClicked::CreateSPLambda(this, [this]()
				{
					FitAll();
					return FReply::Handled();
				}))
			]
		];
}

TSharedRef<SWidget> SStateGraphUX::MakeFooter()
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
		.Padding(FMargin(8.0f, 3.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.AddMetaData<FTagMetaData>(FTagMetaData("UX.GraphSummary"))
				.Text(this, &SStateGraphUX::GetSummaryText)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity(FStyle::Color("TextDim"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("Hints", "Right-drag or Ctrl+drag to pan {0} Drag a header to connect {0} Double-click to frame {0} F to fit"), MakeGlyph(0x00B7)))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity(FStyle::Color("TextFaint"))
			]
		];
}

FText SStateGraphUX::GetSummaryText() const
{
	if (const UStateTreeState* Source = PendingConnectSource.Get())
	{
		return FText::Format(LOCTEXT("ConnectStatus", "Connect from {0} \u2014 select a target and press Enter {1} Esc to cancel"), FText::FromName(Source->Name), MakeGlyph(0x00B7));
	}
	if (!Binding.IsValid() || !Binding->GetViewModel().IsValid())
	{
		return LOCTEXT("NoStateTree", "Open a State Tree in this workspace to see it here.");
	}

	const FText Dot = MakeGlyph(0x00B7);
	FText Summary = FText::Format(LOCTEXT("Summary", "{0} {0}|plural(one=state,other=states) {1} {2} {2}|plural(one=transition,other=transitions)"), Graph->StateCount, Dot, Graph->TransitionCount);
	if (Graph->UnresolvedCount > 0)
	{
		Summary = FText::Format(LOCTEXT("SummaryUnresolved", "{0} {1} {2} unresolved"), Summary, Dot, Graph->UnresolvedCount);
	}
	if (Graph->HiddenCount > 0)
	{
		Summary = FText::Format(LOCTEXT("SummaryHidden", "{0} {1} {2} hidden by filters"), Summary, Dot, Graph->HiddenCount);
	}
	return FText::Format(LOCTEXT("SummaryTail", "{0} {1} Nested hierarchy {1} Stable layout"), Summary, Dot);
}

TSharedRef<SWidget> SStateGraphUX::MakeFiltersMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);
	MenuBuilder.BeginSection(NAME_None, LOCTEXT("FiltersHeading", "Show transitions leaving"));
	for (const TPair<FName, FText>& Kind : Private::GetFilterKinds())
	{
		const FName Key = Kind.Key;
		const bool bConduit = Key == FName("Conduit");
		const FText Label = FText::Format(LOCTEXT("FilterRow", "{0} ({1})"), Kind.Value, Graph->FilterCounts.FindRef(Key));
		MenuBuilder.AddMenuEntry(Label, bConduit ? NotInUAFTip(LOCTEXT("NoConduitsWhy", "a conduit only routes transitions.")) : FText::GetEmpty(), FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSPLambda(this, [this, Key]() { SetKindHidden(Key, !Graph->HiddenKinds.Contains(Key)); }),
				FCanExecuteAction::CreateLambda([bConduit]() { return !bConduit; }),
				FIsActionChecked::CreateSPLambda(this, [this, Key, bConduit]() { return !bConduit && !Graph->HiddenKinds.Contains(Key); })),
			NAME_None, EUserInterfaceActionType::ToggleButton);
	}
	MenuBuilder.AddSeparator();
	MenuBuilder.AddMenuEntry(LOCTEXT("ShowAll", "Show all"), FText::GetEmpty(), FSlateIcon(), FUIAction(
		FExecuteAction::CreateSPLambda(this, [this]()
		{
			Graph->HiddenKinds.Reset();
			SaveFilters();
		}),
		FCanExecuteAction::CreateSPLambda(this, [this]() { return !Graph->HiddenKinds.IsEmpty(); })));
	MenuBuilder.AddMenuEntry(LOCTEXT("HideAll", "Hide all"), FText::GetEmpty(), FSlateIcon(), FUIAction(
		FExecuteAction::CreateSPLambda(this, [this]()
		{
			Graph->HiddenKinds = { FName("State"), FName("Group") };
			SaveFilters();
		}),
		FCanExecuteAction::CreateSPLambda(this, [this]() { return Graph->HiddenKinds.Num() < 2; })));
	MenuBuilder.EndSection();
	return MenuBuilder.MakeWidget();
}

FText SStateGraphUX::GetFiltersLabel() const
{
	const int32 Hidden = Graph->HiddenKinds.Num();
	return Hidden == 0 ? LOCTEXT("Filters", "Filters") : FText::Format(LOCTEXT("FilterCount", "{0} {0}|plural(one=filter,other=filters)"), Hidden);
}

void SStateGraphUX::SetKindHidden(FName Kind, bool bHidden)
{
	if (bHidden)
	{
		Graph->HiddenKinds.Add(Kind);
	}
	else
	{
		Graph->HiddenKinds.Remove(Kind);
	}
	SaveFilters();
}

void SStateGraphUX::SaveFilters()
{
	UUAFSandboxStateTreeUXSettings::Get().HiddenKinds = Graph->HiddenKinds.Array();
	UUAFSandboxStateTreeUXSettings::Get().Save();
	// The layout holds still: hiding wires only reroutes the ones still shown
	Rebuild();
}

FText SStateGraphUX::GetZoomText() const
{
	if (!GraphEditor.IsValid())
	{
		return FText::GetEmpty();
	}
	FVector2f Location;
	float ZoomAmount = 1.0f;
	GraphEditor->GetViewLocation(Location, ZoomAmount);
	return FText::Format(LOCTEXT("ZoomPercent", "{0}%"), FMath::RoundToInt32(ZoomAmount * 100.0f));
}

void SStateGraphUX::Zoom(float Factor)
{
	FVector2f Location;
	float ZoomAmount = 1.0f;
	GraphEditor->GetViewLocation(Location, ZoomAmount);
	GraphEditor->SetViewLocation(Location, FMath::Clamp(ZoomAmount * Factor, Private::MinZoom, Private::MaxZoom));
}
}

#undef LOCTEXT_NAMESPACE
