// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SStateTreeUXGraphNode.h"

#include "StateTree.h"
#include "StateTreeUXBinding.h"
#include "GraphEditorDragDropAction.h"
#include "SGraphPanel.h"
#include "StateTreeState.h"
#include "StateTreeUXGraph.h"
#include "StateTreeUXGraphLayout.h"
#include "StateTreeViewModel.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateIconFinder.h"
#include "Types/ISlateMetaData.h"
#include "UAFSandboxStateTreeUXModel.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "UAFSandboxStateTreeUXWidgets.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SStateTreeUXGraphNode"

namespace UE::UAF::StateTreeUX
{
namespace Private
{
	FText GetGraphKindLabel(EStateKind Kind)
	{
		switch (Kind)
		{
		case EStateKind::Root:
			return LOCTEXT("KindRoot", "ROOT");
		case EStateKind::Group:
			return LOCTEXT("KindGroup", "GROUP");
		default:
			return LOCTEXT("KindState", "STATE");
		}
	}

	FLinearColor GetDepthSurface(int32 Depth)
	{
		static const FName Surfaces[] = { "GraphDepth0", "GraphDepth1", "GraphDepth2", "GraphDepth3" };
		return FStyle::Color(Surfaces[FMath::Clamp(Depth, 0, 3)]);
	}

	TSharedRef<SWidget> MakeKindLine(EStateKind Kind, const FText& Tag = FText())
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(SBorder)
				.BorderImage(FStyle::SolidBrush())
				.BorderBackgroundColor(GetKindColor(Kind))
				.Padding(0.0f)
				[
					SNew(SBox).WidthOverride(4.0f).HeightOverride(12.0f)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Tag.IsEmpty() ? GetGraphKindLabel(Kind) : FText::Format(LOCTEXT("KindWithTag", "{0} \u00b7 {1}"), GetGraphKindLabel(Kind), Tag))
				.Font(FStyle::Tracked(FCoreStyle::GetDefaultFontStyle("Regular", 7), 100))
				.ColorAndOpacity(Kind == EStateKind::Root ? FStyle::Color("GraphRootStroke") : GetKindColor(Kind))
			];
	}

	/** A logic chip as the design draws it: 16 high, icon at the left, the count right-aligned, width growing with its digits. */
	TSharedRef<SWidget> MakeChip(FName IconName, const FLinearColor& MarkColor, const FText& CountText, const FText& ToolTip, bool bGreyed = false)
	{
		const float Width = 22.0f + 6.0f * CountText.ToString().Len();
		return SNew(SBox)
			.WidthOverride(Width)
			.HeightOverride(16.0f)
			.ToolTipText(ToolTip)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					SNew(SBorder)
					.BorderImage(FStyle::RoundedBrush(3.0f))
					.BorderBackgroundColor(FStyle::Color("Input").CopyWithNewOpacity(0.8f))
				]
				+ SOverlay::Slot()
				[
					SNew(SImage)
					.Image(FStyle::RoundedOutlineBrush(3.0f, FStyle::Color("BorderCard"), 1.0f))
				]
				+ SOverlay::Slot()
				.Padding(FMargin(3.0f, 0.0f, 5.0f, 0.0f))
				[
					SNew(SHorizontalBox)
					.RenderOpacity(bGreyed ? 0.45f : 1.0f)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						MakeIcon(IconName, 11.0f, MarkColor)
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(CountText).Font(FCoreStyle::GetDefaultFontStyle("Bold", 8)).ColorAndOpacity(FStyle::Color("Text"))
					]
				]
			];
	}

	/** "On Enter - 2 on Idle:" then each name numbered, as the design's chip tooltips read. */
	FText MakeChipToolTip(const FText& Label, const FText& StateName, const TArray<FText>& Names)
	{
		TArray<FText> Lines;
		Lines.Add(FText::Format(LOCTEXT("ChipHead", "{0} \u2014 {1} on {2}:"), Label, Names.Num(), StateName));
		for (int32 Index = 0; Index < Names.Num(); ++Index)
		{
			Lines.Add(FText::Format(LOCTEXT("ChipLine", "{0}. {1}"), Index + 1, Names[Index]));
		}
		return FText::Join(FText::FromString(TEXT("\n")), Lines);
	}
}

