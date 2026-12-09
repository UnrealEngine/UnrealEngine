// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GraphGeometryProvider.h"
#include "GraphSnapshot.h"

/** An execution link after reroutes have been followed to the real target. */
struct FExecEdge
{
	int32 SourceNode = INDEX_NONE;
	int32 SourcePin = INDEX_NONE;
	int32 TargetNode = INDEX_NONE;
	int32 TargetPin = INDEX_NONE;
	/** Reroute nodes between source and target, in wire order. */
	TArray<int32> Knots;
	/** True for the edge that places the target in the exec tree. */
	bool bTreeEdge = false;
	/** True when the target is an ancestor of the source. Ignored for placement. */
	bool bLoop = false;
};

/** A pure node feeding one pin of a consumer, after reroutes have been followed. */
struct FInputEdge
{
	int32 ConsumerNode = INDEX_NONE;
	int32 ConsumerPin = INDEX_NONE;
	int32 SourceNode = INDEX_NONE;
	int32 SourcePin = INDEX_NONE;
	TArray<int32> Knots;
};

/** One consumer pin the router found too far from a single-node Get to serve from the original. The Get is read again beside it. */
struct FGetterSplit
{
	/** The Get in the snapshot the layout started from. */
	int32 SourceNode = INDEX_NONE;
	/** The consumer's input pin, in the same snapshot. */
	int32 TargetPin = INDEX_NONE;
};

struct FFormatBlock
{
	int32 Root = INDEX_NONE;
	/** Every movable non-comment node owned by this block, in discovery order. */
	TArray<int32> Nodes;
	/** Comments whose contained nodes all belong to this block. */
	TArray<int32> Comments;
	/** Pure nodes consumed by more than one node in this block. */
	TArray<int32> SharedPureNodes;
};

/** Mutable working data shared by the layout passes. */
struct FLayoutState
{
	FLayoutState(const FGraphSnapshot& InSnapshot, const FFormatParams& InParams);

	const FGraphSnapshot& Snapshot;
	const FFormatParams& P;

	/** Working positions. Starts as a copy of the snapshot positions. */
	TArray<FVector2f> Pos;
	/** Nodes outside the selected blocks. Never moved, never reported, unless their whole block is pushed clear (Pushed). */
	TArray<bool> Frozen;
	/** Blocks left out of a selection. A selected block that reaches into one pushes it and the blocks below it down whole. */
	TArray<FFormatBlock> FrozenBlocks;
	/** Per node: frozen, and moved down with its block to clear a selected block. Reported like any other moved node. */
	TArray<bool> Pushed;

	TArray<FExecEdge> ExecEdges;
	TArray<FInputEdge> InputEdges;

	/** Block index per node, INDEX_NONE when unowned. */
	TArray<int32> BlockOf;
	TArray<int32> ExecParent;
	/** Indices into ExecEdges, ordered by source pin, tree edges only. */
	TArray<TArray<int32>> ExecChildEdges;
	/** Consumer that owns a pure node, INDEX_NONE for shared or unowned pure nodes. */
	TArray<int32> InputOwner;
	/** Indices into InputEdges, ordered by consumer pin, owned inputs only. */
	TArray<TArray<int32>> OwnedInputEdges;
	/** Indices into InputEdges for every consumer of a shared pure node. */
	TArray<TArray<int32>> SharedInputEdges;

	TArray<FFormatBlock> Blocks;

	/** Per comment: the block nodes it contains, from the editor list plus geometric containment. */
	TMap<int32, TArray<int32>> CommentContents;
	/** Comments whose contents span several blocks, with the same contents. They belong to no block. */
	TMap<int32, TArray<int32>> SpanningCommentContents;
	/** Comment bounds computed by the comment pass, keyed by comment node index. */
	TMap<int32, FSlateRect> CommentBounds;
	/** Outgoing exec edge indices per node, in source pin order. */
	TArray<TArray<int32>> OutExecEdges;
	/**
	 * The reroute plan for every routed net, and the block each plan belongs to so block stacking can carry it along.
	 * A plan the existing reroutes already match stays in the list (NewRerouteKept) so bounds and comment fitting
	 * see the same knots whether they exist yet or not. Only the unmatched plans become results.
	 */
	TArray<FNewReroute> NewReroutes;
	TArray<int32> NewRerouteBlock;
	TArray<bool> NewRerouteKept;
	/** Reroutes to create where exec wires merge, and the block each belongs to so stacking carries it along. */
	TArray<FNewMergeKnot> NewMergeKnots;
	TArray<int32> NewMergeKnotBlock;
	/** Existing reroutes that leave the graph. Filled once routing is done. */
	TArray<int32> KnotsToRemove;
	/** Per node: reroutes the router rebuilds from scratch every press. Every pass treats them as absent. */
	TArray<bool> DisposableKnots;
	/** Per node: disposable reroutes that sit where the plan puts them, so they stay. Read only by FinishRerouteRemoval. */
	TArray<bool> KeptKnots;
	/** Per node: true for reroutes PlaceKnots positioned; they sit on their wires by construction. */
	TArray<bool> HandledKnots;

