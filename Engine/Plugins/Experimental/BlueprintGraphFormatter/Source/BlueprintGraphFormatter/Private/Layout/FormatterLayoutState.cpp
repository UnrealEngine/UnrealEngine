// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FormatterLayoutState.h"
#include "BlueprintGraphFormatterSettings.h"
#include "GraphEditorSettings.h"

FFormatParams FFormatParams::FromSettings(const UBlueprintGraphFormatterSettings& Settings)
{
	FFormatParams P;
	const float G = static_cast<float>(FMath::Max(1, Settings.GridSize));
	P.GridSize = G;
	P.ExecGapX = Settings.ExecGapX * G;
	P.InputGapX = Settings.InputGapX * G;
	P.StackGapY = Settings.StackGapY * G;
	P.BranchGapY = Settings.BranchGapY * G;
	P.CommentPaddingX = Settings.CommentPaddingX * G;
	P.CommentPaddingTop = Settings.CommentPaddingTop * G;
	P.CommentPaddingBottom = Settings.CommentPaddingBottom * G;
	P.CommentStackGapY = Settings.CommentStackGapY * G;
	P.EventColumnGapY = Settings.EventColumnGapY * G;
	P.bStackedInputs = Settings.InputPlacementMode == EBlueprintGraphFormatterInputMode::Stacked;
	P.bSnapToGrid = Settings.bSnapToGrid;
	P.bLayoutExecChains = Settings.bLayoutExecChains;
	P.bPlaceInputs = Settings.bPlaceInputs;
	P.bResolveOverlaps = Settings.bResolveOverlaps;
	P.bFitCommentBoxes = Settings.bFitCommentBoxes;
	P.bShowCommentBubbles = Settings.bShowCommentBubbles;
	P.bStackEventBlocks = Settings.bStackEventBlocks;
	P.bSortEventsByCategory = Settings.bSortEventsByCategory;
	P.bRouteWires = Settings.bRouteWiresWithReroutes;
	P.MaxRerouteSpanNodes = FMath::Max(0, Settings.MaxRerouteSpanNodes);
	P.bDuplicateSingleNodeGetters = Settings.bDuplicateSingleNodeGetters && Settings.bRouteWiresWithReroutes;
	if (const UGraphEditorSettings* EditorSettings = GetDefault<UGraphEditorSettings>())
	{
		P.Spline.ForwardRangeX = EditorSettings->ForwardSplineHorizontalDeltaRange;
		P.Spline.ForwardRangeY = EditorSettings->ForwardSplineVerticalDeltaRange;
		P.Spline.BackwardRangeX = EditorSettings->BackwardSplineHorizontalDeltaRange;
		P.Spline.BackwardRangeY = EditorSettings->BackwardSplineVerticalDeltaRange;
		P.Spline.ForwardFromX = FVector2f(EditorSettings->ForwardSplineTangentFromHorizontalDelta);
		P.Spline.ForwardFromY = FVector2f(EditorSettings->ForwardSplineTangentFromVerticalDelta);
		P.Spline.BackwardFromX = FVector2f(EditorSettings->BackwardSplineTangentFromHorizontalDelta);
		P.Spline.BackwardFromY = FVector2f(EditorSettings->BackwardSplineTangentFromVerticalDelta);
	}
	return P;
}

FLayoutState::FLayoutState(const FGraphSnapshot& InSnapshot, const FFormatParams& InParams)
	: Snapshot(InSnapshot)
	, P(InParams)
{
	const int32 NumNodes = Snapshot.Nodes.Num();
	Pos.Reserve(NumNodes);
	for (const FFormatNode& N : Snapshot.Nodes)
	{
		Pos.Add(N.Pos);
	}
	for (const FFormatNode& N : Snapshot.Nodes)
	{
		if (!N.GetterVariable.IsNone())
		{
			++GetterReaders.FindOrAdd(N.GetterVariable);
		}
	}
	Frozen.Init(false, NumNodes);
	Pushed.Init(false, NumNodes);
	BlockOf.Init(INDEX_NONE, NumNodes);
	ExecParent.Init(INDEX_NONE, NumNodes);
	ExecChildEdges.SetNum(NumNodes);
	InputOwner.Init(INDEX_NONE, NumNodes);
	OwnedInputEdges.SetNum(NumNodes);
	SharedInputEdges.SetNum(NumNodes);
	OutExecEdges.SetNum(NumNodes);
}

FSlateRect FLayoutState::Rect(int32 NodeIndex) const
{
	const FVector2f& Position = Pos[NodeIndex];
	const FVector2f& Size = Snapshot.Nodes[NodeIndex].Size;
	return FSlateRect(Position.X, Position.Y, Position.X + Size.X, Position.Y + Size.Y);
}

int32 FLayoutState::FindExecInputPin(int32 NodeIndex) const
{
	for (int32 PinIndex : Snapshot.Nodes[NodeIndex].Pins)
	{
		const FFormatPin& P2 = Snapshot.Pins[PinIndex];
		if (!P2.bOutput && P2.bExec && !P2.bHidden)
		{
			return PinIndex;
		}
	}
	return INDEX_NONE;
}

bool FLayoutState::IsPassThroughKnot(int32 NodeIndex) const
{
	if (Snapshot.Nodes[NodeIndex].Kind != EFormatNodeKind::Knot)
	{
		return false;
	}
	int32 Inputs = 0;
	int32 Outputs = 0;
	for (int32 PinIndex : Snapshot.Nodes[NodeIndex].Pins)
	{
		const FFormatPin& P2 = Snapshot.Pins[PinIndex];
		(P2.bOutput ? Outputs : Inputs) += P2.LinkedTo.Num();
	}
	return Inputs == 1 && Outputs == 1;
}