void SStateTreeUXGraphNode::Construct(const FArguments& InArgs, UUAFSandboxStateTreeUXGraphNode* InNode)
{
	GraphNode = InNode;
	SetCursor(EMouseCursor::Default);
	UpdateGraphNode();
}

UUAFSandboxStateTreeUXGraphNode* SStateTreeUXGraphNode::GetStateNode() const
{
	return CastChecked<UUAFSandboxStateTreeUXGraphNode>(GraphNode);
}

void SStateTreeUXGraphNode::UpdateGraphNode()
{
	InputPins.Empty();
	OutputPins.Empty();
	RightNodeBox.Reset();
	LeftNodeBox.Reset();

	UUAFSandboxStateTreeUXGraphNode* Node = GetStateNode();
	if (const UStateTreeState* State = Node->State.Get())
	{
		AddMetadata(MakeShared<FTagMetaData>(*FString::Printf(TEXT("UX.GraphCard.%s"), *State->Name.ToString())));

		// The card names where it sits; transitions with nowhere to draw (D-08 A) are listed under it
		TArray<FText> Lines;
		Lines.Add(GetStatePath(*State));
		if (Node->SucceededCount > 0)
		{
			Lines.Add(FText::Format(LOCTEXT("ToSucceeded", "+{0} to Succeeded"), Node->SucceededCount));
		}
		if (Node->FailedCount > 0)
		{
			Lines.Add(FText::Format(LOCTEXT("ToFailed", "+{0} to Failed"), Node->FailedCount));
		}
		if (Node->DanglingCount > 0)
		{
			Lines.Add(FText::Format(LOCTEXT("Dangling", "{0} {0}|plural(one=transition,other=transitions) with no target \u2014 choose one in Details"), Node->DanglingCount));
		}
		SetToolTipText(FText::Join(FText::FromString(TEXT("\n")), Lines));
	}

	const UStateTreeState* CardState = Node->State.Get();
	GetOrAddSlot(ENodeZone::Center)
	.HAlign(HAlign_Fill)
	.VAlign(VAlign_Fill)
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetNoBrush())
		.Padding(0.0f)
		.ColorAndOpacity(FLinearColor(1.0f, 1.0f, 1.0f, CardState && !CardState->bEnabled ? DisabledOpacity : 1.0f))
		[
			Node->bContainer ? MakeContainerCard() : MakeLeafCard()
		]
	];
	CreatePinWidgets();
}

