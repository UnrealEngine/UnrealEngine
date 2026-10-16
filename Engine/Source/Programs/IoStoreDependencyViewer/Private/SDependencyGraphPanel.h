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
	// Resolved once at node-creation time, which runs under the loader's DataLock. Painting,
	// tooltips and search read this instead of looking the name up in the loader's borrowed
	// maps: OnPaint runs every frame including while a load is rebuilding those maps, so a
	// lookup there would race with Canonicalize()'s Empty() and the worker threads' Add().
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

	/**
	 * Rebuild the graph from a root asset. InPackageIdToAsset must outlive the panel
	 * (or until the next RebuildGraph). Pass nullptr to clear.
	 */
	void RebuildGraph(TSharedPtr<FIoStoreAssetInfo> RootAsset,
		const TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>* InPackageIdToAsset,
		int32 DepthLimit,
		int32 ReferencerDepthLimit = 0);

	/** Rebuild graph showing all assets */
	void RebuildGraphAllAssets(const TArray<TSharedPtr<FIoStoreAssetInfo>>& Assets,
		TSharedPtr<FIoStoreAssetInfo> SelectedAsset);

	/** Rebuild graph showing container dependencies */
	void RebuildGraphContainers(const TArray<TSharedPtr<FIoStoreAssetInfo>>& AllAssets);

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
	 * Bind the lookup maps by pointer. Owner (FIoStoreLoader) keeps them alive for the
	 * panel's lifetime, so we store const refs via pointer instead of deep-copying the
	 * whole map on every selection (a million-entry TMap copy used to dominate selection
	 * latency). Pass nullptr to clear.
	 */
	// Invariant for all three borrowed accessors below: the panel reads the loader's maps on
	// the game thread only, between loads. A load in flight can Empty() them underneath it.
	void SetPackageIdToAssetMap(const TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>* InMap) { PackageIdToAssetPtr = InMap; }
	void SetReferencerMap(const TMap<FPackageId, TArray<FAssetDependency>>* InReferencerMap) { PackageIdToReferencersPtr = InReferencerMap; }

	/**
	 * Resolves a canonical asset to the variant in the preferred container type. Bound by
	 * the owner (which holds the FAssetCollection) so the panel stays decoupled from it.
	 */
	/**
	 * Resolves an asset's display name while holding the loader's DataLock. Bound by the owner
	 * so user-triggered paths (clipboard copy) can resolve a name safely; node labels use the
	 * cached FGraphNode::DisplayName instead and need no lookup at all.
	 */
	using FDisplayNameResolver = TFunction<FString(const TSharedPtr<FIoStoreAssetInfo>&)>;
	void SetDisplayNameResolver(FDisplayNameResolver InResolver) { DisplayNameResolver = MoveTemp(InResolver); }

	using FVariantResolver = TFunction<TSharedPtr<FIoStoreAssetInfo>(const TSharedPtr<FIoStoreAssetInfo>&, EContainerVariantPreference)>;
	void SetVariantResolver(FVariantResolver InResolver) { VariantResolver = MoveTemp(InResolver); }
	void SetContainerVariantPreference(EContainerVariantPreference InPreference) { ContainerVariantPreference = InPreference; }

private:
	/** Recursively create nodes for dependencies */
	void CreateDependencyNodes(TSharedPtr<FGraphNode> ParentNode, TSharedPtr<FIoStoreAssetInfo> ParentAsset,
		int32 CurrentDepth, int32 MaxDepth, TMap<FPackageId, TSharedPtr<FGraphNode>>& CreatedNodes,
		float& CurrentX, float& CurrentY, bool bIsRootCall = false);

	/** Recursively create nodes for referencers */
	void CreateReferencerNodes(TSharedPtr<FGraphNode> ChildNode, TSharedPtr<FIoStoreAssetInfo> ChildAsset,
		int32 CurrentDepth, int32 MaxDepth, TMap<FPackageId, TSharedPtr<FGraphNode>>& CreatedNodes,
		const TMap<FPackageId, TArray<FAssetDependency>>& ReferencerMap,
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
		return IoStoreViewer::GetDisplayFileName(InAsset, PackageIdToAssetPtr);
	}

	/**
	 * Null-safe lookup against the bound asset map, with the container-variant
	 * tie-breaker applied. Returns by value (not a pointer into the map) because the
	 * preferred variant lives in a different map than the canonical entry.
	 */
	TSharedPtr<FIoStoreAssetInfo> LookupAsset(const FPackageId& PackageId) const
	{
		return LookupAsset(PackageId, ContainerVariantPreference);
	}

	TSharedPtr<FIoStoreAssetInfo> LookupAsset(const FPackageId& PackageId, EContainerVariantPreference Preference) const
	{
		if (!PackageIdToAssetPtr)
		{
			return nullptr;
		}
		const TSharedPtr<FIoStoreAssetInfo>* Found = PackageIdToAssetPtr->Find(PackageId);
		if (!Found || !Found->IsValid())
		{
			return nullptr;
		}
		// The resolver returns its input when the asset is already the preferred variant; checking here
		// first keeps the TFunction and weak-pointer pin off the per-edge path of the container graph.
		const bool bIsPreferredVariant = (*Found)->IsOnDemandContainer() == (Preference == EContainerVariantPreference::OnDemandToc);
		return (VariantResolver && !bIsPreferredVariant) ? VariantResolver(*Found, Preference) : *Found;
	}

	FVariantResolver VariantResolver;
	FDisplayNameResolver DisplayNameResolver;
	EContainerVariantPreference ContainerVariantPreference = EContainerVariantPreference::Utoc;

	/** All nodes in the graph */
	TArray<TSharedPtr<FGraphNode>> AllNodes;

public:
	/** Node count, for scripted UI state dumps -- it is how a test sees that a rebuild happened. */
	int32 GetNodeCount() const { return AllNodes.Num(); }

private:

	/** Root node */
	TSharedPtr<FGraphNode> RootNode;

	/**
	 * Bound (not owned) lookup maps. The loader owns the underlying maps; we just borrow
	 * pointers to them. Stored as const pointers so RebuildGraph doesn't deep-copy
	 * a million+ entries on every selection.
	 */
	const TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>* PackageIdToAssetPtr = nullptr;
	const TMap<FPackageId, TArray<FAssetDependency>>* PackageIdToReferencersPtr = nullptr;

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
