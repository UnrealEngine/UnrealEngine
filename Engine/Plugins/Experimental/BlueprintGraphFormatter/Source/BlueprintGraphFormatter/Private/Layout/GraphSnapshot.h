// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GraphGeometryProvider.h"
#include "Layout/SlateRect.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "UObject/WeakObjectPtr.h"

class UBlueprintGraphFormatterSettings;
class UEdGraphNode;
class UEdGraphPin;
enum class EBlueprintGraphFormatterInputMode : uint8;

/** The team's top-to-bottom event order (LAYOUT-009). Values sort in this order. */
enum class EEventCategory : uint8
{
	/** OnInitialized, PreConstruct, Construct, BeginPlay, Tick, Destruct, EndPlay. */
	Initialization = 0,
	/** Overrides of mouse, key, focus, navigation, touch and other input events. */
	InputOverride = 1,
	/** Everything not matched below: HandleSomethingHappened and other custom or interface events. */
	Gameplay = 2,
	/** Events bound to widget components and custom events named for clicks, presses, hovers, selection. */
	UserInput = 3,
	/** Events carrying the VIZ suffix. */
	Visualization = 4,
	/** Blocks that do not start at an event node: loose exec chains, pure trees. */
	NotAnEvent = 5,
};

/** Role a node plays in layout. Decided once when the snapshot is built. */
enum class EFormatNodeKind : uint8
{
	/** Starts an execution chain: event, custom event, function entry, macro input tunnel. */
	Entry,
	/** Has at least one exec pin and is not an entry. */
	Exec,
	/** No exec pins; its position follows the node that consumes its output. */
	Pure,
	/** Reroute node. Sits on a wire between two other nodes. */
	Knot,
	Comment,
	/** Anything else. Never moved. */
	Other,
};

struct FFormatPin
{
	int32 OwnerNode = INDEX_NONE;
	bool bOutput = false;
	bool bExec = false;
	bool bHidden = false;
	/** An orphaned pin loses itself with its last link, so a wire into it is never moved to a copy of a Get. */
	bool bOrphaned = false;
	/** Index among visible pins of the same direction on the owning node, top to bottom. */
	int32 OrderInDirection = 0;
	/** Pin center relative to the node's top-left corner, in graph units. */
	FVector2f Offset = FVector2f::ZeroVector;
	/** Indices into FGraphSnapshot::Pins. */
	TArray<int32> LinkedTo;
};

struct FFormatNode
{
	FGuid Guid;
	EFormatNodeKind Kind = EFormatNodeKind::Other;
	FVector2f Pos = FVector2f::ZeroVector;
	FVector2f Size = FVector2f::ZeroVector;
	/** False only for nodes the layout must never touch. Selection scope is expressed with bSelected instead. */
	bool bMovable = true;
	/** True when the user had this node selected. A selected node formats its whole execution block. */
	bool bSelected = false;
	/** Entry nodes only: where this event sorts in the event graph. */
	EEventCategory EventCategory = EEventCategory::NotAnEvent;
	/** Entry nodes only: fixed position inside the Initialization category, 0 elsewhere. */
	int32 EventRank = 0;
	/** Indices into FGraphSnapshot::Pins, in node pin order. */
	TArray<int32> Pins;
	/** Comments only: node indices the editor reports as contained. */
	TArray<int32> ContainedNodes;
	/** Comments only: height of the title bar, which sits above the padded content area. */
	float TitleBarHeight = 0.f;
	/** Comments only: title bar height at another box width, since the title wraps at the box width. Unbound when not measurable. */
	TFunction<float(float)> TitleHeightAtWidth;
	/** Comments only: whether the zoomed-out bubble is on. */
	bool bBubbleVisible = false;
	/** Height of the comment bubble drawn above the node, 0 when it has none. For a comment box, the pinned bubble above its title bar. */
	float BubbleHeight = 0.f;
	/**
	 * Pure nodes only: a single variable Get with no input pins. Such a node may be read again beside a consumer that is far
	 * from it. Literals, Validated Gets and nodes with inputs are never marked.
	 */
	bool bDuplicableGetter = false;
	/** The variable a single-node Get reads, and of its copies; NAME_None for every other node. */
	FName GetterVariable;
	/**
	 * Only for a Get the formatter adds in the run that adds it: the consumer it was added for. Such a Get has no place on the
	 * graph yet, so it belongs to the comment boxes that hold its consumer and to no other, wherever its start position falls.
	 */
	int32 GetterConsumer = INDEX_NONE;
	/** True when size or pin offsets came from the heuristic instead of a widget. */
	bool bUsedHeuristicGeometry = false;
	FString DebugTitle;
};

