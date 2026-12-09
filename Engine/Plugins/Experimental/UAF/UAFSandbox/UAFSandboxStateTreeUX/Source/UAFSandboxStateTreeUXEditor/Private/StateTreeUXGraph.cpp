// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateTreeUXGraph.h"

#include "Logging/LogMacros.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SStateTreeUXGraphNode.h"
#include "StateTreeEditorData.h"
#include "StateTreeState.h"
#include "StateTreeUXConnectionDrawingPolicy.h"
#include "StateTreeUXGraphLayout.h"
#include "StateTreeUXWireGeometry.h"
#include "StateTreeUXWireRouter.h"
#include "StateTreeViewModel.h"
#include "UAFSandboxStateTreeUXEdits.h"
#include "UAFSandboxStateTreeUXModel.h"
#include "UAFSandboxStateTreeUXWidgets.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StateTreeUXGraph)

#define LOCTEXT_NAMESPACE "StateTreeUXGraph"

namespace UE::UAF::StateTreeUX::GraphPrivate
{
	const UStateTreeState* GetNextSibling(const UStateTreeState& State, bool bSelectableOnly)
	{
		if (State.Parent == nullptr)
		{
			return nullptr;
		}
		const TArray<TObjectPtr<UStateTreeState>>& Siblings = State.Parent->Children;
		for (int32 Index = Siblings.IndexOfByKey(&State) + 1; Index > 0 && Index < Siblings.Num(); ++Index)
		{
			const UStateTreeState* Sibling = Siblings[Index];
			if (Sibling && (!bSelectableOnly || Sibling->bEnabled))
			{
				return Sibling;
			}
		}
		return nullptr;
	}

	/** Where a transition lands: its target state, or for Next / Parent links the state they stand for. */
	const UStateTreeState* ResolveTarget(const FStateTreeViewModel& ViewModel, const UStateTreeState& Source, const FStateTreeTransition& Transition)
	{
		switch (Transition.State.LinkType)
		{
		case EStateTreeTransitionType::GotoState:
			return ViewModel.GetStateByID(Transition.State.ID);
		case EStateTreeTransitionType::NextState:
			return GetNextSibling(Source, false);
		case EStateTreeTransitionType::NextSelectableState:
			return GetNextSibling(Source, true);
		case EStateTreeTransitionType::Parent:
			return Source.Parent;
		case EStateTreeTransitionType::NextParent:
			return Source.Parent ? GetNextSibling(*Source.Parent, false) : nullptr;
		case EStateTreeTransitionType::NextSelectableParent:
			return Source.Parent ? GetNextSibling(*Source.Parent, true) : nullptr;
		default:
			return nullptr;
		}
	}

	/** Every state, parents before children and siblings in order: the order the design's model walks the tree. */
	void CollectTreeOrder(const UStateTreeState& State, TArray<const UStateTreeState*>& OutStates)
	{
		OutStates.Add(&State);
		for (const UStateTreeState* Child : State.Children)
		{
			if (Child)
			{
				CollectTreeOrder(*Child, OutStates);
			}
		}
	}
}

const FName UUAFSandboxStateTreeUXGraphNode::ConnectPinName("Connect");

void UUAFSandboxStateTreeUXGraphNode::AllocateDefaultPins()
{
	CreatePin(EGPD_Output, NAME_None, ConnectPinName);
}

FText UUAFSandboxStateTreeUXGraphNode::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	const UStateTreeState* StateObject = State.Get();
	return StateObject ? FText::FromName(StateObject->Name) : FText::GetEmpty();
}

TSharedPtr<SGraphNode> UUAFSandboxStateTreeUXGraphNode::CreateVisualWidget()
{
	return SNew(UE::UAF::StateTreeUX::SStateTreeUXGraphNode, this);
}

UEdGraphPin* UUAFSandboxStateTreeUXGraphNode::GetConnectPin() const
{
	return FindPin(ConnectPinName);
}

