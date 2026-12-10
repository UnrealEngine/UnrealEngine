// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SCanvas.h"
#include "ViewerPresentation.h"
#include "ContainerGraph.h"

// By reference only in the declarations below, so the definition stays out of every file
// that includes this panel.
struct FContainerGraph;

/** Represents a node in the visual graph */
struct FGraphNode
{
	TSharedPtr<FIoStoreAssetInfo> AssetInfo;
	// Resolved once at node-creation time. Painting, tooltips and search read this rather than
	// looking the name up again: OnPaint runs every frame, and a per-node graph lookup there
	// would be a lock acquisition per node per frame on a graph that can still be loading.
	FString DisplayName;
	FVector2D Position;
	FVector2D Size;
	TArray<TWeakPtr<FGraphNode>> HardDependencies;
	TArray<TWeakPtr<FGraphNode>> SoftDependencies;
	bool bIsRoot = false;

	// For container view
	FString ContainerName;
	bool bIsContainer = false;

	/**
	 * A collapsed dependency cycle standing in for its member paks.
	 *
	 * Also a container node, but ContainerName holds a generated label rather than a pak name, so
	 * anything that resolves ContainerName against the graph has to skip these.
	 */
	bool bIsCycleCluster = false;

	/**
	 * Non-empty when this node stands for a collapsed dependency cycle, listing its members.
	 *
	 * Pak dependencies are genuinely circular, and one cycle can hold most of the containers and
	 * every heavy edge. Drawn expanded that is a hairball a tree layout cannot order at all, so a
	 * cycle collapses to one node that can be opened.
	 */
	TArray<FString> ClusterMembers;
	bool IsCluster() const { return ClusterMembers.Num() > 0; }

	/**
	 * For a container drawn individually because its cycle is open: the cluster label to collapse
	 * back to. Without this an expanded cycle is a one-way door -- the cluster node is gone, so
	 * there is nothing left to double-click to close it again.
	 */
	FString CollapsesToCluster;
	int32 HardDependencyCount = 0;  // Deprecated: Use HardDependencyCounts array for accurate per-edge counts
	int32 SoftDependencyCount = 0;  // Deprecated: Use SoftDependencyCounts array for accurate per-edge counts

	// Edge-specific dependency counts (for container view)
	// Parallel arrays to HardDependencies/SoftDependencies: count at index i corresponds to dependency at index i
	// Prevents overwriting when multiple sources point to same target
	// Using parallel arrays instead of TMap to avoid TSharedPtr reference cycles
	TArray<int32> HardDependencyCounts;
	TArray<int32> SoftDependencyCounts;

	FGraphNode() : Position(0, 0), Size(200, 80) {}
};

/** Custom widget for displaying dependency graph */
class SDependencyGraphPanel : public SCompoundWidget
{
public:
	/** Fired when a graph node is activated (double-clicked). The widget uses this to
	 *  navigate to the underlying asset (same effect as picking it from the asset list). */
	DECLARE_DELEGATE_OneParam(FOnNodeActivated, TSharedPtr<FIoStoreAssetInfo>);

	/**
	 * Raised when a container node asks to export the assets justifying its edges.
	 *
	 * The panel does not run the export: the loader owns export operations, and the collect is
	 * far too heavy for the game thread.
	 */
	DECLARE_DELEGATE_TwoParams(FOnExportContainerAssets, FString, EContainerJustificationDirection);

	SLATE_BEGIN_ARGS(SDependencyGraphPanel) {}
		SLATE_EVENT(FOnNodeActivated, OnNodeActivated)
		SLATE_EVENT(FOnExportContainerAssets, OnExportContainerAssets)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SDependencyGraphPanel();

	/** Rebuild the graph from a root asset, resolving edges through the bound graph. */
	void RebuildGraph(TSharedPtr<FIoStoreAssetInfo> RootAsset,
		int32 DepthLimit,
		int32 ReferencerDepthLimit = 0);

	/** Rebuild graph showing all assets */
	void RebuildGraphAllAssets(const TArray<TSharedPtr<FIoStoreAssetInfo>>& Assets,
		TSharedPtr<FIoStoreAssetInfo> SelectedAsset);

	/**
	 * Open or close a collapsed cycle by its label, as a double-click does.
	 *
	 * Layered only: the clustered layout rings every cycle open and would rebuild it that way
	 * whatever this did.
	 *
	 * @return false when no node carries that label, or when the clustered layout is showing, so a
	 *         caller can tell "toggled" from "there was nothing there" rather than silently
	 *         succeeding.
	 */
	bool ToggleCluster(const FString& Label);