/** The graph editor's spline tangent settings, which shape every wire it draws. Defaults match the engine's. */
struct FSplineTangentSettings
{
	float ForwardRangeX = 1000.f;
	float ForwardRangeY = 1000.f;
	float BackwardRangeX = 200.f;
	float BackwardRangeY = 200.f;
	FVector2f ForwardFromX = FVector2f(1.f, 0.f);
	FVector2f ForwardFromY = FVector2f(1.f, 0.f);
	FVector2f BackwardFromX = FVector2f(2.f, 0.f);
	FVector2f BackwardFromY = FVector2f(1.5f, 0.f);

	FVector2f Tangent(const FVector2f& Start, const FVector2f& End) const
	{
		const FVector2f Delta = End - Start;
		const bool bForward = Delta.X >= 0.f;
		const float TensionX = FMath::Min(FMath::Abs(Delta.X), bForward ? ForwardRangeX : BackwardRangeX);
		const float TensionY = FMath::Min(FMath::Abs(Delta.Y), bForward ? ForwardRangeY : BackwardRangeY);
		return bForward ? TensionX * ForwardFromX + TensionY * ForwardFromY : TensionX * BackwardFromX + TensionY * BackwardFromY;
	}
};

struct FGraphSnapshot
{
	TArray<FFormatNode> Nodes;
	TArray<FFormatPin> Pins;
	/** True when a selection exists. Only blocks containing a selected node are laid out. */
	bool bSelectionScope = false;

	/** Reroutes a Get copy left with no consumer. The applier removes them, so no wire is planned around them. */
	TSet<int32> DeadKnots;

	/**
	 * Size of a reroute node the applier would spawn, and where its pins sit inside it (wires meet at the pin center).
	 * Measured from the editor's reroute widget; the estimate stands in when nothing could be measured. A planned
	 * reroute's position is its pin center minus this offset, so the wire through it is straight with the pins it joins.
	 */
	FVector2f KnotSize = FHeuristicGeometry::KnotSize;
	FVector2f KnotPinOffset = FHeuristicGeometry::KnotPinOffset(false);

	TMap<FGuid, int32> NodeByGuid;

	/** Parallel to Nodes. Carried for the applier; the layout core never reads it. Empty in synthetic tests. */
	TArray<TWeakObjectPtr<UEdGraphNode>> SourceNodes;
	/** Parallel to Pins, same purpose. Valid only for the duration of one format. */
	TArray<UEdGraphPin*> SourcePins;

	int32 FindNode(const FGuid& Guid) const
	{
		const int32* Found = NodeByGuid.Find(Guid);
		return Found ? *Found : INDEX_NONE;
	}
};

/** Settings converted to graph units. The only coupling between the settings object and the layout core. */
struct FFormatParams
{
	float GridSize = 16.f;
	float ExecGapX = 32.f;
	float InputGapX = 32.f;
	float StackGapY = 16.f;
	float BranchGapY = 80.f;
	float CommentPaddingX = 32.f;
	float CommentPaddingTop = 32.f;
	float CommentPaddingBottom = 32.f;
	float CommentStackGapY = 64.f;
	float EventColumnGapY = 64.f;

	bool bStackedInputs = false;