void UUAFSandboxStateTreeUXGraph::Rebuild(const TSharedRef<FStateTreeViewModel>& InViewModel)
{
	RebuildGraph(InViewModel, false);
}

void UUAFSandboxStateTreeUXGraph::Rearrange(const TSharedRef<FStateTreeViewModel>& InViewModel)
{
	RebuildGraph(InViewModel, true);
}

void UUAFSandboxStateTreeUXGraph::ForgetLayout()
{
	LayoutTreeData.Reset();
	LayoutHierarchy.Reset();
	LayoutCards.Reset();
	LayoutPlacements.Reset();
	LayoutRoutes.Reset();
}

void UUAFSandboxStateTreeUXGraph::RebuildGraph(const TSharedRef<FStateTreeViewModel>& InViewModel, bool bFromScratch)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(StateTreeUX_Graph_Rebuild);
	using namespace UE::UAF::StateTreeUX;
	WeakViewModel = InViewModel;
	Schema = UUAFSandboxStateTreeUXGraphSchema::StaticClass();

	Nodes.Reset();
	Wires.Reset();
	HoveredWire = INDEX_NONE;
	HoveredPip = INDEX_NONE;
	StateCount = 0;
	TransitionCount = 0;
	UnresolvedCount = 0;
	HiddenCount = 0;
	FilterCounts.Reset();

	TArray<TWeakObjectPtr<UStateTreeState>> WeakRoots;
	InViewModel->GetSubTrees(WeakRoots);
	TArray<UStateTreeState*> Roots;
	TArray<const UStateTreeState*> TreeOrder;
	for (const TWeakObjectPtr<UStateTreeState>& WeakRoot : WeakRoots)
	{
		if (UStateTreeState* Root = WeakRoot.Get())
		{
			Roots.Add(Root);
			GraphPrivate::CollectTreeOrder(*Root, TreeOrder);
		}
	}

	TArray<FStateTreeUXGraphHierarchyEntry> Hierarchy;
	Hierarchy.Reserve(TreeOrder.Num());
	for (const UStateTreeState* StateObject : TreeOrder)
	{
		FStateTreeUXGraphHierarchyEntry& Entry = Hierarchy.AddDefaulted_GetRef();
		Entry.ID = StateObject->ID;
		Entry.ParentID = StateObject->Parent ? StateObject->Parent->ID : FGuid();
		Entry.LeafWidth = GraphLayout::HasChildren(*StateObject) ? 0.0 : GraphLayout::GetLeafWidth(*StateObject);
	}

	// A different asset in front is a different picture: nothing of the last one's layout carries over
	const UStateTreeEditorData* TreeData = InViewModel->GetStateTreeEditorData();
	if (bFromScratch || LayoutTreeData.Get() != TreeData)
	{
		ForgetLayout();
	}

	// An unchanged hierarchy never reruns layout, so a transition edit cannot move a card
	TMap<const UStateTreeState*, GraphLayout::FCard> Cards;
	bool bHoldStill = !LayoutCards.IsEmpty() && LayoutHierarchy == Hierarchy;
	if (bHoldStill)
	{
		for (const UStateTreeState* StateObject : TreeOrder)
		{
			if (const GraphLayout::FCard* Card = LayoutCards.Find(StateObject->ID))
			{
				Cards.Add(StateObject, *Card);
			}
		}
		bHoldStill = Cards.Num() == TreeOrder.Num();
	}
	if (!bHoldStill)
	{
		Cards = GraphLayout::Compute(Roots, LayoutPlacements.IsEmpty() ? nullptr : &LayoutPlacements);
	}

	// Containers first and shallow before deep, so each card is added after the box it sits in
	TArray<const UStateTreeState*> Ordered = TreeOrder;
	Ordered.StableSort([&Cards](const UStateTreeState& A, const UStateTreeState& B)
	{
		return Cards[&A].Depth < Cards[&B].Depth;
	});

	TMap<const UStateTreeState*, UUAFSandboxStateTreeUXGraphNode*> NodeByState;
	for (const UStateTreeState* StateObject : Ordered)
	{
		const GraphLayout::FCard& Card = Cards[StateObject];
		UUAFSandboxStateTreeUXGraphNode* Node = NewObject<UUAFSandboxStateTreeUXGraphNode>(this, NAME_None, RF_Transient);
		Node->CreateNewGuid();
		Node->State = const_cast<UStateTreeState*>(StateObject);
		Node->Size = Card.Size;
		Node->bContainer = Card.bContainer;
		Node->Depth = Card.Depth;
		Node->NodePosX = FMath::RoundToInt32(Card.Position.X);
		Node->NodePosY = FMath::RoundToInt32(Card.Position.Y);
		Node->AllocateDefaultPins();
		AddNode(Node, false, false);
		NodeByState.Add(StateObject, Node);
		++StateCount;
	}

	// Wires in tree order, which is the order they are routed in first and drawn in
	for (const UStateTreeState* StateObject : TreeOrder)
	{
		const FName FilterKind = GetFilterKind(*StateObject);
		const bool bHidden = HiddenKinds.Contains(FilterKind);
		UUAFSandboxStateTreeUXGraphNode* SourceNode = NodeByState[StateObject];
		for (const FOutTransition& OutTransition : GetOutTransitionsInEvaluationOrder(*StateObject))
		{
			++TransitionCount;
			FilterCounts.FindOrAdd(FilterKind)++;
			SourceNode->OutCount++;
			if (bHidden)
			{
				++HiddenCount;
			}

			const FStateTreeTransition& Transition = *OutTransition.Transition;
			const UStateTreeState* Target = GraphPrivate::ResolveTarget(*InViewModel, *StateObject, Transition);
			if (Transition.State.LinkType == EStateTreeTransitionType::Succeeded || Transition.State.LinkType == EStateTreeTransitionType::Failed)
			{
				// Per D-08 A: ending the tree has no card to reach, so it is counted on the card, not drawn
				(Transition.State.LinkType == EStateTreeTransitionType::Succeeded ? SourceNode->SucceededCount : SourceNode->FailedCount)++;
				continue;
			}
			if (Target == nullptr || !NodeByState.Contains(Target))
			{
				SourceNode->DanglingCount++;
				++UnresolvedCount;
				continue;
			}

			NodeByState[Target]->InCount++;
			if (bHidden)
			{
				continue;
			}
			if (Target == StateObject)
			{
				SourceNode->SelfCount++;
				continue;
			}

			FStateTreeUXGraphWire* Wire = Wires.FindByPredicate([StateObject, Target](const FStateTreeUXGraphWire& Existing)
			{
				return Existing.Source.Get() == StateObject && Existing.Target.Get() == Target;
			});
			if (Wire == nullptr)
			{
				Wire = &Wires.AddDefaulted_GetRef();
				Wire->Source = const_cast<UStateTreeState*>(StateObject);
				Wire->Target = const_cast<UStateTreeState*>(Target);
			}
			Wire->PriorityNumbers.Add(OutTransition.PriorityNumber);
			Wire->TransitionIDs.Add(OutTransition.TransitionID);
		}
	}
	RouteWires(TreeOrder, Cards, bHoldStill);

	LayoutTreeData = TreeData;
	LayoutHierarchy = MoveTemp(Hierarchy);
	LayoutCards.Reset();
	LayoutPlacements.Reset();
	for (const UStateTreeState* StateObject : TreeOrder)
	{
		const GraphLayout::FCard& Card = Cards[StateObject];
		LayoutCards.Add(StateObject->ID, Card);
		GraphLayout::FPlacement& Placement = LayoutPlacements.Add(StateObject->ID);
		Placement.ParentID = StateObject->Parent ? StateObject->Parent->ID : FGuid();
		Placement.Column = Card.Column;
		Placement.Row = Card.Row;
	}
	NotifyGraphChanged();
}