	/** Per variable: how many single-node Gets of it the graph holds. A variable read by one Get has no copy. */
	TMap<FName, int32> GetterReaders;

	/** Consumers the router left to a copy of their Get. The core runs again with those copies in place. */
	TArray<FGetterSplit> GetterSplits;

	/** Problems worth a warning in the log. */
	TArray<FString> Notes;
	/** Decisions worth knowing about, logged at normal verbosity. */
	TArray<FString> Infos;

	// Grid helpers

	float Snap(float V) const { return P.bSnapToGrid ? FMath::RoundToFloat(V / P.GridSize) * P.GridSize : V; }
	float SnapUp(float V) const { return P.bSnapToGrid ? FMath::CeilToFloat(V / P.GridSize - KINDA_SMALL_NUMBER) * P.GridSize : V; }
	float SnapDown(float V) const { return P.bSnapToGrid ? FMath::FloorToFloat(V / P.GridSize + KINDA_SMALL_NUMBER) * P.GridSize : V; }
	FVector2f SnapPos(const FVector2f& V) const { return FVector2f(Snap(V.X), Snap(V.Y)); }

	// Node helpers

	const FFormatNode& Node(int32 Index) const { return Snapshot.Nodes[Index]; }
	const FFormatPin& Pin(int32 Index) const { return Snapshot.Pins[Index]; }
	float Right(int32 NodeIndex) const { return Pos[NodeIndex].X + Snapshot.Nodes[NodeIndex].Size.X; }
	float Bottom(int32 NodeIndex) const { return Pos[NodeIndex].Y + Snapshot.Nodes[NodeIndex].Size.Y; }
	FSlateRect Rect(int32 NodeIndex) const;
	float PinY(int32 PinIndex) const { return Pos[Snapshot.Pins[PinIndex].OwnerNode].Y + Snapshot.Pins[PinIndex].Offset.Y; }
	float PinX(int32 PinIndex) const { return Pos[Snapshot.Pins[PinIndex].OwnerNode].X + Snapshot.Pins[PinIndex].Offset.X; }
	/** A comment's title bar height for a box of the given width; the title wraps at the box width. */
	float CommentTitleHeight(int32 Comment, float BoxWidth) const
	{
		const FFormatNode& Node = Snapshot.Nodes[Comment];
		return Node.TitleHeightAtWidth ? Node.TitleHeightAtWidth(BoxWidth) : Node.TitleBarHeight;
	}
	bool IsMovable(int32 NodeIndex) const { return Snapshot.Nodes[NodeIndex].bMovable && !Frozen[NodeIndex]; }
	bool IsExecLike(int32 NodeIndex) const
	{
		const EFormatNodeKind Kind = Snapshot.Nodes[NodeIndex].Kind;
		return Kind == EFormatNodeKind::Entry || Kind == EFormatNodeKind::Exec;
	}