	bool bSnapToGrid = true;
	bool bLayoutExecChains = true;
	bool bPlaceInputs = true;
	bool bResolveOverlaps = true;
	bool bFitCommentBoxes = true;
	bool bShowCommentBubbles = true;
	bool bStackEventBlocks = true;
	bool bSortEventsByCategory = true;
	bool bRouteWires = true;
	/** The most nodes one run of planned reroutes may span horizontally. */
	int32 MaxRerouteSpanNodes = 2;
	/** Read a single-node variable Get again beside every consumer beyond the reroute span instead of carrying one long wire. */
	bool bDuplicateSingleNodeGetters = true;
	FSplineTangentSettings Spline;

	static FFormatParams FromSettings(const UBlueprintGraphFormatterSettings& Settings);
};

/** One reroute node to create. */
struct FNewRerouteKnot
{
	/** Top-left position. */
	FVector2f Pos = FVector2f::ZeroVector;
	/** Index of the knot in the same reroute that feeds this one, INDEX_NONE when the source pin does. */
	int32 Parent = INDEX_NONE;
	/** Input pins this knot feeds directly. */
	TArray<int32> TargetPins;
	/** Set when this knot feeds the merge reroute planned for this input pin, which does not exist yet. INDEX_NONE otherwise. */
	int32 MergeTargetPin = INDEX_NONE;
};

/** The reroute tree for every wire leaving one output pin; knots come after the knot that feeds them. */
struct FNewReroute
{
	int32 SourcePin = INDEX_NONE;
	TArray<FNewRerouteKnot> Knots;
};

/** One reroute to create where several exec wires join one input pin, just left of that pin on its row. */
struct FNewMergeKnot
{
	/** Top-left position. */
	FVector2f Pos = FVector2f::ZeroVector;
	int32 TargetPin = INDEX_NONE;
	/** The exec output pins whose wires meet at this knot. */
	TArray<int32> SourcePins;
};

/** One variable Get to create beside a consumer that is too far from the original. It copies the original's variable and pin layout. */
struct FNewGetter
{
	/** Index of the Get this one duplicates. */
	int32 SourceNode = INDEX_NONE;
	/** Top-left position, level with the input pin it feeds or as close as it fits. */
	FVector2f Pos = FVector2f::ZeroVector;
	/** Input pins this Get feeds. The original's wire into each is replaced. */
	TArray<int32> TargetPins;
};

/** Only values that differ from the snapshot. Empty means the graph was already formatted. */
struct FLayoutResult
{
	TArray<FNewReroute> NewReroutes;
	TArray<FNewMergeKnot> NewMergeKnots;
	/** Variable Gets to create, one per consumer beyond the span of the original. */
	TArray<FNewGetter> NewGetters;
	/** Reroute nodes to delete. The applier reconnects what fed each one to everything it fed. */
	TArray<int32> KnotsToRemove;
	TMap<int32, FVector2f> NewPositions;
	TMap<int32, FSlateRect> NewCommentBounds;
	/** Per comment in NewCommentBounds: how many nodes the fit counted inside the box. For the diagnostics log. */
	TMap<int32, int32> CommentContentCounts;
	TArray<int32> CommentsToShowBubble;
	/** Problems worth a warning in the log: fallbacks taken, limits hit. */
	TArray<FString> Notes;
	/** Decisions worth knowing about, such as which wires were rerouted and why. */
	TArray<FString> Infos;
	/** One line per event block discovered: root, node counts, comments. For the diagnostics log. */
	TArray<FString> BlockSummaries;
	int32 NumBlocks = 0;
	/** Per snapshot node: true outside the selected blocks. Any pass that runs after the core must leave those nodes alone. */
	TArray<bool> Frozen;

	/** A planned Get with no target pin is only a placeholder for the copy's index and is never applied. */
	int32 NumAppliedGetters() const
	{
		int32 Count = 0;
		for (const FNewGetter& Getter : NewGetters)
		{
			Count += Getter.TargetPins.IsEmpty() ? 0 : 1;
		}
		return Count;
	}

	bool IsEmpty() const
	{
		return NewPositions.IsEmpty() && NewCommentBounds.IsEmpty() && CommentsToShowBubble.IsEmpty() && NewReroutes.IsEmpty() && NewMergeKnots.IsEmpty() && NumAppliedGetters() == 0 && KnotsToRemove.IsEmpty();
	}
};