void UUAFSandboxStateTreeUXGraph::RouteWires(const TArray<const UStateTreeState*>& TreeOrder, const TMap<const UStateTreeState*, UE::UAF::StateTreeUX::GraphLayout::FCard>& Cards, bool bKeepRoutes)
{
	using namespace UE::UAF::StateTreeUX;

	TMap<const UStateTreeState*, int32> IndexOf;
	TArray<WireRouter::FNode> RouteNodes;
	RouteNodes.Reserve(TreeOrder.Num());
	for (const UStateTreeState* StateObject : TreeOrder)
	{
		const GraphLayout::FCard& Card = Cards[StateObject];
		WireRouter::FNode& Node = RouteNodes.AddDefaulted_GetRef();
		Node.Position = Card.Position;
		Node.Size = Card.Size;
		Node.HeaderHeight = GraphLayout::GetHeaderHeight(Card.bContainer);
		Node.bCompound = Card.bContainer;
		const int32* ParentIndex = StateObject->Parent ? IndexOf.Find(StateObject->Parent) : nullptr;
		Node.Parent = ParentIndex ? *ParentIndex : INDEX_NONE;
		IndexOf.Add(StateObject, RouteNodes.Num() - 1);
	}

	TArray<WireRouter::FEdge> RouteEdges;
	RouteEdges.Reserve(Wires.Num());
	for (const FStateTreeUXGraphWire& Wire : Wires)
	{
		WireRouter::FEdge& Edge = RouteEdges.AddDefaulted_GetRef();
		Edge.Source = IndexOf.FindRef(Wire.Source.Get(), INDEX_NONE);
		Edge.Target = IndexOf.FindRef(Wire.Target.Get(), INDEX_NONE);
		Edge.Members = Wire.PriorityNumbers.Num();
	}

	int32 Unroutable = 0;
	TArray<TArray<FVector2D>> Routes;
	if (bKeepRoutes)
	{
		// The cards have not moved, so a wire between the same two states keeps its lane
		TArray<TArray<FVector2D>> Previous;
		Previous.SetNum(Wires.Num());
		for (int32 Index = 0; Index < Wires.Num(); ++Index)
		{
			const UStateTreeState* Source = Wires[Index].Source.Get();
			const UStateTreeState* Target = Wires[Index].Target.Get();
			if (const TArray<FVector2D>* Kept = LayoutRoutes.Find(TPair<FGuid, FGuid>(Source->ID, Target->ID)))
			{
				Previous[Index] = *Kept;
			}
		}
		Routes = WireRouter::RouteStable(RouteNodes, RouteEdges, Previous, &Unroutable);
	}
	else
	{
		Routes = WireRouter::RouteAll(RouteNodes, RouteEdges, &Unroutable);
	}

	LayoutRoutes.Reset();
	for (int32 Index = 0; Index < Wires.Num() && Index < Routes.Num(); ++Index)
	{
		Wires[Index].Points = MoveTemp(Routes[Index]);
		if (Wires[Index].Points.Num() >= 2)
		{
			LayoutRoutes.Add(TPair<FGuid, FGuid>(Wires[Index].Source->ID, Wires[Index].Target->ID), Wires[Index].Points);
		}
	}

	// A wire with no clear route is left undrawn rather than drawn through cards; say so once, not on every edit
	if (Unroutable > 0 && Unroutable != LastUnroutableCount)
	{
		UE_LOGF(LogTemp, Warning, "State Graph: %d wire(s) have no clear route around the cards and are not drawn.", Unroutable);
	}
	LastUnroutableCount = Unroutable;

	TMap<const UStateTreeState*, int32> TreeIndex;
	for (int32 Index = 0; Index < TreeOrder.Num(); ++Index)
	{
		TreeIndex.Add(TreeOrder[Index], Index);
	}

	// Pips, crossing breaks and chevrons depend on every wire, so they are worked out here once rather than per paint
	TMap<TPair<const UStateTreeState*, const UStateTreeState*>, int32> WireIndex;
	for (int32 Index = 0; Index < Wires.Num(); ++Index)
	{
		WireIndex.Add(TPair<const UStateTreeState*, const UStateTreeState*>(Wires[Index].Source.Get(), Wires[Index].Target.Get()), Index);
	}
	TArray<WireGeometry::FWireInput> Inputs;
	Inputs.Reserve(Wires.Num());
	for (const FStateTreeUXGraphWire& Wire : Wires)
	{
		const UStateTreeState* Source = Wire.Source.Get();
		const UStateTreeState* Target = Wire.Target.Get();
		WireGeometry::FWireInput& Input = Inputs.AddDefaulted_GetRef();
		Input.Points = Wire.Points;
		Input.Members = Wire.PriorityNumbers.Num();
		Input.Back = WireIndex.FindRef(TPair<const UStateTreeState*, const UStateTreeState*>(Target, Source), INDEX_NONE);
		Input.bBeforeBack = TreeIndex.FindRef(Source) < TreeIndex.FindRef(Target);
	}
	TArray<WireGeometry::FWireShape> Shapes;
	WireGeometry::Compute(Inputs, Shapes);
	for (int32 Index = 0; Index < Wires.Num() && Index < Shapes.Num(); ++Index)
	{
		FStateTreeUXGraphWire& Wire = Wires[Index];
		WireGeometry::FWireShape& Shape = Shapes[Index];
		Wire.Gaps = MoveTemp(Shape.Gaps);
		Wire.Pips = MoveTemp(Shape.Pips);
		Wire.ChevronGroups = MoveTemp(Shape.ChevronGroups);
		Wire.Pieces = MoveTemp(Shape.Pieces);
		Wire.ChevronPieces = MoveTemp(Shape.ChevronPieces);
		Wire.ChevronMarks = MoveTemp(Shape.ChevronMarks);
	}
}

