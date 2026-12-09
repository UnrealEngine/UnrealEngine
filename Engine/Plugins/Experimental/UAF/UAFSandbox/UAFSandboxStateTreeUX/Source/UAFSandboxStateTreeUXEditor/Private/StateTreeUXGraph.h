// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphSchema.h"
#include "Misc/Guid.h"
#include "StateTreeUXGraphLayout.h"
#include "StateTreeUXWireGeometry.h"

#include "StateTreeUXGraph.generated.h"

class FStateTreeViewModel;
class UStateTreeEditorData;
class UStateTreeState;

/**
 * One drawn wire: every transition from one state to another, bundled, with their priority numbers in order. All the
 * geometry is in graph units and worked out once when the graph is built, never per paint.
 */
struct FStateTreeUXGraphWire
{
	TWeakObjectPtr<UStateTreeState> Source;
	TWeakObjectPtr<UStateTreeState> Target;
	TArray<int32> PriorityNumbers;

	/** The transitions on this wire, in the same order as PriorityNumbers. */
	TArray<FGuid> TransitionIDs;

	/** The routed wire, from a port on the source card to a port on the target card; empty when no clear route exists. */
	TArray<FVector2D> Points;

	/** Where the horizontal legs are broken for the wires crossing them. */
	TArray<UE::UAF::StateTreeUX::WireGeometry::FGap> Gaps;

	/** One centre per PriorityNumbers entry, along the wire; empty for a single transition. */
	TArray<FVector2D> Pips;

	/** Chevron tips as distances along the wire, one array per group: start, any mid-run groups, end. */
	TArray<TArray<double>> ChevronGroups;

	/** The plain wire as drawn: Points cut at the crossings. */
	TArray<TArray<FVector2D>> Pieces;

	/** The wire as drawn with arrows on: cut at the crossings and behind each chevron group. */
	TArray<TArray<FVector2D>> ChevronPieces;

	/** Each chevron as three points: arm, tip, arm. */
	TArray<TArray<FVector2D>> ChevronMarks;
};

/** One state's place in the hierarchy, as the stable layout compares it between rebuilds. */
struct FStateTreeUXGraphHierarchyEntry
{
	FGuid ID;
	FGuid ParentID;

	/** A leaf's width follows its name, so a rename that resizes a card counts as a structural edit. Zero for a container. */
	double LeafWidth = 0.0;

	bool operator==(const FStateTreeUXGraphHierarchyEntry& Other) const
	{
		return ID == Other.ID && ParentID == Other.ParentID && LeafWidth == Other.LeafWidth;
	}

	bool operator!=(const FStateTreeUXGraphHierarchyEntry& Other) const
	{
		return !(*this == Other);
	}
};

/** A card in the State Graph: a leaf state, or a container around a state's children. */
UCLASS()
class UUAFSandboxStateTreeUXGraphNode : public UEdGraphNode
{
	GENERATED_BODY()

public:
	static const FName ConnectPinName;

	//~ UEdGraphNode
	virtual void AllocateDefaultPins() override;
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual TSharedPtr<SGraphNode> CreateVisualWidget() override;

	// States are deleted through the view model (Delete key), never by the graph removing its own card
	virtual bool CanUserDeleteNode() const override
	{
		return false;
	}

	UEdGraphPin* GetConnectPin() const;

	TWeakObjectPtr<UStateTreeState> State;
	FVector2D Size = FVector2D::ZeroVector;
	bool bContainer = false;
	int32 Depth = 0;
	int32 InCount = 0;
	int32 OutCount = 0;
	int32 SelfCount = 0;

	/** Transitions that end the tree or sub-tree (Succeeded / Failed): no wire, listed in the card's tooltip. */
	int32 SucceededCount = 0;
	int32 FailedCount = 0;

	/** Transitions with no target, or a target that no longer exists. */
	int32 DanglingCount = 0;
};