	/** How the container view arranges its nodes. */
	enum class EContainerLayout : uint8
	{
		/** Coupled containers ringed together, rings orbiting the largest. The default. */
		Clustered,
		/** Longest-path layers. Readable only when cycles are collapsed, so it needs that on. */
		Layered,
	};

	/**
	 * Both setters rebuild only when the container view is the one on screen. They used to rebuild
	 * unconditionally, so calling either from a script while an asset graph was displayed replaced
	 * it with container nodes while the View selector still said otherwise.
	 */
	void SetContainerLayout(EContainerLayout InLayout);

	/**
	 * How tightly two containers must reference each other to be ringed together.
	 *
	 * Exposed because there is no intrinsically right value -- see ClusterByCoupling, where the
	 * measured coupling falls off smoothly with no gap to cut at, so the threshold decides the
	 * answer. A value tuned on one build does not transfer to another: on a 39-node Android
	 * partial 100,000 gives nine groups, and on a full Windows build the same number leaves most
	 * containers as singletons.
	 *
	 * @param InThreshold least coupling that binds two containers; clamped at 0. Rebuilds.
	 */
	void SetClusterCouplingThreshold(int64 InThreshold);
	int64 GetClusterCouplingThreshold() const { return ClusterCouplingThreshold; }

	/** @param InMax how many of the heaviest edges to draw; 0 for all. Rebuilds. */
	void SetMaxVisibleEdges(int32 InMax);
	int32 GetMaxVisibleEdges() const { return MaxVisibleEdges; }
	EContainerLayout GetContainerLayout() const { return ContainerLayout; }

	/**
	 * Multi-circle layout: each coupled group on its own ring, the biggest ring in the middle and
	 * the rest orbiting by how hard they pull on what is already placed. Handles cycles, which is
	 * the point -- a ring needs no topological order, so mutually dependent nodes stop being a
	 * special case.
	 *
	 * @param DisplayNodeFor maps a node index in InContainerGraph to the node that stands for it,
	 *        which is not one-to-one -- a collapsed cycle draws several as one, and a caller may
	 *        have no node for an index at all.
	 */
	void LayoutContainerClusters(
		const FContainerGraph& InContainerGraph,
		TFunctionRef<TSharedPtr<FGraphNode>(int32)> DisplayNodeFor);

	/** Lay the collapsed container graph out in layers. Valid only once cycles are collapsed. */
	void LayoutContainerGraph();

	/** Rebuild graph showing container dependencies, over every asset in the bound graph. */
	void RebuildGraphContainers();

	/**
	 * Move the selection within the graph already built, without rebuilding it.
	 *
	 * All Assets draws the whole build, so rebuilding per selection would mean materialising
	 * millions of nodes on every click in the asset list.
	 *
	 * @return false if there is no graph yet, in which case the caller still has to build one.
	 */
	bool SelectBuiltAsset(const TSharedPtr<FIoStoreAssetInfo>& Asset);

	/** Drop the selection and its path highlighting without touching the graph. */
	void ClearSelectionInGraph();

	int32 GetGraphRebuildCount() const { return GraphRebuildCount; }
	int32 GetHighlightedNodeCount() const { return FilterHighlightedNodes.Num(); }

	/** Centre the view on this asset's node at a readable zoom, and select it. No-op if absent. */
	void FocusOnAsset(const TSharedPtr<FIoStoreAssetInfo>& Asset);

	/**
	 * Highlight these assets, drawn like a regex search hit but held in its own set so the two
	 * cannot overwrite each other.
	 *
	 * All Assets draws the whole build regardless of the list on the left, so the left-hand filter
	 * has to show up as highlighting rather than by removing nodes.
	 *
	 * @param bHasActiveFilter false clears the highlight. The caller owns this decision because
	 *        only it knows whether the list it passed is a filter result or the whole build;
	 *        an unfiltered list would otherwise light up every node and mean nothing.
	 */
	void HighlightAssets(const TArray<TSharedPtr<FIoStoreAssetInfo>>& Assets, bool bHasActiveFilter);

	/** Zoom to fit all nodes */
	void ZoomToFit();

	/** Paint the graph */
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;

	/** Context menu for graph panel */
	TSharedPtr<SWidget> OnGraphContextMenuOpening();
	void CopyEntireGraphToClipboard();
	void CopyHighlightedPathToClipboard();
	void CopyNodeAssetToClipboard();

	/** Track right-clicked node for context menu */
	TSharedPtr<FGraphNode> RightClickedNode;

	/** Set the selected node */
	void SetSelectedNode(TSharedPtr<FGraphNode> Node) { SelectedNode = Node; }