bool UUAFSandboxStateTreeUXGraph::HitTestWire(const FVector2D& GraphPoint, double Tolerance, int32& OutWire, int32& OutPip) const
{
	OutWire = INDEX_NONE;
	OutPip = INDEX_NONE;
	for (int32 WireIndex = 0; WireIndex < Wires.Num(); ++WireIndex)
	{
		const TArray<FVector2D>& Pips = Wires[WireIndex].Pips;
		for (int32 PipIndex = 0; PipIndex < Pips.Num(); ++PipIndex)
		{
			if (FVector2D::Distance(Pips[PipIndex], GraphPoint) <= UE::UAF::StateTreeUX::WireGeometry::PipRadius + 1.0)
			{
				OutWire = WireIndex;
				OutPip = PipIndex;
				return true;
			}
		}
	}

	double Best = Tolerance;
	for (int32 WireIndex = 0; WireIndex < Wires.Num(); ++WireIndex)
	{
		const TArray<FVector2D>& Points = Wires[WireIndex].Points;
		for (int32 Index = 1; Index < Points.Num(); ++Index)
		{
			const FVector2D Closest = FMath::ClosestPointOnSegment2D(GraphPoint, Points[Index - 1], Points[Index]);
			const double Distance = FVector2D::Distance(Closest, GraphPoint);
			if (Distance <= Best)
			{
				Best = Distance;
				OutWire = WireIndex;
			}
		}
	}
	return OutWire != INDEX_NONE;
}