int32 FLayoutState::KnotInputCount(int32 NodeIndex) const
{
	int32 Count = 0;
	for (int32 PinIndex : Snapshot.Nodes[NodeIndex].Pins)
	{
		const FFormatPin& P2 = Snapshot.Pins[PinIndex];
		Count += P2.bOutput ? 0 : P2.LinkedTo.Num();
	}
	return Count;
}

int32 FLayoutState::IncomingExecCountForPin(int32 PinIndex) const
{
	const int32 NodeIndex = Pin(PinIndex).OwnerNode;
	const int32 Block = BlockOf[NodeIndex];
	if (Block == INDEX_NONE)
	{
		return 0;
	}
	int32 Count = 0;
	for (const FExecEdge& Edge : ExecEdges)
	{
		if (Edge.TargetPin == PinIndex && !Edge.bLoop && BlockOf[Edge.SourceNode] == Block && !Frozen[Edge.SourceNode])
		{
			++Count;
		}
	}
	return Count;
}

int32 FLayoutState::IncomingExecCount(int32 NodeIndex) const
{
	const int32 Block = BlockOf[NodeIndex];
	if (Block == INDEX_NONE)
	{
		return 0;
	}
	int32 Count = 0;
	for (const FExecEdge& Edge : ExecEdges)
	{
		if (Edge.TargetNode == NodeIndex && !Edge.bLoop && BlockOf[Edge.SourceNode] == Block && !Frozen[Edge.SourceNode])
		{
			++Count;
		}
	}
	return Count;
}

FSlateRect FLayoutState::Union(const FSlateRect& A, const FSlateRect& B)
{
	if (IsEmptyRect(A))
	{
		return B;
	}
	if (IsEmptyRect(B))
	{
		return A;
	}
	return FSlateRect(
		FMath::Min(A.Left, B.Left), FMath::Min(A.Top, B.Top),
		FMath::Max(A.Right, B.Right), FMath::Max(A.Bottom, B.Bottom));
}

bool FLayoutState::HasSharedDataInput(int32 Consumer) const
{
	for (const FInputEdge& Edge : InputEdges)
	{
		if (Edge.ConsumerNode == Consumer && !SharedInputEdges[Edge.SourceNode].IsEmpty())
		{
			return true;
		}
	}
	return false;
}

FSlateRect FLayoutState::InputSubtreeBounds(int32 NodeIndex) const
{
	FSlateRect Bounds = Rect(NodeIndex);
	for (int32 EdgeIndex : OwnedInputEdges[NodeIndex])
	{
		Bounds = Union(Bounds, InputSubtreeBounds(InputEdges[EdgeIndex].SourceNode));
	}
	return Bounds;
}

FSlateRect FLayoutState::ExecSubtreeBounds(int32 NodeIndex) const
{
	FSlateRect Bounds = InputSubtreeBounds(NodeIndex);
	for (int32 EdgeIndex : ExecChildEdges[NodeIndex])
	{
		Bounds = Union(Bounds, ExecSubtreeBounds(ExecEdges[EdgeIndex].TargetNode));
	}
	return Bounds;
}

void FLayoutState::TranslateInputSubtree(int32 NodeIndex, const FVector2f& Delta)
{
	TSet<int32> MovedKnots;
	TranslateInputSubtree(NodeIndex, Delta, MovedKnots);
}

void FLayoutState::TranslateExecSubtree(int32 NodeIndex, const FVector2f& Delta)
{
	TSet<int32> MovedKnots;
	TranslateExecSubtree(NodeIndex, Delta, MovedKnots);
}

void FLayoutState::TranslateInputSubtree(int32 NodeIndex, const FVector2f& Delta, TSet<int32>& MovedKnots)
{
	Pos[NodeIndex] += Delta;
	for (int32 EdgeIndex : OwnedInputEdges[NodeIndex])
	{
		TranslateKnots(InputEdges[EdgeIndex].Knots, Delta, MovedKnots);
		TranslateInputSubtree(InputEdges[EdgeIndex].SourceNode, Delta, MovedKnots);
	}
}

void FLayoutState::TranslateExecSubtree(int32 NodeIndex, const FVector2f& Delta, TSet<int32>& MovedKnots)
{
	TranslateInputSubtree(NodeIndex, Delta, MovedKnots);
	for (int32 EdgeIndex : ExecChildEdges[NodeIndex])
	{
		TranslateKnots(ExecEdges[EdgeIndex].Knots, Delta, MovedKnots);
		TranslateExecSubtree(ExecEdges[EdgeIndex].TargetNode, Delta, MovedKnots);
	}
}

void FLayoutState::TranslateKnots(const TArray<int32>& Knots, const FVector2f& Delta, TSet<int32>& MovedKnots)
{
	for (int32 Knot : Knots)
	{
		bool bAlreadyMoved = false;
		MovedKnots.Add(Knot, &bAlreadyMoved);
		// A reroute the router owns does not follow its nodes. Its nodes get snapped and then put back on their pins,
		// and a knot carried along only by the second step ends up a unit off each press. The router matches or rebuilds it.
		if (!bAlreadyMoved && !Frozen[Knot] && !IsDisposable(Knot))
		{
			Pos[Knot] += Delta;
		}
	}
}