	/** Get the currently selected node */
	TSharedPtr<FGraphNode> GetSelectedNode() const { return SelectedNode; }

	/** Search functionality */
	void OnGraphSearchTextChanged(const FText& InText);
	FText GetGraphSearchText() const { return GraphSearchText; }

	/** Get tooltip text for hovered node */
	FText GetTooltipText() const;

	/**
	 * Bind the graph the panel resolves asset lookups, referencers and display names against.
	 *
	 * Shared ownership, not a borrowed pointer: the panel keeps whatever it was given alive for
	 * as long as it holds it, so a reload -- which publishes a brand new view rather than
	 * rewriting this one -- cannot pull the graph out from under a rebuild in progress. Pass
	 * null to clear.
	 *
	 * This replaced two raw map pointers plus two owner-bound resolver TFunctions. All four
	 * existed only because the panel had no safe way to reach the loader's data; the maps were
	 * valid solely while the owner held DataLock, and nothing failed when it didn't.
	 */
	void SetAssetGraph(TSharedPtr<const IAssetGraph> InGraph) { Graph = MoveTemp(InGraph); }

	void SetContainerVariantPreference(EContainerVariantPreference InPreference) { ContainerVariantPreference = InPreference; }

private:
	/**
	 * Re-run the active view's layout after a layout control changes.
	 *
	 * Positions-only for All Assets; the container view has no positions-only path, so it rebuilds
	 * its nodes and drops the selection, hover and highlight sets with them.
	 */
	void RebuildForLayoutChange();

	/**
	 * Position the all-assets nodes, clustered or layered. Does not change which nodes exist.
	 *
	 * Requires AllNodes to be built already, which only the members that build it can know.
	 */
	void LayoutAllAssets();

	/** Recursively create nodes for dependencies */
	void CreateDependencyNodes(TSharedPtr<FGraphNode> ParentNode, TSharedPtr<FIoStoreAssetInfo> ParentAsset,
		int32 CurrentDepth, int32 MaxDepth, TMap<FPackageId, TSharedPtr<FGraphNode>>& CreatedNodes,
		float& CurrentX, float& CurrentY, bool bIsRootCall = false);

	/** Recursively create nodes for referencers */
	void CreateReferencerNodes(TSharedPtr<FGraphNode> ChildNode, TSharedPtr<FIoStoreAssetInfo> ChildAsset,
		int32 CurrentDepth, int32 MaxDepth, TMap<FPackageId, TSharedPtr<FGraphNode>>& CreatedNodes,
		float& CurrentX, float& CurrentY, bool bIsRootCall = false);

	/**
	 * Whether a node or an edge needs drawing this frame.
	 *
	 * Bounds the draw elements emitted, not the work done: OnPaint still walks every node and
	 * every edge to test them. That walk is cheap next to emitting a draw element, which costs
	 * ~37 KB of render data for a node's outline against ~2 KB for its box, which is what
	 * exhausted memory on a whole-build graph.
	 * IoStoreViewer::IsBoxVisible holds the arithmetic, and the tests.
	 */
	bool IsNodeVisible(const TSharedPtr<FGraphNode>& Node, const FSlateRect& CullingRect, float Margin) const;
	bool IsSegmentVisible(const FVector2D& Start, const FVector2D& End, const FSlateRect& CullingRect, float Margin) const;

	/**
	 * Narrower than this on screen and a node draws as a plain box: no outline, no label lines.
	 *
	 * The outline is an antialiased polyline costing ~37 KB of render data per node, far more than
	 * the box, so a zoomed-out whole-build graph cannot afford one per node. At this size the
	 * outline is indistinguishable from the box anyway, and the detail returns on zoom in.
	 */
	static constexpr float MinLabelNodeWidthPixels = 40.0f;

	/** Draw a node */
	void DrawNode(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32& LayerId,
		TSharedPtr<FGraphNode> Node) const;

	/** Draw a connection between nodes */
	void DrawConnection(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32& LayerId,
		const FVector2D& Start, const FVector2D& End, const FLinearColor& Color, float Thickness,
		bool bArrowhead = false) const;

	/** Get screen space position for a node */
	FVector2D GetNodeScreenPosition(const TSharedPtr<FGraphNode>& Node) const;

	/**
	 * Node label for an asset. Following the .uondemandtoc variant would otherwise show
	 * "Chunk_<hex>" everywhere, since only the .utoc twin carries directory-index names.
	 */
	FString DisplayNameFor(const TSharedPtr<FIoStoreAssetInfo>& InAsset) const
	{
		return IoStoreViewer::GetDisplayFileName(InAsset, Graph.Get());
	}

