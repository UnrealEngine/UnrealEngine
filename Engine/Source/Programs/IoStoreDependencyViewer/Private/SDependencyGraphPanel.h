// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SCanvas.h"
#include "ViewerPresentation.h"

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

	SLATE_BEGIN_ARGS(SDependencyGraphPanel) {}
		SLATE_EVENT(FOnNodeActivated, OnNodeActivated)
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

	/** Rebuild graph showing container dependencies, over every asset in the bound graph. */
	void RebuildGraphContainers();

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
	/** Recursively create nodes for dependencies */
	void CreateDependencyNodes(TSharedPtr<FGraphNode> ParentNode, TSharedPtr<FIoStoreAssetInfo> ParentAsset,
		int32 CurrentDepth, int32 MaxDepth, TMap<FPackageId, TSharedPtr<FGraphNode>>& CreatedNodes,
		float& CurrentX, float& CurrentY, bool bIsRootCall = false);

	/** Recursively create nodes for referencers */
	void CreateReferencerNodes(TSharedPtr<FGraphNode> ChildNode, TSharedPtr<FIoStoreAssetInfo> ChildAsset,
		int32 CurrentDepth, int32 MaxDepth, TMap<FPackageId, TSharedPtr<FGraphNode>>& CreatedNodes,
		float& CurrentX, float& CurrentY, bool bIsRootCall = false);

	/** Draw a node */
	void DrawNode(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32& LayerId,
		TSharedPtr<FGraphNode> Node) const;

	/** Draw a connection between nodes */
	void DrawConnection(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32& LayerId,
		const FVector2D& Start, const FVector2D& End, const FLinearColor& Color, float Thickness) const;

	/** Get screen space position for a node */
	FVector2D GetNodeScreenPosition(TSharedPtr<FGraphNode> Node) const;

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

public:
	/** Node count, for scripted UI state dumps -- it is how a test sees that a rebuild happened. */
	int32 GetNodeCount() const { return AllNodes.Num(); }

private:

	/** Root node */
	TSharedPtr<FGraphNode> RootNode;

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

	/** Helper to collect all unique reference paths from leaf nodes to target node */
	void CollectReferencePaths(TSharedPtr<FGraphNode> Node, TArray<TSharedPtr<FGraphNode>>& CurrentPath, TSet<TSharedPtr<FGraphNode>>& PathVisited, TArray<TArray<TSharedPtr<FGraphNode>>>& OutPaths, bool bOnlyHighlighted, int32 CurrentDepth, int32 MaxDepth) const;

	/** Build reverse edge map for efficient incoming-edge queries (const to support mutable cache pattern) */
	void BuildReverseEdges() const;

	/** Compute paths from selected to matched nodes */
	void ComputePathsToMatchedNodes();
	bool IsReachableFromSelected(TSharedPtr<FGraphNode> Node, TSet<TSharedPtr<FGraphNode>>& Visited) const;
	bool CanReachMatchedNode(TSharedPtr<FGraphNode> Node, TSet<TSharedPtr<FGraphNode>>& Visited) const;
	bool CanReachNode(TSharedPtr<FGraphNode> FromNode, TSharedPtr<FGraphNode> ToNode, TSet<TSharedPtr<FGraphNode>>& Visited) const;
	bool IsReachableFromMatched(TSharedPtr<FGraphNode> Node, TSet<TSharedPtr<FGraphNode>>& Visited) const;
	bool CanReachSelected(TSharedPtr<FGraphNode> Node, TSet<TSharedPtr<FGraphNode>>& Visited) const;

	/** Search state */
	FText GraphSearchText;
	TSet<TSharedPtr<FGraphNode>> MatchedNodes;

	/** Path highlighting state - nodes that can reach matched nodes */
	mutable TMap<TSharedPtr<FGraphNode>, bool> NodeCanReachMatched;
	mutable TMap<TSharedPtr<FGraphNode>, bool> NodeReachableFromSelected;
	mutable TMap<TSharedPtr<FGraphNode>, bool> NodeReachableFromMatched;
	mutable TMap<TSharedPtr<FGraphNode>, bool> NodeCanReachSelected;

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