TSharedRef<SWidget> SStateTreeUXGraphNode::MakeLeafCard()
{
	UUAFSandboxStateTreeUXGraphNode* Node = GetStateNode();
	const UStateTreeState* State = Node->State.Get();
	const EStateKind Kind = State ? GetStateKind(*State) : EStateKind::State;

	TSharedRef<SWidget> AssetTile = SNullWidget::NullWidget;
	FAnimationTaskInfo AnimationTask;
	if (State && FindAnimationTask(*State, AnimationTask) && AnimationTask.Asset)
	{
		const UStateTree* StateTree = State->GetTypedOuter<UStateTree>();
		AssetTile = MakeAssetGestures(AnimationTask.Asset, FStateTreeUXBinding::FindWorkspaceEditor(StateTree),
			SNew(SBox)
			.WidthOverride(36.0f)
			.HeightOverride(36.0f)
			.ToolTipText(FText::Format(LOCTEXT("AssetTip", "{0}\n{1}\nDouble-click to open it"), FText::FromString(AnimationTask.Asset->GetName()), AnimationTask.Asset->GetClass()->GetDisplayNameText()))
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					SNew(SBorder)
					.BorderImage(FStyle::RoundedBrush(5.0f))
					.BorderBackgroundColor(FStyle::Color("GraphTile").CopyWithNewOpacity(0.72f))
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(SImage)
						.Image(FStyle::AssetIcon(AnimationTask.Asset, true))
						.DesiredSizeOverride(FVector2D(26.0f, 26.0f))
					]
				]
				+ SOverlay::Slot()
				[
					SNew(SImage)
					.Image(FStyle::RoundedOutlineBrush(5.0f, FStyle::Color("GraphTileEdge"), 1.0f))
				]
			], nullptr, 5.0f);
	}

	// The design's fixed rows (StateGraphPanel.vue): kind line at 12, the name under the asset tile on a 56 baseline,
	// chips at 62..78, the divider at 80, then the foot; a name too long for the card ends in an ellipsis
	const double Width = Node->Size.X;
	const double Header = GraphLayout::LeafHeaderHeight;
	return SNew(SBox)
		.WidthOverride(Width)
		.HeightOverride(Node->Size.Y)
		[
			SNew(SBorder)
			.BorderImage(FStyle::RoundedBrush(6.0f))
			.BorderBackgroundColor(this, &SStateTreeUXGraphNode::GetStrokeColor)
			.Padding(this, &SStateTreeUXGraphNode::GetStrokePadding)
			[
				SNew(SBorder)
				.BorderImage(FStyle::RoundedBrush(6.0f))
				.BorderBackgroundColor(this, &SStateTreeUXGraphNode::GetFillColor)
				.Padding(0.0f)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					.VAlign(VAlign_Top)
					[
						SNew(SBox)
						.HeightOverride(Header)
						[
							SNew(SBorder)
							.BorderImage(FStyle::RoundedTopBrush())
							.BorderBackgroundColor(this, &SStateTreeUXGraphNode::GetLeafHeaderColor)
						]
					]
					+ SOverlay::Slot()
					.VAlign(VAlign_Top)
					.Padding(0.0f, Header, 0.0f, 0.0f)
					[
						SNew(SBox)
						.HeightOverride(1.0f)
						[
							SNew(SBorder)
							.BorderImage(FStyle::SolidBrush())
							.BorderBackgroundColor(GetKindColor(Kind).CopyWithNewOpacity(0.25f))
						]
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Top)
					.Padding(10.0f, 11.0f, 0.0f, 0.0f)
					[
						Private::MakeKindLine(Kind, State ? GetStateTypeTag(*State) : FText())
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Top)
					.Padding(12.0f, 42.0f, 12.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(State ? FText::FromName(State->Name) : FText::GetEmpty())
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
						.ColorAndOpacity(FStyle::Color("Text"))
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Top)
					.Padding(12.0f, 62.0f, 0.0f, 0.0f)
					[
						MakeLogicBadges()
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Top)
					[
						SAssignNew(HeaderPinSlot, SBox)
						.HeightOverride(Header)
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Top)
					.Padding(0.0f, 6.0f, 8.0f, 0.0f)
					[
						AssetTile
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Top)
					.Padding(12.0f, Header + 13.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(FText::Format(LOCTEXT("InOut", "{0} in {1} {2} out"), Node->InCount, MakeGlyph(0x00B7), Node->OutCount))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 7))
						.ColorAndOpacity(FStyle::Color("GraphFoot"))
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Top)
					.Padding(0.0f, Header + 6.0f, 8.0f, 0.0f)
					[
						MakeSelfBadge()
					]
				]
			]
		];
}