	/**
	 * Null-safe lookup against the bound graph, with the container-variant tie-breaker applied.
	 * Both steps happen under one lock inside the graph, so no caller can observe a half-built
	 * state between them.
	 */
	TSharedPtr<FIoStoreAssetInfo> LookupAsset(const FPackageId& PackageId) const
	{
		return LookupAsset(PackageId, ContainerVariantPreference);
	}

	TSharedPtr<FIoStoreAssetInfo> LookupAsset(const FPackageId& PackageId, EContainerVariantPreference Preference) const
	{
		return Graph.IsValid() ? Graph->FindAssetByPackageId(PackageId, Preference) : nullptr;
	}

	EContainerVariantPreference ContainerVariantPreference = EContainerVariantPreference::Utoc;

	/** All nodes in the graph */
	TArray<TSharedPtr<FGraphNode>> AllNodes;

	/**
	 * OnPaint's view of the edges. Set dirty wherever AllNodes is emptied for a rebuild, which
	 * is the only place the node set or its edges change; layout moves positions only.
	 */
	mutable IoStoreViewer::FEdgeIndexCache HardEdgeCache;
	mutable IoStoreViewer::FEdgeIndexCache SoftEdgeCache;
	mutable bool bEdgeCacheDirty = true;
	/** Bumped on every edge cache rebuild: the graph's identity for anything cached against it. */
	mutable uint32 EdgeCacheVersion = 0;
	/** Index in AllNodes of each valid node, rebuilt with the edge caches. */
	mutable TMap<const FGraphNode*, int32> NodeIndexOf;
	/** Screen-space centre of each AllNodes entry, rebuilt every paint. */
	mutable TArray<FVector2D> NodeScreenCentres;

	void RefreshEdgeCache() const;

	/** Index of Node in AllNodes, or INDEX_NONE. */
	int32 IndexOfNode(const TSharedPtr<FGraphNode>& Node) const;

	/** SearchPaths' sets if they were computed for SelectedNode, else empty sets. */
	const IoStoreViewer::FSearchPathSets& GetCurrentPathSets() const;

public:
	/** Node count, for scripted UI state dumps -- it is how a test sees that a rebuild happened. */
	int32 GetNodeCount() const { return AllNodes.Num(); }

private:

	/** Root node */
	TSharedPtr<FGraphNode> RootNode;

	/**
	 * Cycles the user has opened, keyed by the cluster label. Collapsed is the default because
	 * an expanded 16-node cycle is unreadable; opening one is a deliberate act.
	 */
	TSet<FString> ExpandedClusters;

	EContainerLayout ContainerLayout = EContainerLayout::Clustered;

	/**
	 * Least coupling that binds two containers into one ring.
	 *
	 * A control rather than a constant because there is no intrinsic grouping to find: coupling
	 * falls off smoothly, so this number decides the answer. See ClusterByCoupling.
	 */
	int64 ClusterCouplingThreshold = 100000;

	/**
	 * How many of the heaviest pak-to-pak edges to draw. 0 means all of them.
	 *
	 * The primary density control, not a nicety: real edge weights span several orders of
	 * magnitude and half the edges carry under 1% of the heaviest, so drawing all of them is a
	 * mesh nothing can be traced through.
	 *
	 * 50 rather than 20, which leaves a coupled group too few edges to hold together and
	 * degenerates into a hub and spokes, losing the grouping the view exists to show.
	 */
	int32 MaxVisibleEdges = 50;

	/** True when the nodes currently held are containers rather than assets. */
	bool bShowingContainers = false;

	/** True when AllNodes holds the whole-build graph, which no selection change invalidates. */
	bool bShowingAllAssets = false;

	/**
	 * Times the all-assets graph has actually been constructed.
	 *
	 * Exported so a script can hold the "a selection change moves the selection, it does not
	 * rebuild" guarantee: the widget's own build counter counts calls, which tick either way.
	 */
	int32 GraphRebuildCount = 0;

	/** The graph every lookup goes through. Shared, so holding it is enough to keep it valid. */
	TSharedPtr<const IAssetGraph> Graph;

	/** View transform */
	FVector2D ViewOffset;
	float ZoomLevel;

	/** Interaction state */
	bool bIsPanning;
	FVector2D LastMousePosition;
	FVector2D LastClickPosition;
	double LastClickTime;

	/** Right-mouse-button pan-vs-context tracking. RMB-down records the start position;
	 *  RMB-up shows the context menu only if the cursor didn't move (pure click), otherwise
	 *  the user was panning. */
	bool bRMBPotentialPan = false;
	bool bRMBDragged = false;
	FVector2D RMBDownScreenPos;