	/** First visible exec input pin on a node, INDEX_NONE when none. */
	int32 FindExecInputPin(int32 NodeIndex) const;
	/** A reroute with exactly one wire in and one wire out. */
	bool IsPassThroughKnot(int32 NodeIndex) const;
	/** Wires into a reroute's input pin. */
	int32 KnotInputCount(int32 NodeIndex) const;
	/** A reroute where two or more exec wires join. It is kept and placed at the merge, never rebuilt. */
	bool IsMergeKnot(int32 NodeIndex) const { return Snapshot.Nodes[NodeIndex].Kind == EFormatNodeKind::Knot && KnotInputCount(NodeIndex) >= 2; }
	/** Non-loop exec wires into a node from unfrozen nodes of its own block, counted through reroutes. */
	int32 IncomingExecCount(int32 NodeIndex) const;
	/** Exec wires into one input pin from unfrozen nodes of the same block, loops excluded: the merge pass joins a pin with two or more. */
	int32 IncomingExecCountForPin(int32 PinIndex) const;
	bool IsDisposable(int32 NodeIndex) const { return DisposableKnots.IsValidIndex(NodeIndex) && DisposableKnots[NodeIndex]; }
	/** Height of the bubble above a comment box once this press is done: the drawn one, or the one the press turns on. */
	float CommentBubbleHeight(int32 Comment) const
	{
		const FFormatNode& N = Snapshot.Nodes[Comment];
		return (N.bBubbleVisible || P.bShowCommentBubbles) ? N.BubbleHeight : 0.f;
	}
	/** True when a shared pure node feeds one of this node's data inputs. */
	bool HasSharedDataInput(int32 Consumer) const;
	/**
	 * With duplication on, true when an owned input is a copy Get: a Get of a variable another Get also reads.
	 * A sole reader is the author's own Get and keeps the placement mode, so repeated presses give the same answer.
	 */
	bool OwnsSingleNodeGetter(int32 Consumer) const
	{
		if (!P.bDuplicateSingleNodeGetters)
		{
			return false;
		}
		for (int32 EdgeIndex : OwnedInputEdges[Consumer])
		{
			const int32 Source = InputEdges[EdgeIndex].SourceNode;
			const FName Variable = Snapshot.Nodes[Source].GetterVariable;
			const int32* Readers = Variable.IsNone() ? nullptr : GetterReaders.Find(Variable);
			if ((Readers && *Readers >= 2) || OwnsSingleNodeGetter(Source))
			{
				return true;
			}
		}
		return false;
	}
	/**
	 * Stacked mode everywhere, and in expanded mode the last node of an exec chain, so its getters hang below it.
	 * A last node fed by a shared node, or owning a copy Get when duplication is on, keeps getters level with their pins.
	 */
	bool UsesStackedInputs(int32 Consumer) const
	{
		if (P.bStackedInputs)
		{
			return true;
		}
		return IsExecLike(Consumer) && ExecParent[Consumer] != INDEX_NONE && ExecChildEdges[Consumer].IsEmpty() && !HasSharedDataInput(Consumer) && !OwnsSingleNodeGetter(Consumer);
	}

	// Subtree helpers

	/** Bounds of a node and every input it owns, recursively. Knots are excluded; they are placed last. */
	FSlateRect InputSubtreeBounds(int32 NodeIndex) const;
	/** Bounds of an exec node, its owned inputs, and its tree children, recursively. Knots excluded. */
	FSlateRect ExecSubtreeBounds(int32 NodeIndex) const;

	void TranslateNode(int32 NodeIndex, const FVector2f& Delta) { Pos[NodeIndex] += Delta; }
	/** Moves a node, its owned inputs, and the user's reroutes on the wires between them. The router's own reroutes stay put. */
	void TranslateInputSubtree(int32 NodeIndex, const FVector2f& Delta);
	void TranslateExecSubtree(int32 NodeIndex, const FVector2f& Delta);
	/** As above; MovedKnots keeps a reroute shared by several wires from moving twice. */
	void TranslateInputSubtree(int32 NodeIndex, const FVector2f& Delta, TSet<int32>& MovedKnots);
	void TranslateExecSubtree(int32 NodeIndex, const FVector2f& Delta, TSet<int32>& MovedKnots);
	void TranslateKnots(const TArray<int32>& Knots, const FVector2f& Delta, TSet<int32>& MovedKnots);

	/** Union of two rects where an empty rect (Right < Left) is treated as absent. */
	static FSlateRect Union(const FSlateRect& A, const FSlateRect& B);
	/** The footprint of a planned reroute at its top-left: the size the editor gives a reroute, as the snapshot measured it. */
	FSlateRect PlannedKnotRect(const FVector2f& TopLeft) const { return FSlateRect(TopLeft.X, TopLeft.Y, TopLeft.X + Snapshot.KnotSize.X, TopLeft.Y + Snapshot.KnotSize.Y); }
	/** Top-left of a planned reroute whose pins sit at Center, so the wire through it runs straight into those pins. */
	FVector2f KnotTopLeftFor(const FVector2f& Center) const { return Center - Snapshot.KnotPinOffset; }
	/** Where a planned or existing reroute's wires meet, from its top-left. */
	FVector2f KnotCenterOf(const FVector2f& TopLeft) const { return TopLeft + Snapshot.KnotPinOffset; }
	static bool IsEmptyRect(const FSlateRect& R) { return R.Right < R.Left || R.Bottom < R.Top; }
	static FSlateRect EmptyRect() { return FSlateRect(1.f, 1.f, 0.f, 0.f); }
};

/** Which wires one routing pass handles. Wires inside a block route before blocks stack, wires between blocks after. */
enum class EWireRouteScope : uint8
{
	WithinBlocks,
	AcrossBlocks,
};

/** Pass entry points. Each pass is a free function so the order of operations is readable in one place. */
namespace BlueprintGraphFormatter
{
	/** Gap kept between a wire or reroute and any node it passes. */
	constexpr float WireClearance = 2.f;
	/** An existing reroute this close to its planned spot counts as already there and is left alone. */
	constexpr float KeepTolerance = 2.f;