TSharedRef<SWidget> SStateTreeUXGraphNode::MakeContainerCard()
{
	UUAFSandboxStateTreeUXGraphNode* Node = GetStateNode();
	const UStateTreeState* State = Node->State.Get();
	const EStateKind Kind = State ? GetStateKind(*State) : EStateKind::Group;
	const int32 ChildCount = State ? State->Children.Num() : 0;

	return SNew(SBox)
		.WidthOverride(Node->Size.X)
		.HeightOverride(Node->Size.Y)
		[
			// The outline is its own layer over the card, so it shows whatever the fill and header draw beneath it
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SBorder)
				.BorderImage(FStyle::RoundedBrush(9.0f))
				.BorderBackgroundColor(this, &SStateTreeUXGraphNode::GetFillColor)
				.Padding(0.0f)
				.VAlign(VAlign_Top)
				[
					SNew(SOverlay)
					// The header band and its divider, tinted with the kind's colour as in the design
					+ SOverlay::Slot()
					.VAlign(VAlign_Top)
					[
						SNew(SBox)
						.HeightOverride(GraphLayout::ContainerHeaderHeight)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.FillHeight(1.0f)
							[
								SNew(SBorder)
								.BorderImage(FStyle::RoundedTopBrush())
								.BorderBackgroundColor(this, &SStateTreeUXGraphNode::GetHeaderColor)
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SNew(SBox)
								.HeightOverride(1.0f)
								[
									SNew(SBorder)
									.BorderImage(FStyle::SolidBrush())
									.BorderBackgroundColor(this, &SStateTreeUXGraphNode::GetDividerColor)
								]
							]
						]
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Top)
					.Padding(14.0f, 12.0f, 0.0f, 0.0f)
					[
						Private::MakeKindLine(Kind, State ? GetStateTypeTag(*State) : FText())
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Top)
					.Padding(14.0f, 22.0f, 14.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(State ? FText::FromName(State->Name) : FText::GetEmpty())
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
						.ColorAndOpacity(FStyle::Color("Text"))
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Top)
					.Padding(14.0f, 42.0f, 0.0f, 0.0f)
					[
						MakeLogicBadges()
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Top)
					.Padding(0.0f, 41.0f, 8.0f, 0.0f)
					[
						MakeSelfBadge()
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Left)
					.VAlign(VAlign_Top)
					.Padding(14.0f, GraphLayout::ContainerHeaderHeight - 10.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(FText::Format(LOCTEXT("ContainerFoot", "{0} child states {1} {2} in {1} {3} out"), ChildCount, MakeGlyph(0x00B7), Node->InCount, Node->OutCount))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 7))
						.ColorAndOpacity(FStyle::Color("GraphFoot"))
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Top)
					[
						SAssignNew(HeaderPinSlot, SBox)
						.HeightOverride(GraphLayout::ContainerHeaderHeight)
					]
				]
			]
			+ SOverlay::Slot()
			[
				SNew(SImage)
				.Visibility(EVisibility::HitTestInvisible)
				.Image_Lambda([this]() { return FStyle::RoundedOutlineBrush(9.0f, GetStrokeColor().GetSpecifiedColor(), IsSelected() ? 2.5f : 1.5f); })
			]
		];
}

TSharedRef<SWidget> SStateTreeUXGraphNode::MakeLogicBadges() const
{
	// Own logic only: the graph shows nesting, so what a state inherits is not repeated on it
	const UStateTreeState* State = GetStateNode()->State.Get();
	TSharedRef<SHorizontalBox> Badges = SNew(SHorizontalBox);
	if (State == nullptr)
	{
		return Badges;
	}

	const FText StateName = FText::FromName(State->Name);
	const EStateKind Kind = GetStateKind(*State);
	FAnimationTaskInfo AnimationTask;
	if (FindAnimationTask(*State, AnimationTask) && !AnimationTask.ModifierNames.IsEmpty())
	{
		Badges->AddSlot().AutoWidth().Padding(0.0f, 0.0f, 3.0f, 0.0f)[Private::MakeChip("propMods", FStyle::Color("Group"), FText::AsNumber(AnimationTask.ModifierNames.Num()),
			Private::MakeChipToolTip(LOCTEXT("ModifiersLabel", "Modifiers"), StateName, AnimationTask.ModifierNames))];
	}
	else if (Kind != EStateKind::State)
	{
		// Per D-13 A: a Group's or the Root's own modifiers are in the design but not in UAF, so the chip is greyed, never hidden
		Badges->AddSlot().AutoWidth().Padding(0.0f, 0.0f, 3.0f, 0.0f)[Private::MakeChip("propMods", FStyle::Color("Group"), MakeGlyph(0x2014),
			NotInUAFTip(LOCTEXT("GroupModifiersWhy", "Groups and the Root hold no pose modifiers of their own.")), true)];
	}

	// Each phase counts only its own tasks; tasks that run in every phase get one chip of their own, shown only when used
	TArray<FText> PhaseNames[5];
	const TSharedPtr<FStateTreeViewModel> ViewModel = Cast<UUAFSandboxStateTreeUXGraph>(GraphNode->GetGraph()) ? Cast<UUAFSandboxStateTreeUXGraph>(GraphNode->GetGraph())->GetViewModel() : nullptr;
	for (const FLogicalTask& Task : GetLogicalTasks(*State))
	{
		PhaseNames[static_cast<int32>(Task.Phase)].Add(ViewModel.IsValid() ? GetNodeText(*ViewModel, *Task.Node) : FText::GetEmpty());
	}
	struct FPhaseChip
	{
		ETaskPhase Phase;
		FName Icon;
	};
	const FPhaseChip PhaseChips[] = {
		{ ETaskPhase::OnEnter, "propEnter" },
		{ ETaskPhase::OnUpdate, "propUpdate" },
		{ ETaskPhase::OnCompleted, "check" },
		{ ETaskPhase::OnExit, "propExit" },
		{ ETaskPhase::EveryPhase, "task" },
	};
	for (const FPhaseChip& Chip : PhaseChips)
	{
		const TArray<FText>& Names = PhaseNames[static_cast<int32>(Chip.Phase)];
		if (!Names.IsEmpty())
		{
			Badges->AddSlot().AutoWidth().Padding(0.0f, 0.0f, 3.0f, 0.0f)[Private::MakeChip(Chip.Icon, FStyle::Color("Task"), FText::AsNumber(Names.Num()),
				Private::MakeChipToolTip(GetPhaseLabel(Chip.Phase), StateName, Names))];
		}
	}
	return Badges;
}