	/** Callback invoked when a node is double-clicked (set via SLATE_EVENT). */
	FOnNodeActivated OnNodeActivatedDelegate;

	/** Callback invoked to export a container's justifying assets (set via SLATE_EVENT). */
	FOnExportContainerAssets OnExportContainerAssetsDelegate;

	/** Raises OnExportContainerAssetsDelegate for the right-clicked container node. */
	void RequestContainerAssetExport(EContainerJustificationDirection Direction);

	/** Selected and hovered nodes */
	TSharedPtr<FGraphNode> SelectedNode;
	TSharedPtr<FGraphNode> HoveredNode;

	/** Find node at screen position */
	TSharedPtr<FGraphNode> FindNodeAtPosition(const FVector2D& ScreenPosition, const FGeometry& MyGeometry) const;

	/** Perform search (private helper) */
	void PerformSearch();

	/** Helper to copy tree to clipboard with specified options */
	void CopyTreeToClipboardHelper(TSharedPtr<FGraphNode> Node, bool bOnlyHighlighted, bool bShowSelectedMarker);

	/** Build tree text representation */
	void BuildTreeTextRecursive(TSharedPtr<FGraphNode> Node, int32 Indent, TSet<TSharedPtr<FGraphNode>>& Visited, FString& OutText, bool bOnlyHighlighted, int32 CurrentDepth = 0, int32 MaxDepth = 999) const;
	void BuildReferencerTreeTextRecursive(TSharedPtr<FGraphNode> Node, int32 Indent, TSet<TSharedPtr<FGraphNode>>& Visited, FString& OutText, bool bOnlyHighlighted, int32 CurrentDepth = 0, int32 MaxDepth = 999) const;

	/** Build reverse edge map for efficient incoming-edge queries (const to support mutable cache pattern) */
	void BuildReverseEdges() const;

	/**
	 * Bring SearchPaths up to date with the graph, the matches and the selection. Recomputes only
	 * what changed, so calling it on every selection change is cheap when nothing did.
	 */
	void ComputePathsToMatchedNodes();

	/** Search state */
	FText GraphSearchText;
	TSet<TSharedPtr<FGraphNode>> MatchedNodes;

	/** Nodes matching the asset-list filter. Separate from MatchedNodes, which the regex owns. */
	TSet<TSharedPtr<FGraphNode>> FilterHighlightedNodes;

	/** Path highlighting for the graph search, indexed like AllNodes. */
	IoStoreViewer::FSearchPathCache SearchPaths;

	/** Changes whenever MatchedNodes does, so SearchPaths can tell a new search from a click. */
	uint32 SearchMatchesVersion = 0;

	/** Reverse edge map: node -> set of nodes that depend on it (for efficient incoming edge queries) */
	mutable TMap<TSharedPtr<FGraphNode>, TArray<TSharedPtr<FGraphNode>>> ReverseEdges;

	/** Layout constants */
	static constexpr float NodeWidth = 200.0f;
	static constexpr float NodeHeight = 80.0f;
	static constexpr float HorizontalSpacing = 250.0f;
	static constexpr float VerticalSpacing = 120.0f;

	static constexpr int32 MaxClipboardDepth = 50;  // Maximum depth for clipboard copy operations

	/** Current depth limits for copy functions */
	int32 CurrentDependencyDepth = 1;
	int32 CurrentReferencerDepth = 0;
};

namespace IoStoreViewer
{
	/**
	 * The panel's search path sets over a plain node array, for callers that hold no panel.
	 *
	 * Empty when there is no selection or no match, as the panel draws no path then.
	 */
	FSearchPathSets ComputeSearchPathSets(const TArray<TSharedPtr<FGraphNode>>& Nodes,
		const TSet<TSharedPtr<FGraphNode>>& Matched, const TSharedPtr<FGraphNode>& Selected);

	/**
	 * Every chain of referencers from Node up to a node nothing references, Node first. A referencer already on
	 * the chain ends it there, so a cycle through the chain does not drop it.
	 *
	 * @param Include whether the edge Referencer -> Referenced belongs to a chain.
	 * @param MaxDepth referencer levels explored from Node.
	 */
	void CollectReferencerPaths(const TMap<TSharedPtr<FGraphNode>, TArray<TSharedPtr<FGraphNode>>>& ReverseEdges,
		const TSharedPtr<FGraphNode>& Node,
		TFunctionRef<bool(const TSharedPtr<FGraphNode>& Referencer, const TSharedPtr<FGraphNode>& Referenced)> Include,
		int32 MaxDepth, TArray<TArray<TSharedPtr<FGraphNode>>>& OutPaths);
}