FName UUAFSandboxStateTreeUXGraph::GetFilterKind(const UStateTreeState& State)
{
	return UE::UAF::StateTreeUX::GetStateKind(State) == UE::UAF::StateTreeUX::EStateKind::State ? FName("State") : FName("Group");
}

UUAFSandboxStateTreeUXGraphNode* UUAFSandboxStateTreeUXGraph::FindNode(const UStateTreeState* State) const
{
	for (UEdGraphNode* Node : Nodes)
	{
		UUAFSandboxStateTreeUXGraphNode* StateNode = Cast<UUAFSandboxStateTreeUXGraphNode>(Node);
		if (StateNode && StateNode->State.Get() == State)
		{
			return StateNode;
		}
	}
	return nullptr;
}

TSharedPtr<FStateTreeViewModel> UUAFSandboxStateTreeUXGraph::GetViewModel() const
{
	return WeakViewModel.Pin();
}

const FPinConnectionResponse UUAFSandboxStateTreeUXGraphSchema::CanCreateConnection(const UEdGraphPin* A, const UEdGraphPin* B) const
{
	const UUAFSandboxStateTreeUXGraphNode* SourceNode = A ? Cast<UUAFSandboxStateTreeUXGraphNode>(A->GetOwningNode()) : nullptr;
	const UUAFSandboxStateTreeUXGraphNode* TargetNode = B ? Cast<UUAFSandboxStateTreeUXGraphNode>(B->GetOwningNode()) : nullptr;
	const UStateTreeState* Source = SourceNode ? SourceNode->State.Get() : nullptr;
	const UStateTreeState* Target = TargetNode ? TargetNode->State.Get() : nullptr;
	if (Source == nullptr || Target == nullptr)
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, TEXT(""));
	}
	if (Source->Parent == nullptr || Target->Parent == nullptr)
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, LOCTEXT("RootRefusal", "The root is the tree itself \u2014 transitions run between states."));
	}
	return FPinConnectionResponse(CONNECT_RESPONSE_MAKE, FText::Format(LOCTEXT("NewTransitionHint", "New transition: {0} \u2192 {1}"), FText::FromName(Source->Name), FText::FromName(Target->Name)));
}