TSharedRef<SWidget> SStateTreeUXGraphNode::MakeSelfBadge() const
{
	const int32 SelfCount = GetStateNode()->SelfCount;
	if (SelfCount == 0)
	{
		return SNullWidget::NullWidget;
	}

	return SNew(SBorder)
		.BorderImage(FStyle::RoundedBrush(3.0f))
		.BorderBackgroundColor(FStyle::Color("GraphTile").CopyWithNewOpacity(0.72f))
		.Padding(FMargin(4.0f, 1.0f))
		.ToolTipText(FText::Format(LOCTEXT("SelfTip", "{0} {0}|plural(one=transition,other=transitions) back into this state"), SelfCount))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				MakeIcon("reenter", 12.0f, FStyle::Color("GraphSelfIcon"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(3.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock).Text(FText::AsNumber(SelfCount)).Font(FCoreStyle::GetDefaultFontStyle("Bold", 8)).ColorAndOpacity(FStyle::Color("Text"))
			]
		];
}

void SStateTreeUXGraphNode::CreatePinWidgets()
{
	if (UEdGraphPin* ConnectPin = GetStateNode()->GetConnectPin())
	{
		AddPin(SNew(SStateTreeUXGraphPin, ConnectPin));
	}
}

void SStateTreeUXGraphNode::AddPin(const TSharedRef<SGraphPin>& PinToAdd)
{
	PinToAdd->SetOwner(SharedThis(this));
	if (HeaderPinSlot.IsValid())
	{
		HeaderPinSlot->SetContent(PinToAdd);
	}
	OutputPins.Add(PinToAdd);
}

void SStateTreeUXGraphNode::MoveTo(const FVector2f& NewPosition, FNodeSet& NodeFilter, bool bMarkDirty)
{
	// Positions come from the layout; a dragged card stays where the layout put it
}

int32 SStateTreeUXGraphNode::GetSortDepth() const
{
	// Containers draw behind leaves, and an inner container above the one around it
	const UUAFSandboxStateTreeUXGraphNode* Node = GetStateNode();
	return Node->bContainer ? -100 + Node->Depth : 0;
}

void SStateTreeUXGraphNode::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	SGraphNode::OnDragEnter(MyGeometry, DragDropEvent);
	if (const TSharedPtr<FGraphEditorDragDropAction> ConnectionOp = DragDropEvent.GetOperationAs<FGraphEditorDragDropAction>())
	{
		ConnectionOp->SetHoveredPin(GetStateNode()->GetConnectPin());
	}
}

FReply SStateTreeUXGraphNode::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	const TSharedPtr<FGraphEditorDragDropAction> ConnectionOp = DragDropEvent.GetOperationAs<FGraphEditorDragDropAction>();
	if (!ConnectionOp.IsValid())
	{
		return SGraphNode::OnDrop(MyGeometry, DragDropEvent);
	}

	ConnectionOp->SetHoveredPin(GetStateNode()->GetConnectPin());
	const FVector2f GraphPosition = NodeCoordToGraphCoord(MyGeometry.AbsoluteToLocal(DragDropEvent.GetScreenSpacePosition()));
	return ConnectionOp->DroppedOnPin(DragDropEvent.GetScreenSpacePosition(), GraphPosition);
}