/**
 * A throwaway graph rebuilt from the State Tree whenever it changes; the tree stays the only source of truth.
 *
 * The layout holds still across edits. The last accepted layout (every card's box, and its column and row among its
 * siblings) and the last routes are kept here, keyed by state ID. A rebuild that leaves the hierarchy alone (the same
 * states, parents, sibling order and card widths: a transition added, retargeted or removed, a property edit) moves no
 * card and keeps every untouched wire in its lane, routing only the new ones. A structural edit keeps surviving
 * siblings in their columns and rows and gives new ones a column on the right. Only Rearrange lays out from scratch.
 */
UCLASS()
class UUAFSandboxStateTreeUXGraph : public UEdGraph
{
	GENERATED_BODY()

public:
	/** Brings the graph up to date with the tree, holding the last layout still as far as the edit allows. */
	void Rebuild(const TSharedRef<FStateTreeViewModel>& InViewModel);

	/** Arrange: forgets the last layout and lays the whole graph out, and routes every wire, from scratch. */
	void Rearrange(const TSharedRef<FStateTreeViewModel>& InViewModel);

	UUAFSandboxStateTreeUXGraphNode* FindNode(const UStateTreeState* State) const;
	TSharedPtr<FStateTreeViewModel> GetViewModel() const;

	TArray<FStateTreeUXGraphWire> Wires;
	int32 StateCount = 0;
	int32 TransitionCount = 0;
	int32 UnresolvedCount = 0;

	/** Source kinds ("State", "Group") whose transitions are filtered out of the picture. Card counts ignore the filter. */
	TSet<FName> HiddenKinds;

	/** Transitions leaving each source kind, filtered or not, for the Filters menu. */
	TMap<FName, int32> FilterCounts;
	int32 HiddenCount = 0;

	/** The filter key for transitions leaving this state: Root and Groups are "Group". */
	static FName GetFilterKind(const UStateTreeState& State);

	/**
	 * The wire under a point in graph units, if any: a pip within its radius first (OutPip is its index), else any leg
	 * within Tolerance (OutPip is INDEX_NONE).
	 */
	bool HitTestWire(const FVector2D& GraphPoint, double Tolerance, int32& OutWire, int32& OutPip) const;

	/** The wire and pip under the pointer, set by the view each frame and drawn hovered. */
	int32 HoveredWire = INDEX_NONE;
	int32 HoveredPip = INDEX_NONE;

	/** Chevrons along each wire pointing the way it runs; plain wires with only their arrowhead when off. */
	bool bShowArrows = true;

private:
	void RebuildGraph(const TSharedRef<FStateTreeViewModel>& InViewModel, bool bFromScratch);

	/** Routes every wire around the cards (all of them, or only those the last layout has no route for) and works out what is drawn along each. */
	void RouteWires(const TArray<const UStateTreeState*>& TreeOrder, const TMap<const UStateTreeState*, UE::UAF::StateTreeUX::GraphLayout::FCard>& Cards, bool bKeepRoutes);
	void ForgetLayout();

	TWeakPtr<FStateTreeViewModel> WeakViewModel;

	// The last accepted layout
	TWeakObjectPtr<const UStateTreeEditorData> LayoutTreeData;
	TArray<FStateTreeUXGraphHierarchyEntry> LayoutHierarchy;
	TMap<FGuid, UE::UAF::StateTreeUX::GraphLayout::FCard> LayoutCards;
	TMap<FGuid, UE::UAF::StateTreeUX::GraphLayout::FPlacement> LayoutPlacements;
	TMap<TPair<FGuid, FGuid>, TArray<FVector2D>> LayoutRoutes;
	int32 LastUnroutableCount = 0;
};

/** Dragging from one card's header onto another card adds a transition; the graph itself never links pins. */
UCLASS()
class UUAFSandboxStateTreeUXGraphSchema : public UEdGraphSchema
{
	GENERATED_BODY()

public:
	//~ UEdGraphSchema
	virtual const FPinConnectionResponse CanCreateConnection(const UEdGraphPin* A, const UEdGraphPin* B) const override;
	virtual bool TryCreateConnection(UEdGraphPin* A, UEdGraphPin* B) const override;
	virtual FConnectionDrawingPolicy* CreateConnectionDrawingPolicy(int32 InBackLayerID, int32 InFrontLayerID, float InZoomFactor, const FSlateRect& InClippingRect, FSlateWindowElementList& InDrawElements, UEdGraph* InGraphObj) const override;
};