bool UUAFSandboxStateTreeUXGraphSchema::TryCreateConnection(UEdGraphPin* A, UEdGraphPin* B) const
{
	using namespace UE::UAF::StateTreeUX;
	if (A == nullptr || B == nullptr)
	{
		return false;
	}
	const UUAFSandboxStateTreeUXGraph* Graph = Cast<UUAFSandboxStateTreeUXGraph>(A->GetOwningNode()->GetGraph());
	const TSharedPtr<FStateTreeViewModel> ViewModel = Graph ? Graph->GetViewModel() : nullptr;
	if (!ViewModel.IsValid() || CanCreateConnection(A, B).Response != CONNECT_RESPONSE_MAKE)
	{
		return false;
	}

	UStateTreeState* Source = CastChecked<UUAFSandboxStateTreeUXGraphNode>(A->GetOwningNode())->State.Get();
	UStateTreeState* Target = CastChecked<UUAFSandboxStateTreeUXGraphNode>(B->GetOwningNode())->State.Get();
	if (Source == nullptr || Target == nullptr)
	{
		return false;
	}
	Edits::AddTransition(*ViewModel, *Source, Target);
	ShowToast(FText::Format(LOCTEXT("NewTransitionToast", "New transition: {0} \u2192 {1}"), FText::FromName(Source->Name), FText::FromName(Target->Name)));

	// The transition is drawn when the graph rebuilds from the tree, so the pins themselves stay unlinked
	return false;
}

FConnectionDrawingPolicy* UUAFSandboxStateTreeUXGraphSchema::CreateConnectionDrawingPolicy(int32 InBackLayerID, int32 InFrontLayerID, float InZoomFactor, const FSlateRect& InClippingRect, FSlateWindowElementList& InDrawElements, UEdGraph* InGraphObj) const
{
	return new UE::UAF::StateTreeUX::FStateTreeUXConnectionDrawingPolicy(InBackLayerID, InFrontLayerID, InZoomFactor, InClippingRect, InDrawElements, Cast<UUAFSandboxStateTreeUXGraph>(InGraphObj));
}

#undef LOCTEXT_NAMESPACE