bool SStateTreeUXGraphNode::CanBeSelected(const FVector2f& MousePositionInNode) const
{
	const UUAFSandboxStateTreeUXGraphNode* Node = GetStateNode();
	if (!Node->bContainer)
	{
		return true;
	}
	constexpr float EdgeBand = 6.0f;
	const FVector2f Size(Node->Size);
	return MousePositionInNode.Y <= GraphLayout::ContainerHeaderHeight
		|| MousePositionInNode.X <= EdgeBand || MousePositionInNode.X >= Size.X - EdgeBand
		|| MousePositionInNode.Y >= Size.Y - EdgeBand;
}

FVector2f SStateTreeUXGraphNode::GetDesiredSizeForMarquee2f() const
{
	const UUAFSandboxStateTreeUXGraphNode* Node = GetStateNode();
	return Node->bContainer ? FVector2f(Node->Size.X, GraphLayout::ContainerHeaderHeight) : SGraphNode::GetDesiredSizeForMarquee2f();
}

FReply SStateTreeUXGraphNode::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	bPointerOnContainerEdge = CanBeSelected(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	return SGraphNode::OnMouseMove(MyGeometry, MouseEvent);
}

void SStateTreeUXGraphNode::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SGraphNode::OnMouseLeave(MouseEvent);
	bPointerOnContainerEdge = false;
}

bool SStateTreeUXGraphNode::IsHoverShown() const
{
	// A container lights up only from its header or edge, not while the pointer crosses its body to a child
	return IsHovered() && (!GetStateNode()->bContainer || bPointerOnContainerEdge);
}

bool SStateTreeUXGraphNode::IsSelected() const
{
	const TSharedPtr<SGraphPanel> Panel = GetOwnerPanel();
	return Panel.IsValid() && Panel->SelectionManager.IsNodeSelected(GraphNode);
}

bool SStateTreeUXGraphNode::IsFocused() const
{
	const UUAFSandboxStateTreeUXGraph* Graph = Cast<UUAFSandboxStateTreeUXGraph>(GraphNode->GetGraph());
	const TSharedPtr<FStateTreeViewModel> ViewModel = Graph ? Graph->GetViewModel() : nullptr;
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	return ViewModel.IsValid() && ViewModel->GetViewState() == GetStateNode()->State.Get();
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
}

FSlateColor SStateTreeUXGraphNode::GetStrokeColor() const
{
	if (IsSelected())
	{
		return FStyle::Color("SelectRing");
	}
	if (IsFocused())
	{
		return FStyle::Color("Focus");
	}
	const UUAFSandboxStateTreeUXGraphNode* Node = GetStateNode();
	const UStateTreeState* State = Node->State.Get();
	if (IsHoverShown())
	{
		// A hovered container shows its own colour at full strength; a hovered card goes light
		return Node->bContainer && State ? GetKindColor(GetStateKind(*State)) : FStyle::Color("GraphHover");
	}
	if (!Node->bContainer || State == nullptr)
	{
		return FStyle::Color("GraphStroke");
	}
	if (GetStateKind(*State) == EStateKind::Root)
	{
		return FStyle::Color("GraphRootStroke");
	}
	// The outline sits on the box around this one
	return FStyle::Blend(Private::GetDepthSurface(Node->Depth - 1), GetKindColor(GetStateKind(*State)), 0.55f);
}

FSlateColor SStateTreeUXGraphNode::GetHeaderColor() const
{
	const UUAFSandboxStateTreeUXGraphNode* Node = GetStateNode();
	const UStateTreeState* State = Node->State.Get();
	const FLinearColor Surface = Private::GetDepthSurface(Node->Depth);
	if (IsSelected())
	{
		return FStyle::Blend(Surface, FStyle::Color("SelectRing"), 0.2f);
	}
	return FStyle::Blend(Surface, State ? GetKindColor(GetStateKind(*State)) : FStyle::Color("Group"), 0.1f);
}