	/**
	 * Horizontal room an exec wire needs between source and target for the reroute that bends it onto its row.
	 * The same room holds the shared reroute in front of a pin where exec wires merge.
	 */
	inline float ExecElbowGap(const FLayoutState& S)
	{
		return S.Snapshot.KnotSize.X + 4.f * WireClearance + S.P.GridSize;
	}
	/** How far a reroute column sits from the pin it serves: the wider half of the reroute plus clearance on both sides. */
	inline float KnotColumnMargin(const FLayoutState& S)
	{
		return FMath::Max(S.Snapshot.KnotPinOffset.X, S.Snapshot.KnotSize.X - S.Snapshot.KnotPinOffset.X) + 2.f * WireClearance;
	}
	/**
	 * How far the editor's wire between two pins far apart vertically swings right of the straight line.
	 * Its tangent runs along the rows, so the swing is up to 0.096 of the clamped vertical delta (1000).
	 * Invariant: the swing is calibrated to the engine default spline tangents the layout is validated against.
	 * Custom Graph Editor spline settings change the real swing, so the column spacing assumes those defaults.
	 */
	constexpr float ExecDropSwing = 96.f;
	/**
	 * Gap between a shared node and the node it sits left of.
	 * It is as wide as an exec wire bend so a reroute column fits for wires that go on past the node.
	 */
	inline float SharedInputGapX(const FLayoutState& S)
	{
		return S.P.bRouteWires ? FMath::Max(S.P.InputGapX, ExecElbowGap(S)) : S.P.InputGapX;
	}
	/**
	 * How far apart the first reroute columns of one node's exec outputs sit, the lowest pin nearest the node.
	 * It holds twice the drop swing because the editor's wire dips left of its reroute column on arrival.
	 */
	inline float KnotColumnStep(const FLayoutState& S)
	{
		return S.Snapshot.KnotSize.X + 2.f * WireClearance + ExecDropSwing * 2.f;
	}

	void DiscoverBlocks(FLayoutState& S);
	/** Drops every block without a selected node or comment when a selection exists. */
	void RestrictToSelectedBlocks(FLayoutState& S);
	void SnapAllMovable(FLayoutState& S);
	void LayoutExecChains(FLayoutState& S);
	void PlaceInputs(FLayoutState& S);
	/** Spreads reroutes the router does not own along their wires, then puts one reroute at every exec merge. */
	void PlaceKnots(FLayoutState& S);
	/** One reroute just left of every exec input pin that two or more wires reach; an existing merge reroute moves there. */
	void PlaceMergeKnots(FLayoutState& S);
	void ResolveOverlaps(FLayoutState& S);
	/** Marks every reroute on a wire between unfrozen nodes as disposable; the router rebuilds them from scratch. */
	void MarkDisposableReroutes(FLayoutState& S);
	/** Rebuilds the reroutes of every wire in scope: straight segments, one bus per output pin, none through a node. */
	void RouteWiresAroundNodes(FLayoutState& S, EWireRouteScope Scope);
	/** Every disposable reroute the router did not keep is removed. Runs after the last routing pass. */
	void FinishRerouteRemoval(FLayoutState& S);
	void FitComments(FLayoutState& S);
	/** Stacks event blocks into one column; comments spanning several blocks follow them whether or not stacking is on. */
	void StackBlocks(FLayoutState& S);
	/** Adds a note for every pair of comment boxes that overlap without nesting, and every box covering nodes that are not its own. */
	void ReportCommentConflicts(FLayoutState& S);

	/**
	 * Copies the snapshot with one new Get per split and unlinks any reroute left carrying nothing.
	 * Splits[i] gets node Base.Nodes.Num() + i and output pin Base.Pins.Num() + i, so results map back in order.
	 */
	void AddDuplicateGetters(const FGraphSnapshot& Base, const TArray<FGetterSplit>& Splits, FGraphSnapshot& OutSnapshot);

	/** Lays out the owned inputs of one consumer. Shared by the exec pass, which needs input widths first. */
	void LayoutInputsOf(FLayoutState& S, int32 ConsumerNode);
	/** The comment box that wraps the given content: padding on each side, the title bar above, snapped outward. */
	FSlateRect PaddedCommentBounds(const FLayoutState& S, int32 Comment, const FSlateRect& Content);
	/** The box width for content this wide: the padded content, widened so the title wraps to a few lines at most. */
	float FittedCommentWidth(const FLayoutState& S, int32 Comment, float ContentWidth);
	/** Width of the consumer's input tree to the left of the consumer, 0 when none. */
	float InputTreeWidth(const FLayoutState& S, int32 ConsumerNode);
}