FMargin SStateTreeUXGraphNode::GetStrokePadding() const
{
	// The design's strokes: 1.2 at rest, 2 hovered or focused, 2.5 selected
	return FMargin(IsSelected() ? 2.5f : (IsHoverShown() || IsFocused()) ? 2.0f : 1.2f);
}

FSlateColor SStateTreeUXGraphNode::GetLeafHeaderColor() const
{
	const UStateTreeState* State = GetStateNode()->State.Get();
	if (IsSelected())
	{
		return FStyle::Color("SelectRing").CopyWithNewOpacity(0.2f);
	}
	return (State ? GetKindColor(GetStateKind(*State)) : FStyle::Color("State")).CopyWithNewOpacity(0.1f);
}

FSlateColor SStateTreeUXGraphNode::GetDividerColor() const
{
	const UUAFSandboxStateTreeUXGraphNode* Node = GetStateNode();
	const UStateTreeState* State = Node->State.Get();
	return FStyle::Blend(Private::GetDepthSurface(Node->Depth), State ? GetKindColor(GetStateKind(*State)) : FStyle::Color("Group"), 0.25f);
}

FSlateColor SStateTreeUXGraphNode::GetFillColor() const
{
	// A selected container keeps its body; its outline and header carry the selection
	const UUAFSandboxStateTreeUXGraphNode* Node = GetStateNode();
	if (IsSelected() && !Node->bContainer)
	{
		return FStyle::Color("GraphSelectBg");
	}
	return Node->bContainer ? Private::GetDepthSurface(Node->Depth) : FStyle::Color("GraphCard");
}

void SStateTreeUXGraphPin::Construct(const FArguments& InArgs, UEdGraphPin* InPin)
{
	bShowLabel = false;
	GraphPinObj = InPin;
	check(GraphPinObj != nullptr);

	SBorder::Construct(SBorder::FArguments()
		.BorderImage(FStyle::SolidBrush())
		.BorderBackgroundColor(this, &SStateTreeUXGraphPin::GetHoverTint)
		.OnMouseButtonDown(this, &SStateTreeUXGraphPin::OnPinMouseDown)
		.Cursor(EMouseCursor::Crosshairs)
		.Padding(0.0f));
	AddMetadata(MakeShared<FTagMetaData>("UX.GraphHeader"));
	SetToolTipText(FText::Format(LOCTEXT("HeaderTip", "Click to select {0} Drag to connect {0} Double-click to frame"), MakeGlyph(0x00B7)));
}

TSharedRef<SWidget> SStateTreeUXGraphPin::GetDefaultValueWidget()
{
	return SNullWidget::NullWidget;
}

FReply SStateTreeUXGraphPin::OnPinMouseDown(const FGeometry& SenderGeometry, const FPointerEvent& MouseEvent)
{
	// The header is also where a card is clicked, so a press selects it before any drag begins
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const TSharedPtr<SGraphNode> OwnerNode = OwnerNodePtr.Pin();
		const TSharedPtr<SGraphPanel> Panel = OwnerNode.IsValid() ? OwnerNode->GetOwnerPanel() : nullptr;
		if (Panel.IsValid())
		{
			Panel->SelectionManager.ClickedOnNode(GraphPinObj->GetOwningNode(), MouseEvent);
		}
	}
	return SGraphPin::OnPinMouseDown(SenderGeometry, MouseEvent);
}

FSlateColor SStateTreeUXGraphPin::GetHoverTint() const
{
	if (!IsHovered())
	{
		return FLinearColor::Transparent;
	}
	// Over the header's own 10% tint, 12% more of the kind colour makes the design's 22%
	const UUAFSandboxStateTreeUXGraphNode* Node = GraphPinObj ? Cast<UUAFSandboxStateTreeUXGraphNode>(GraphPinObj->GetOwningNode()) : nullptr;
	const UStateTreeState* State = Node ? Node->State.Get() : nullptr;
	return (State ? GetKindColor(GetStateKind(*State)) : FStyle::Color("State")).CopyWithNewOpacity(0.12f);
}
}

#undef LOCTEXT_NAMESPACE
