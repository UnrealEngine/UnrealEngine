// Copyright Epic Games, Inc. All Rights Reserved.

#include "SDependencyGraphPanel.h"
#include "ContainerGraph.h"
#include "IoStoreDependencyViewer.h"
#include "Rendering/DrawElements.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/AppStyle.h"
#include "Misc/Paths.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/IToolTip.h"
#include "Internationalization/Regex.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"

#define LOCTEXT_NAMESPACE "SDependencyGraphPanel"

void SDependencyGraphPanel::Construct(const FArguments& InArgs)
{
	ViewOffset = FVector2D(100, 100);
	ZoomLevel = 1.0f;
	bIsPanning = false;
	LastClickTime = 0.0;
	LastClickPosition = FVector2D::ZeroVector;
	OnNodeActivatedDelegate = InArgs._OnNodeActivated;
	OnExportContainerAssetsDelegate = InArgs._OnExportContainerAssets;

	// Enable tooltips by setting a dynamic tooltip text attribute
	// Use CreateSP instead of CreateRaw to track widget lifetime (prevents dangling pointer if tooltip evaluated after widget destroyed)
	SetToolTipText(TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateSP(this, &SDependencyGraphPanel::GetTooltipText)));
}

SDependencyGraphPanel::~SDependencyGraphPanel()
{
	// Clear all node references
	AllNodes.Empty();
	bEdgeCacheDirty = true;
	RootNode.Reset();
	SelectedNode.Reset();
	HoveredNode.Reset();
	Graph.Reset();
}

void SDependencyGraphPanel::RebuildGraph(TSharedPtr<FIoStoreAssetInfo> RootAsset,
	int32 DepthLimit,
	int32 ReferencerDepthLimit)
{
	bShowingContainers = false;
	bShowingAllAssets = false;
	// Clear existing graph
	AllNodes.Empty();
	bEdgeCacheDirty = true;
	RootNode.Reset();
	SelectedNode.Reset();
	HoveredNode.Reset();
	RightClickedNode.Reset();
	MatchedNodes.Empty();
	FilterHighlightedNodes.Empty();
	NodeCanReachMatched.Empty();
	NodeReachableFromSelected.Empty();
	NodeReachableFromMatched.Empty();
	NodeCanReachSelected.Empty();
	ReverseEdges.Empty();

	// Store depth limits for copy functions
	CurrentDependencyDepth = DepthLimit;
	CurrentReferencerDepth = ReferencerDepthLimit;

	if (!RootAsset.IsValid())
	{
		return;
	}

	// Create root node
	RootNode = MakeShared<FGraphNode>();
	RootNode->AssetInfo = RootAsset;
	RootNode->DisplayName = DisplayNameFor(RootAsset);
	RootNode->Position = FVector2D(0, 0);
	RootNode->Size = FVector2D(NodeWidth, NodeHeight);
	RootNode->bIsRoot = true;
	AllNodes.Add(RootNode);

	// Set root as selected by default
	SelectedNode = RootNode;

	// Track created nodes to avoid duplicates
	TMap<FPackageId, TSharedPtr<FGraphNode>> CreatedNodes;
	if (RootAsset->PackageId.IsValid())
	{
		CreatedNodes.Add(RootAsset->PackageId, RootNode);
	}

	// Build dependency tree (to the right)
	float DependencyX = HorizontalSpacing;
	float DependencyY = 0;
	CreateDependencyNodes(RootNode, RootAsset, 0, DepthLimit, CreatedNodes, DependencyX, DependencyY, true);

	// Build referencer tree (to the left) if depth > 0 and a graph is bound
	if (ReferencerDepthLimit > 0 && Graph.IsValid())
	{
		float ReferencerX = -HorizontalSpacing;
		float ReferencerY = 0;
		CreateReferencerNodes(RootNode, RootAsset, 0, ReferencerDepthLimit, CreatedNodes, ReferencerX, ReferencerY, true);
	}

	// Center the root node among all its children (both dependencies and referencers)
	if (AllNodes.Num() > 1)
	{
		float MinY = FLT_MAX;
		float MaxY = -FLT_MAX;

		for (const TSharedPtr<FGraphNode>& Node : AllNodes)
		{
			if (Node.IsValid() && Node != RootNode)
			{
				MinY = FMath::Min(MinY, Node->Position.Y);
				MaxY = FMath::Max(MaxY, Node->Position.Y);
			}
		}

		if (MinY < FLT_MAX && MaxY > -FLT_MAX)
		{
			RootNode->Position.Y = (MinY + MaxY) * 0.5f;
		}
	}

	// Build reverse edge map for efficient referencer queries
	BuildReverseEdges();

	// Re-apply search if there's search text
	PerformSearch();
}

void SDependencyGraphPanel::CreateDependencyNodes(TSharedPtr<FGraphNode> ParentNode, TSharedPtr<FIoStoreAssetInfo> ParentAsset,
	int32 CurrentDepth, int32 MaxDepth, TMap<FPackageId, TSharedPtr<FGraphNode>>& CreatedNodes,
	float& CurrentX, float& CurrentY, bool bIsRootCall)
{
	if (CurrentDepth >= MaxDepth || !ParentAsset.IsValid())
	{
		return;
	}

	float ChildX = ParentNode->Position.X + HorizontalSpacing;
	float StartY = CurrentY;

	// Process hard dependencies
	for (const FAssetDependency& Dependency : ParentAsset->HardDependencies)
	{
		TSharedPtr<FIoStoreAssetInfo> DepAssetPtr = LookupAsset(Dependency.PackageId);
		if (!DepAssetPtr.IsValid())
		{
			continue;
		}

		TSharedPtr<FIoStoreAssetInfo> DepAsset = DepAssetPtr;
		TSharedPtr<FGraphNode>* ExistingNodePtr = CreatedNodes.Find(Dependency.PackageId);

		if (ExistingNodePtr)
		{
			// Node already exists, just create the connection
			ParentNode->HardDependencies.Add(*ExistingNodePtr);
		}
		else
		{
			// Create new node
			TSharedPtr<FGraphNode> DepNode = MakeShared<FGraphNode>();
			DepNode->AssetInfo = DepAsset;
			DepNode->DisplayName = DisplayNameFor(DepAsset);
			DepNode->Position = FVector2D(ChildX, CurrentY);
			DepNode->Size = FVector2D(NodeWidth, NodeHeight);

			AllNodes.Add(DepNode);
			ParentNode->HardDependencies.Add(DepNode);

			if (Dependency.PackageId.IsValid())
			{
				CreatedNodes.Add(Dependency.PackageId, DepNode);
			}

			CurrentY += VerticalSpacing;

			// Recursively create children
			float ChildCurrentX = ChildX;
			CreateDependencyNodes(DepNode, DepAsset, CurrentDepth + 1, MaxDepth, CreatedNodes, ChildCurrentX, CurrentY);
		}
	}

	// Process soft dependencies
	for (const FAssetDependency& Dependency : ParentAsset->SoftDependencies)
	{
		TSharedPtr<FIoStoreAssetInfo> DepAssetPtr = LookupAsset(Dependency.PackageId);
		if (!DepAssetPtr.IsValid())
		{
			continue;
		}

		TSharedPtr<FIoStoreAssetInfo> DepAsset = DepAssetPtr;
		TSharedPtr<FGraphNode>* ExistingNodePtr = CreatedNodes.Find(Dependency.PackageId);

		if (ExistingNodePtr)
		{
			// Node already exists, just create the connection
			ParentNode->SoftDependencies.Add(*ExistingNodePtr);
		}
		else
		{
			// Create new node
			TSharedPtr<FGraphNode> DepNode = MakeShared<FGraphNode>();
			DepNode->AssetInfo = DepAsset;
			DepNode->DisplayName = DisplayNameFor(DepAsset);
			DepNode->Position = FVector2D(ChildX, CurrentY);
			DepNode->Size = FVector2D(NodeWidth, NodeHeight);

			AllNodes.Add(DepNode);
			ParentNode->SoftDependencies.Add(DepNode);

			if (Dependency.PackageId.IsValid())
			{
				CreatedNodes.Add(Dependency.PackageId, DepNode);
			}

			CurrentY += VerticalSpacing;

			// Recursively create children
			float ChildCurrentX = ChildX;
			CreateDependencyNodes(DepNode, DepAsset, CurrentDepth + 1, MaxDepth, CreatedNodes, ChildCurrentX, CurrentY);
		}
	}

	// Center parent node vertically among its children (skip root node)
	if (!bIsRootCall && CurrentY > StartY)
	{
		float MidY = (StartY + CurrentY - VerticalSpacing) * 0.5f;
		ParentNode->Position.Y = MidY;
	}
}

void SDependencyGraphPanel::CreateReferencerNodes(TSharedPtr<FGraphNode> ChildNode, TSharedPtr<FIoStoreAssetInfo> ChildAsset,
	int32 CurrentDepth, int32 MaxDepth, TMap<FPackageId, TSharedPtr<FGraphNode>>& CreatedNodes,
	float& CurrentX, float& CurrentY, bool bIsRootCall)
{
	if (CurrentDepth >= MaxDepth || !ChildAsset.IsValid() || !ChildAsset->PackageId.IsValid() || !Graph.IsValid())
	{
		return;
	}

	// By value, and held across the recursion below: one package's referencers, not the map.
	const TArray<FAssetDependency> Referencers = Graph->GetReferencersFor(ChildAsset->PackageId);
	if (Referencers.Num() == 0)
	{
		return;
	}

	float ParentX = ChildNode->Position.X - HorizontalSpacing;
	float StartY = CurrentY;

	// Process all referencers
	for (const FAssetDependency& Referencer : Referencers)
	{
		TSharedPtr<FIoStoreAssetInfo> RefAssetPtr = LookupAsset(Referencer.PackageId);
		if (!RefAssetPtr.IsValid())
		{
			continue;
		}

		TSharedPtr<FIoStoreAssetInfo> RefAsset = RefAssetPtr;
		TSharedPtr<FGraphNode>* ExistingNodePtr = CreatedNodes.Find(Referencer.PackageId);

		if (ExistingNodePtr)
		{
			// Node already exists, just create the connection
			// The connection goes from referencer to referenced
			if (Referencer.bIsSoftReference)
			{
				(*ExistingNodePtr)->SoftDependencies.Add(ChildNode);
			}
			else
			{
				(*ExistingNodePtr)->HardDependencies.Add(ChildNode);
			}
		}
		else
		{
			// Create new node
			TSharedPtr<FGraphNode> RefNode = MakeShared<FGraphNode>();
			RefNode->AssetInfo = RefAsset;
			RefNode->DisplayName = DisplayNameFor(RefAsset);
			RefNode->Position = FVector2D(ParentX, CurrentY);
			RefNode->Size = FVector2D(NodeWidth, NodeHeight);

			AllNodes.Add(RefNode);

			// The connection goes from referencer to referenced
			if (Referencer.bIsSoftReference)
			{
				RefNode->SoftDependencies.Add(ChildNode);
			}
			else
			{
				RefNode->HardDependencies.Add(ChildNode);
			}

			if (Referencer.PackageId.IsValid())
			{
				CreatedNodes.Add(Referencer.PackageId, RefNode);
			}

			CurrentY += VerticalSpacing;

			// Recursively create parent referencers
			float ParentCurrentX = ParentX;
			CreateReferencerNodes(RefNode, RefAsset, CurrentDepth + 1, MaxDepth, CreatedNodes, ParentCurrentX, CurrentY);
		}
	}

	// Center child node vertically among its referencers (skip root node)
	if (!bIsRootCall && CurrentY > StartY)
	{
		float MidY = (StartY + CurrentY - VerticalSpacing) * 0.5f;
		ChildNode->Position.Y = MidY;
	}
}

void SDependencyGraphPanel::RebuildGraphAllAssets(const TArray<TSharedPtr<FIoStoreAssetInfo>>& Assets,
	TSharedPtr<FIoStoreAssetInfo> SelectedAsset)
{
	bShowingContainers = false;
	bShowingAllAssets = true;
	// Clear existing graph
	AllNodes.Empty();
	bEdgeCacheDirty = true;
	RootNode.Reset();
	SelectedNode.Reset();
	HoveredNode.Reset();
	RightClickedNode.Reset();
	MatchedNodes.Empty();
	FilterHighlightedNodes.Empty();
	NodeCanReachMatched.Empty();
	NodeReachableFromSelected.Empty();
	NodeReachableFromMatched.Empty();
	NodeCanReachSelected.Empty();

	if (Assets.Num() == 0)
	{
		return;
	}

	++GraphRebuildCount;

	// Create nodes for all assets first
	TMap<FPackageId, TSharedPtr<FGraphNode>> CreatedNodes;
	for (const TSharedPtr<FIoStoreAssetInfo>& Asset : Assets)
	{
		if (Asset.IsValid() && Asset->PackageId.IsValid())
		{
			TSharedPtr<FGraphNode> Node = MakeShared<FGraphNode>();
			Node->AssetInfo = Asset;
			Node->DisplayName = DisplayNameFor(Asset);
			Node->Size = FVector2D(NodeWidth, NodeHeight);

			if (SelectedAsset.IsValid() && Asset == SelectedAsset)
			{
				Node->bIsRoot = true;
				SelectedNode = Node;
			}

			CreatedNodes.Add(Asset->PackageId, Node);
			AllNodes.Add(Node);
		}
	}

	// Build dependency connections
	for (const TSharedPtr<FIoStoreAssetInfo>& Asset : Assets)
	{
		if (!Asset.IsValid() || !Asset->PackageId.IsValid())
		{
			continue;
		}

		TSharedPtr<FGraphNode>* SourceNodePtr = CreatedNodes.Find(Asset->PackageId);
		if (!SourceNodePtr)
		{
			continue;
		}

		TSharedPtr<FGraphNode> SourceNode = *SourceNodePtr;

		// Connect hard dependencies
		for (const FAssetDependency& Dep : Asset->HardDependencies)
		{
			TSharedPtr<FGraphNode>* TargetNodePtr = CreatedNodes.Find(Dep.PackageId);
			if (TargetNodePtr)
			{
				SourceNode->HardDependencies.Add(*TargetNodePtr);
			}
		}

		// Connect soft dependencies
		for (const FAssetDependency& Dep : Asset->SoftDependencies)
		{
			TSharedPtr<FGraphNode>* TargetNodePtr = CreatedNodes.Find(Dep.PackageId);
			if (TargetNodePtr)
			{
				SourceNode->SoftDependencies.Add(*TargetNodePtr);
			}
		}
	}

	LayoutAllAssets();

	// Build reverse edge map for efficient referencer queries
	BuildReverseEdges();

	// Re-apply search if there's search text
	PerformSearch();
}

void SDependencyGraphPanel::RebuildGraphContainers()
{
	AllNodes.Empty();
	bEdgeCacheDirty = true;
	RootNode.Reset();
	SelectedNode.Reset();
	HoveredNode.Reset();
	RightClickedNode.Reset();
	MatchedNodes.Empty();
	FilterHighlightedNodes.Empty();
	NodeCanReachMatched.Empty();
	NodeReachableFromSelected.Empty();
	NodeReachableFromMatched.Empty();
	NodeCanReachSelected.Empty();

	// Keyed and valued by shared pointer, so leaving it populated would keep every node of the
	// asset graph we just dropped alive for as long as containers are on screen -- millions of
	// them after an All Assets view. Rebuilt below once the container nodes exist.
	ReverseEdges.Empty();

	bShowingContainers = true;
	bShowingAllAssets = false;

	if (!Graph.IsValid())
	{
		return;
	}

	// Edges, counts, cycles and the assets behind each edge all come from ContainerGraph.h, which
	// is tested on its own. This function is now only presentation: collapse, layout, labels.
	const FContainerGraph CG = BuildContainerGraph(*Graph);
	if (CG.Nodes.Num() == 0)
	{
		return;
	}

	// Which display node each container maps to. A container inside an unexpanded cycle maps to
	// that cycle's cluster node; everything else maps to itself.
	// The label doubles as the identity in ExpandedClusters and ToggleCluster, so size alone is
	// not enough: two independent cycles of equal size would share a key and open together, and a
	// script could not name one of them. The first member is stable because Cycles members are
	// sorted, so the label does not move between rebuilds.
	auto ClusterLabel = [&CG](int32 CycleIndex) -> FString
	{
		const TArray<int32>& Members = CG.Cycles[CycleIndex];
		const FString& First = CG.Nodes[Members[0]].Name;
		return FString::Printf(TEXT("%d paks (cycle from %s)"), Members.Num(), *First);
	};

	TArray<int32> CycleOf;
	TArray<FString> ReopenLabel;
	CycleOf.Init(INDEX_NONE, CG.Nodes.Num());
	ReopenLabel.SetNum(CG.Nodes.Num());
	for (int32 CycleIndex = 0; CycleIndex < CG.Cycles.Num(); ++CycleIndex)
	{
		const FString Label = ClusterLabel(CycleIndex);
		// Collapsing a cycle into one node exists to give the layered layout a topological order.
		// The clustered layout needs no such order -- it rings the cycle instead -- and collapsing
		// there would hide the structure the view is for: one cycle can carry nearly all of the
		// dependency weight, leaving a collapsed view of mostly-isolated boxes.
		const bool bExpanded = ContainerLayout == EContainerLayout::Clustered
			|| ExpandedClusters.Contains(Label);
		for (int32 Member : CG.Cycles[CycleIndex])
		{
			if (bExpanded)
			{
				ReopenLabel[Member] = Label;
			}
			else
			{
				CycleOf[Member] = CycleIndex;
			}
		}
	}

	TArray<TSharedPtr<FGraphNode>> DisplayNodeFor;   // per container
	DisplayNodeFor.Init(nullptr, CG.Nodes.Num());
	TMap<int32, TSharedPtr<FGraphNode>> ClusterNodes;

	for (int32 i = 0; i < CG.Nodes.Num(); ++i)
	{
		const int32 CycleIndex = CycleOf[i];
		if (CycleIndex != INDEX_NONE)
		{
			TSharedPtr<FGraphNode>& Cluster = ClusterNodes.FindOrAdd(CycleIndex);
			if (!Cluster.IsValid())
			{
				Cluster = MakeShared<FGraphNode>();
				Cluster->bIsContainer = true;
				Cluster->bIsCycleCluster = true;
				Cluster->ContainerName = ClusterLabel(CycleIndex);
				Cluster->DisplayName = Cluster->ContainerName + TEXT(" - double-click to open");
				Cluster->Size = FVector2D(NodeWidth, NodeHeight);
				for (int32 Member : CG.Cycles[CycleIndex])
				{
					Cluster->ClusterMembers.Add(CG.Nodes[Member].Name);
				}
				AllNodes.Add(Cluster);
			}
			DisplayNodeFor[i] = Cluster;
			continue;
		}

		TSharedPtr<FGraphNode> Node = MakeShared<FGraphNode>();
		Node->bIsContainer = true;
		Node->ContainerName = CG.Nodes[i].Name;
		Node->DisplayName = CG.Nodes[i].Name;
		Node->CollapsesToCluster = ReopenLabel[i];
		Node->Size = FVector2D(NodeWidth, NodeHeight);
		AllNodes.Add(Node);
		DisplayNodeFor[i] = Node;
	}

	// Aggregate the container edges onto display nodes. Collapsing turns every edge inside a
	// cycle into a self-edge, which is exactly the hairball being removed, so those are dropped.
	TMap<TPair<FGraphNode*, FGraphNode*>, TPair<int32, int32>> Aggregated;
	for (const FContainerEdge& Edge : CG.Edges)
	{
		const TSharedPtr<FGraphNode>& From = DisplayNodeFor[Edge.FromIndex];
		const TSharedPtr<FGraphNode>& To = DisplayNodeFor[Edge.ToIndex];
		if (From == To)
		{
			continue;
		}
		TPair<int32, int32>& Counts = Aggregated.FindOrAdd(TPair<FGraphNode*, FGraphNode*>(From.Get(), To.Get()));
		Counts.Key += Edge.HardCount;
		Counts.Value += Edge.SoftCount;
	}

	// Keep only the heaviest edges. Done on the aggregate rather than per source node, so the
	// cut is global -- a top-N taken per node would keep one trivial edge from every container
	// and still draw a mesh.
	if (MaxVisibleEdges > 0 && Aggregated.Num() > MaxVisibleEdges)
	{
		TArray<TPair<TPair<FGraphNode*, FGraphNode*>, TPair<int32, int32>>> Ranked;
		Ranked.Reserve(Aggregated.Num());
		for (const TPair<TPair<FGraphNode*, FGraphNode*>, TPair<int32, int32>>& Entry : Aggregated)
		{
			Ranked.Add(Entry);
		}
		// Ties broken on name. Ranked comes out of a TMap keyed by node pointer, so without this
		// the cut at MaxVisibleEdges is decided by heap addresses and the same build can draw a
		// different picture run to run -- the same reproducibility the clustering goes to trouble
		// for below.
		Ranked.Sort([](const TPair<TPair<FGraphNode*, FGraphNode*>, TPair<int32, int32>>& A,
			const TPair<TPair<FGraphNode*, FGraphNode*>, TPair<int32, int32>>& B)
		{
			const int32 WeightA = A.Value.Key + A.Value.Value;
			const int32 WeightB = B.Value.Key + B.Value.Value;
			if (WeightA != WeightB)
			{
				return WeightA > WeightB;
			}
			if (A.Key.Key->ContainerName != B.Key.Key->ContainerName)
			{
				return A.Key.Key->ContainerName < B.Key.Key->ContainerName;
			}
			return A.Key.Value->ContainerName < B.Key.Value->ContainerName;
		});

		TMap<TPair<FGraphNode*, FGraphNode*>, TPair<int32, int32>> Kept;
		for (int32 i = 0; i < MaxVisibleEdges && i < Ranked.Num(); ++i)
		{
			Kept.Add(Ranked[i].Key, Ranked[i].Value);
		}
		Aggregated = MoveTemp(Kept);
	}

	TMap<FGraphNode*, TSharedPtr<FGraphNode>> ByRaw;
	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		ByRaw.Add(Node.Get(), Node);
	}

	for (const TPair<TPair<FGraphNode*, FGraphNode*>, TPair<int32, int32>>& Entry : Aggregated)
	{
		const TSharedPtr<FGraphNode> From = ByRaw.FindRef(Entry.Key.Key);
		const TSharedPtr<FGraphNode> To = ByRaw.FindRef(Entry.Key.Value);
		if (!From.IsValid() || !To.IsValid())
		{
			continue;
		}
		if (Entry.Value.Key > 0)
		{
			From->HardDependencies.Add(To);
			From->HardDependencyCounts.Add(Entry.Value.Key);
		}
		if (Entry.Value.Value > 0)
		{
			From->SoftDependencies.Add(To);
			From->SoftDependencyCounts.Add(Entry.Value.Value);
		}
	}

	BuildReverseEdges();

	if (ContainerLayout == EContainerLayout::Clustered)
	{
		LayoutContainerClusters(CG, [&DisplayNodeFor](int32 Index)
		{
			return DisplayNodeFor.IsValidIndex(Index) ? DisplayNodeFor[Index] : nullptr;
		});
	}
	else
	{
		LayoutContainerGraph();
	}

	// The highlight state was cleared at the top of this function, so without this every rebuild
	// (layout, edge count, expanding a cycle) silently drops a search that is still typed in the
	// box. PerformSearch matches container names too, so the feature works here.
	PerformSearch();
}

void SDependencyGraphPanel::SetClusterCouplingThreshold(int64 InThreshold)
{
	const int64 Clamped = FMath::Max<int64>(0, InThreshold);
	if (ClusterCouplingThreshold != Clamped)
	{
		ClusterCouplingThreshold = Clamped;
		RebuildForLayoutChange();
	}
}

void SDependencyGraphPanel::SetMaxVisibleEdges(int32 InMax)
{
	const int32 Clamped = FMath::Max(0, InMax);
	if (MaxVisibleEdges != Clamped)
	{
		MaxVisibleEdges = Clamped;
		// Only RebuildGraphContainers reads MaxVisibleEdges, so rebuilding the all-assets layout
		// here would be a whole-build relayout for a control that cannot change what it draws.
		// The toolbar hides the control outside the container view, but the script action does not.
		if (bShowingContainers)
		{
			RebuildGraphContainers();
		}
	}
}

void SDependencyGraphPanel::LayoutAllAssets()
{
	// Laid out the same way as the container view: assets cluster by how tightly they reference
	// each other, and the layered alternative is the same longest-path layering.
	if (ContainerLayout != EContainerLayout::Clustered)
	{
		LayoutContainerGraph();
		return;
	}

	// ClusterByCoupling reads only Nodes.Num() and Edges, so the mirror carries nothing else: a
	// name or a size per node would outweigh the rest of it on a whole-build graph. Duplicate
	// edges are left in rather than deduplicated -- ClusterByCoupling sums coupling per pair
	// itself, so the extra entries change no result. This trades duplicated edge storage for
	// not allocating a dedup map here; it saves no hash lookups, because ClusterByCoupling
	// does a FindOrAdd per edge either way.
	FContainerGraph Mirror;
	Mirror.Nodes.AddDefaulted(AllNodes.Num());

	TMap<const FGraphNode*, int32> IndexOfNode;
	IndexOfNode.Reserve(AllNodes.Num());
	for (int32 Index = 0; Index < AllNodes.Num(); ++Index)
	{
		if (AllNodes[Index].IsValid())
		{
			IndexOfNode.Add(AllNodes[Index].Get(), Index);
		}
	}

	// Every dependency contributes at most one edge, and duplicates are deliberately kept (above),
	// so this is an exact upper bound. Without it the array reallocs its way up on a graph that
	// reaches millions of edges, copying every element each time.
	int32 EdgeUpperBound = 0;
	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		if (Node.IsValid())
		{
			EdgeUpperBound += Node->HardDependencies.Num() + Node->SoftDependencies.Num();
		}
	}
	Mirror.Edges.Reserve(EdgeUpperBound);

	for (int32 Index = 0; Index < AllNodes.Num(); ++Index)
	{
		const TSharedPtr<FGraphNode>& Node = AllNodes[Index];
		if (!Node.IsValid())
		{
			continue;
		}
		auto AddEdges = [&](const TArray<TWeakPtr<FGraphNode>>& Deps, bool bHard)
		{
			for (const TWeakPtr<FGraphNode>& Weak : Deps)
			{
				TSharedPtr<FGraphNode> Dep = Weak.Pin();
				if (!Dep.IsValid())
				{
					continue;
				}
				const int32* Target = IndexOfNode.Find(Dep.Get());
				if (!Target || *Target == Index)
				{
					continue;
				}
				FContainerEdge& Edge = Mirror.Edges.AddDefaulted_GetRef();
				Edge.FromIndex = Index;
				Edge.ToIndex = *Target;
				(bHard ? Edge.HardCount : Edge.SoftCount) += 1;
			}
		};
		AddEdges(Node->HardDependencies, true);
		AddEdges(Node->SoftDependencies, false);
	}

	LayoutContainerClusters(Mirror, [this](int32 Index)
	{
		return AllNodes.IsValidIndex(Index) ? AllNodes[Index] : nullptr;
	});
}

void SDependencyGraphPanel::RebuildForLayoutChange()
{
	// Both the container view and the all-assets view lay out through this code, so a layout
	// control has to rebuild whichever of them is on screen. Keying it on the container view
	// alone left the controls visible but inert in All Assets.
	if (bShowingContainers)
	{
		RebuildGraphContainers();
	}
	else if (bShowingAllAssets)
	{
		// The node set is unchanged, so this keeps the selection, the filter highlight and the
		// zoom across a layout change. It is not free -- it still rebuilds the index map and the
		// edge mirror and re-runs clustering -- but it skips reallocating every node.
		LayoutAllAssets();
	}
}

void SDependencyGraphPanel::SetContainerLayout(EContainerLayout InLayout)
{
	if (ContainerLayout != InLayout)
	{
		ContainerLayout = InLayout;
		RebuildForLayoutChange();
	}
}

void SDependencyGraphPanel::LayoutContainerClusters(
	const FContainerGraph& InContainerGraph,
	TFunctionRef<TSharedPtr<FGraphNode>(int32)> DisplayNodeFor)
{

	const TArray<FContainerCluster> Clusters = ClusterByCoupling(InContainerGraph, ClusterCouplingThreshold);
	if (Clusters.Num() == 0)
	{
		return;
	}

	// Ring radius grows with membership, with a floor so a two-member ring is still a ring.
	// Circumference has to fit the nodes themselves, so radius comes from node width rather than
	// member count alone -- sizing by count let labels overlap on the denser rings.
	auto RingRadius = [](int32 Members) -> float
	{
		const float Needed = Members * (NodeWidth + 70.0f);
		return FMath::Max(140.0f, Needed / (2.0f * PI));
	};

	// How much room a placed cluster actually takes. A lone member sits at the point rather than
	// on a ring, so charging it the ring floor below made the orbit several times wider than its
	// contents needed and shrank the whole picture to fit.
	auto ClusterExtent = [&RingRadius](int32 Members) -> float
	{
		return Members == 1 ? NodeWidth * 0.5f : RingRadius(Members);
	};

	// Place one cluster: members evenly around a circle, or at the point itself if alone.
	auto PlaceCluster = [&](const FContainerCluster& Cluster, const FVector2D& Centre)
	{
		const int32 Count = Cluster.Members.Num();
		if (Count == 1)
		{
			if (const TSharedPtr<FGraphNode> Node = DisplayNodeFor(Cluster.Members[0]))
			{
				Node->Position = Centre;
			}
			return;
		}
		const float Radius = RingRadius(Count);
		for (int32 i = 0; i < Count; ++i)
		{
			const float Angle = (2.0f * PI * i) / Count;
			if (const TSharedPtr<FGraphNode> Node = DisplayNodeFor(Cluster.Members[i]))
			{
				Node->Position = Centre + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;
			}
		}
	};

	// Containers left with no visible edge are parked in a column to the side. They are real and
	// worth showing, but giving them equal billing in the middle buries the structure -- most of
	// the canvas was spent on them before.
	// Referenced set built in one pass. The obvious form -- for each dependency-less node, scan
	// every other node for a reference to it -- is quadratic, which is invisible at a few dozen
	// containers and unusable at the millions of nodes an asset graph brings.
	TSet<const FGraphNode*> Referenced;
	Referenced.Reserve(AllNodes.Num());
	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		if (!Node.IsValid())
		{
			continue;
		}
		auto MarkAll = [&Referenced, &Node](const TArray<TWeakPtr<FGraphNode>>& Deps)
		{
			for (const TWeakPtr<FGraphNode>& Weak : Deps)
			{
				if (TSharedPtr<FGraphNode> Dep = Weak.Pin())
				{
					// A self-reference does not make a node connected to anything else.
					if (Dep != Node)
					{
						Referenced.Add(Dep.Get());
					}
				}
			}
		};
		MarkAll(Node->HardDependencies);
		MarkAll(Node->SoftDependencies);
	}

	TArray<TSharedPtr<FGraphNode>> Unconnected;
	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		if (Node.IsValid()
			&& Node->HardDependencies.Num() == 0
			&& Node->SoftDependencies.Num() == 0
			&& !Referenced.Contains(Node.Get()))
		{
			Unconnected.Add(Node);
		}
	}

	// The largest cluster takes the middle. Which one is centre matters less than that something
	// is: every other ring is then placed by how hard it pulls against what is already down.
	PlaceCluster(Clusters[0], FVector2D::ZeroVector);
	const float CentreRadius = ClusterExtent(Clusters[0].Members.Num());

	// Coupling from each remaining cluster to the centre, so the strongly tied ones are placed
	// first and land nearest.
	// One pass over the edges, not one pass per cluster. Rescanning every edge for each cluster is
	// O(clusters x edges), which is nothing for a few dozen containers and unreachable for an asset
	// graph, where no pair of assets clears the coupling threshold and every node is its own
	// cluster.
	TArray<int32> ClusterOfNode;
	ClusterOfNode.Init(INDEX_NONE, InContainerGraph.Nodes.Num());
	for (int32 ClusterIndex = 0; ClusterIndex < Clusters.Num(); ++ClusterIndex)
	{
		for (int32 Member : Clusters[ClusterIndex].Members)
		{
			if (ClusterOfNode.IsValidIndex(Member))
			{
				ClusterOfNode[Member] = ClusterIndex;
			}
		}
	}

	// Dense array, not a map: cluster indices are 1..Clusters.Num()-1, and with one cluster per
	// node the sort below would otherwise do several hash lookups per comparison, millions of
	// times over.
	TArray<int64> ToCentre;
	ToCentre.Init(0, Clusters.Num());
	for (const FContainerEdge& Edge : InContainerGraph.Edges)
	{
		if (!ClusterOfNode.IsValidIndex(Edge.FromIndex) || !ClusterOfNode.IsValidIndex(Edge.ToIndex))
		{
			continue;
		}
		const int32 FromCluster = ClusterOfNode[Edge.FromIndex];
		const int32 ToCluster = ClusterOfNode[Edge.ToIndex];
		// Exactly one end in the centre cluster: an edge inside the centre, or between two
		// satellites, says nothing about how hard this satellite pulls towards the middle.
		const int32 Satellite =
			(FromCluster == 0 && ToCluster > 0) ? ToCluster :
			(ToCluster == 0 && FromCluster > 0) ? FromCluster : INDEX_NONE;
		if (ToCentre.IsValidIndex(Satellite))
		{
			ToCentre[Satellite] += static_cast<int64>(Edge.HardCount) + Edge.SoftCount;
		}
	}

	TArray<int32> Satellites;
	Satellites.Reserve(FMath::Max(0, Clusters.Num() - 1));
	for (int32 ClusterIndex = 1; ClusterIndex < Clusters.Num(); ++ClusterIndex)
	{
		Satellites.Add(ClusterIndex);
	}
	Satellites.Sort([&ToCentre, &Clusters](int32 A, int32 B)
	{
		if (ToCentre[A] != ToCentre[B])
		{
			return ToCentre[A] > ToCentre[B];
		}
		// Ties broken on size then first member, so the picture does not reshuffle per rebuild.
		if (Clusters[A].Members.Num() != Clusters[B].Members.Num())
		{
			return Clusters[A].Members.Num() > Clusters[B].Members.Num();
		}
		return Clusters[A].Members[0] < Clusters[B].Members[0];
	});

	// Angular share proportional to the room each satellite needs, so a big ring is not crammed
	// against a singleton.
	float TotalWidth = 0.0f;
	for (int32 Index : Satellites)
	{
		TotalWidth += ClusterExtent(Clusters[Index].Members.Num()) * 2.0f + 80.0f;
	}
	if (TotalWidth <= 0.0f)
	{
		return;
	}

	float MaxSatelliteRadius = 0.0f;
	for (int32 Index : Satellites)
	{
		MaxSatelliteRadius = FMath::Max(MaxSatelliteRadius, ClusterExtent(Clusters[Index].Members.Num()));
	}
	// Far enough out to clear the centre ring, and far enough out that the circumference actually
	// fits TotalWidth. Without the second term the angular shares are proportional but too small:
	// 20 singleton satellites divide a circle that was only ever sized for the centre, and their
	// boxes overlap into an unreadable band.
	const float Orbit = FMath::Max(CentreRadius + MaxSatelliteRadius + 220.0f, TotalWidth / (2.0f * PI));

	float Cursor = 0.0f;
	for (int32 Index : Satellites)
	{
		const float Width = ClusterExtent(Clusters[Index].Members.Num()) * 2.0f + 80.0f;
		const float Angle = 2.0f * PI * ((Cursor + Width * 0.5f) / TotalWidth);
		Cursor += Width;
		PlaceCluster(Clusters[Index], FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Orbit);
	}

	// Parked last so the column sits clear of whatever the orbit used.
	const float ParkX = Orbit + MaxSatelliteRadius + 320.0f;
	for (int32 i = 0; i < Unconnected.Num(); ++i)
	{
		Unconnected[i]->Position = FVector2D(ParkX, (i - Unconnected.Num() * 0.5f) * (NodeHeight + 16.0f));
	}
}

bool SDependencyGraphPanel::ToggleCluster(const FString& Label)
{
	// The clustered layout rings every cycle open and rebuilds it that way regardless of
	// ExpandedClusters, so a collapse here would report success and change nothing.
	if (ContainerLayout == EContainerLayout::Clustered)
	{
		return false;
	}

	// Match either a collapsed cluster (open it) or a member of an open cycle (close it), so
	// one entry point covers both directions the way the double-click does.
	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		if (!Node.IsValid())
		{
			continue;
		}
		if (Node->IsCluster() && Node->ContainerName == Label)
		{
			ExpandedClusters.Add(Label);
			RebuildGraphContainers();
			return true;
		}
		if (Node->CollapsesToCluster == Label && !Label.IsEmpty())
		{
			ExpandedClusters.Remove(Label);
			RebuildGraphContainers();
			return true;
		}
	}
	return false;
}

void SDependencyGraphPanel::LayoutContainerGraph()
{
	// Layering is in ContainerGraph.h, where it is tested: it removes cycle-closing edges first, so
	// this is correct even when a cycle has been expanded here and the display graph is not a DAG.
	TMap<FGraphNode*, int32> IndexOf;
	IndexOf.Reserve(AllNodes.Num());
	for (int32 Index = 0; Index < AllNodes.Num(); ++Index)
	{
		if (AllNodes[Index].IsValid())
		{
			IndexOf.Add(AllNodes[Index].Get(), Index);
		}
	}

	TArray<TPair<int32, int32>> Edges;
	for (int32 Index = 0; Index < AllNodes.Num(); ++Index)
	{
		auto AddEdges = [&](const TArray<TWeakPtr<FGraphNode>>& Deps)
		{
			for (const TWeakPtr<FGraphNode>& WeakDep : Deps)
			{
				if (TSharedPtr<FGraphNode> Dep = WeakDep.Pin())
				{
					if (const int32* To = IndexOf.Find(Dep.Get()))
					{
						Edges.Emplace(Index, *To);
					}
				}
			}
		};
		if (!AllNodes[Index].IsValid())
		{
			continue;
		}
		AddEdges(AllNodes[Index]->HardDependencies);
		AddEdges(AllNodes[Index]->SoftDependencies);
	}

	const TArray<int32> Layers = AssignLayers(AllNodes.Num(), Edges);

	TMap<int32, int32> CountInLayer;
	for (int32 Index = 0; Index < AllNodes.Num(); ++Index)
	{
		if (!AllNodes[Index].IsValid())
		{
			continue;
		}
		const int32 Layer = Layers[Index];
		const int32 Row = CountInLayer.FindOrAdd(Layer)++;
		AllNodes[Index]->Position = FVector2D(Layer * HorizontalSpacing * 1.5f, Row * VerticalSpacing);
	}
}

void SDependencyGraphPanel::ClearSelectionInGraph()
{
	// A deselect in a view whose node set does not depend on the selection: drop the selection
	// and its path highlighting, keep the graph.
	SelectedNode.Reset();
	NodeReachableFromSelected.Empty();
	NodeCanReachSelected.Empty();
}

bool SDependencyGraphPanel::SelectBuiltAsset(const TSharedPtr<FIoStoreAssetInfo>& Asset)
{
	// Only the all-assets graph is selection-independent. Any other graph on screen -- containers,
	// or one asset's neighbourhood -- is built around something else and has to be rebuilt.
	if (!bShowingAllAssets || AllNodes.Num() == 0)
	{
		return false;
	}

	SelectedNode.Reset();
	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		if (Node.IsValid() && Node->AssetInfo == Asset)
		{
			SelectedNode = Node;
			break;
		}
	}

	ComputePathsToMatchedNodes();
	return true;
}

void SDependencyGraphPanel::FocusOnAsset(const TSharedPtr<FIoStoreAssetInfo>& Asset)
{
	if (!Asset.IsValid())
	{
		return;
	}

	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		if (Node.IsValid() && Node->AssetInfo == Asset)
		{
			// Readable zoom rather than the fitted one: focusing is how a single asset is found in
			// a graph too large to fit, so arriving zoomed out to the whole build would defeat it.
			ZoomLevel = 1.0f;
			// Zero before the first paint; centring against that puts the asset in the corner.
			const FVector2D ViewSize = FVector2D(GetTickSpaceGeometry().GetLocalSize());
			if (ViewSize.X > 0.0f && ViewSize.Y > 0.0f)
			{
				ViewOffset = ViewSize * 0.5f - (Node->Position + Node->Size * 0.5f) * ZoomLevel;
			}
			SelectedNode = Node;
			// Same bookkeeping every other selection path does, so path highlighting is not stale.
			ComputePathsToMatchedNodes();
			return;
		}
	}
}

void SDependencyGraphPanel::HighlightAssets(const TArray<TSharedPtr<FIoStoreAssetInfo>>& Assets, bool bHasActiveFilter)
{
	// Its own set, not MatchedNodes: the graph's regex search owns that one, and the two are set
	// by different events -- a rebuild re-runs the search, so sharing meant whichever ran last
	// wiped the other, and the path sets computed for one applied to the other.
	FilterHighlightedNodes.Empty();
	// An empty filter matches the whole list; lighting up every node says nothing.
	if (Assets.Num() == 0 || !bHasActiveFilter)
	{
		return;
	}

	TSet<const FIoStoreAssetInfo*> Wanted;
	Wanted.Reserve(Assets.Num());
	for (const TSharedPtr<FIoStoreAssetInfo>& Asset : Assets)
	{
		if (Asset.IsValid())
		{
			Wanted.Add(Asset.Get());
		}
	}

	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		if (Node.IsValid() && Node->AssetInfo.IsValid() && Wanted.Contains(Node->AssetInfo.Get()))
		{
			FilterHighlightedNodes.Add(Node);
		}
	}
}

void SDependencyGraphPanel::ZoomToFit()
{
	if (AllNodes.Num() == 0)
	{
		return;
	}

	// Find bounds
	FVector2D MinBounds(FLT_MAX, FLT_MAX);
	FVector2D MaxBounds(-FLT_MAX, -FLT_MAX);

	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		if (!Node.IsValid())
		{
			continue; // Skip invalid nodes
		}

		MinBounds.X = FMath::Min(MinBounds.X, Node->Position.X);
		MinBounds.Y = FMath::Min(MinBounds.Y, Node->Position.Y);
		MaxBounds.X = FMath::Max(MaxBounds.X, Node->Position.X + Node->Size.X);
		MaxBounds.Y = FMath::Max(MaxBounds.Y, Node->Position.Y + Node->Size.Y);
	}

	FVector2D GraphSize = MaxBounds - MinBounds;
	FVector2D ViewSize = FVector2D(GetTickSpaceGeometry().GetLocalSize());

	// Calculate zoom to fit, guarding against division by zero when nodes are aligned on an axis
	constexpr float MinGraphSize = 1.0f; // Minimum size to avoid division by zero
	float ZoomX = GraphSize.X > MinGraphSize ? (ViewSize.X - 100) / GraphSize.X : 1.0f;
	float ZoomY = GraphSize.Y > MinGraphSize ? (ViewSize.Y - 100) / GraphSize.Y : 1.0f;
	ZoomLevel = FMath::Min(ZoomX, ZoomY);
	ZoomLevel = FMath::Clamp(ZoomLevel, 0.02f, 2.0f);

	// Center the view
	ViewOffset = (ViewSize * 0.5f) - ((MinBounds + GraphSize * 0.5f) * ZoomLevel);
}

FVector2D SDependencyGraphPanel::GetNodeScreenPosition(const TSharedPtr<FGraphNode>& Node) const
{
	return Node->Position * ZoomLevel + ViewOffset;
}

void SDependencyGraphPanel::RefreshEdgeCache() const
{
	if (!bEdgeCacheDirty && HardEdgeCache.IsBuiltFor(AllNodes.Num()) && SoftEdgeCache.IsBuiltFor(AllNodes.Num()))
	{
		return;
	}

	const TMap<const FGraphNode*, int32> IndexOf = IoStoreViewer::MakeNodeIndex(AllNodes);
	const int32 Unresolved =
		IoStoreViewer::BuildEdgeIndexCache(AllNodes, IndexOf,
			[](const FGraphNode& Node) -> const TArray<TWeakPtr<FGraphNode>>& { return Node.HardDependencies; }, HardEdgeCache)
		+ IoStoreViewer::BuildEdgeIndexCache(AllNodes, IndexOf,
			[](const FGraphNode& Node) -> const TArray<TWeakPtr<FGraphNode>>& { return Node.SoftDependencies; }, SoftEdgeCache);
	bEdgeCacheDirty = false;

	// Every rebuild only links nodes it has added to AllNodes, so this should never fire.
	if (Unresolved > 0)
	{
		UE_LOGF(LogIoStoreDependencyViewer, Log, "%d graph edges lead outside the panel's nodes and will not be drawn", Unresolved);
	}
}

int32 SDependencyGraphPanel::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	// Enable clipping to prevent drawing outside this panel
	OutDrawElements.PushClip(FSlateClippingZone(AllottedGeometry));

	// Node positions are local to this panel (Position * Zoom + ViewOffset), so culling has to
	// test against the local rect. MyCullingRect is in absolute desktop space and comparing the
	// two silently passes everything.
	const FVector2D LocalSize = FVector2D(AllottedGeometry.GetLocalSize());
	const FSlateRect VisibleRect(0.0f, 0.0f, LocalSize.X, LocalSize.Y);
	const float CullMargin = IoStoreViewer::SplineCullMargin(ZoomLevel, AllottedGeometry.GetAccumulatedLayoutTransform().GetScale());

	// Draw background
	FSlateDrawElement::MakeBox(
		OutDrawElements,
		LayerId++,
		AllottedGeometry.ToPaintGeometry(),
		FAppStyle::GetBrush("WhiteBrush"),
		ESlateDrawEffect::None,
		FLinearColor(0.02f, 0.02f, 0.02f)
	);

	RefreshEdgeCache();

	// Edges read their endpoints from here: visiting each endpoint's own allocation is a cache miss
	// per edge, and at build scale almost every edge is culled.
	NodeScreenCentres.SetNumUninitialized(AllNodes.Num());
	for (int32 NodeIndex = 0; NodeIndex < AllNodes.Num(); ++NodeIndex)
	{
		const TSharedPtr<FGraphNode>& Node = AllNodes[NodeIndex];
		NodeScreenCentres[NodeIndex] = Node.IsValid()
			? GetNodeScreenPosition(Node) + Node->Size * ZoomLevel * 0.5f
			: FVector2D::ZeroVector;
	}

	// Draw connections first (below nodes)
	for (int32 NodeIndex = 0; NodeIndex < AllNodes.Num(); ++NodeIndex)
	{
		const TSharedPtr<FGraphNode>& Node = AllNodes[NodeIndex];
		if (!Node.IsValid())
		{
			continue; // Skip invalid nodes (defensive check matching later rendering code)
		}

		const FVector2D& StartPos = NodeScreenCentres[NodeIndex];

		// Endpoints are reached through AllNodes, which owns them, instead of by pinning the weak
		// edges: that was a refcount pair per edge per frame at build scale, mostly for culled edges.
		const TConstArrayView<int32> HardTargets = MakeArrayView(HardEdgeCache.Targets).Slice(
			HardEdgeCache.Offsets[NodeIndex], HardEdgeCache.Offsets[NodeIndex + 1] - HardEdgeCache.Offsets[NodeIndex]);
		const TConstArrayView<int32> SoftTargets = MakeArrayView(SoftEdgeCache.Targets).Slice(
			SoftEdgeCache.Offsets[NodeIndex], SoftEdgeCache.Offsets[NodeIndex + 1] - SoftEdgeCache.Offsets[NodeIndex]);

		// Draw hard dependencies
		for (int32 DepIndex = 0; DepIndex < HardTargets.Num(); ++DepIndex)
		{
			if (HardTargets[DepIndex] == INDEX_NONE)
			{
				continue;
			}
			const FVector2D& EndPos = NodeScreenCentres[HardTargets[DepIndex]];

			// An edge is culled by its own bounding box rather than by its endpoints, so a line
			// crossing the view with both ends outside it is still drawn.
			if (!IsSegmentVisible(StartPos, EndPos, VisibleRect, CullMargin))
			{
				continue;
			}
			const TSharedPtr<FGraphNode>& DepNode = AllNodes[HardTargets[DepIndex]];

			// Determine line color - Blue if this edge is on a path from selected to matched
			FLinearColor LineColor = FLinearColor(0.0f, 0.8f, 0.0f); // Default green

			// Highlight blue if this edge is part of a path
			bool bShouldHighlight = false;

			// Determine which side of the tree we're on
			if (SelectedNode.IsValid())
			{
				bool bIsRightSide = Node->Position.X >= SelectedNode->Position.X;

				if (bIsRightSide)
				{
					// Right side (dependencies): Check dependency path only
					bShouldHighlight = NodeReachableFromSelected.FindRef(Node) && NodeCanReachMatched.FindRef(DepNode);
				}
				else
				{
					// Left side (referencers): Check referencer path only
					// Both nodes must be reachable from a matched node
					bShouldHighlight = NodeReachableFromMatched.FindRef(Node) && NodeReachableFromMatched.FindRef(DepNode);
				}
			}

			if (bShouldHighlight)
			{
				LineColor = FLinearColor(0.0f, 0.4f, 0.9f); // Blue for path edges
			}

			// For container nodes, draw dependency count on the line (from parallel array)
			int32 HardCount = (DepIndex < Node->HardDependencyCounts.Num()) ? Node->HardDependencyCounts[DepIndex] : 0;

			// A pak pair usually has both kinds of crossing, and both edges are drawn between the
			// same two node centres -- so the second spline lands exactly on the first and the two
			// labels overprint each other. Draw the pair once here, with both counts, and let the
			// soft pass skip it.
			int32 PairedSoftCount = 0;
			if (Node->bIsContainer)
			{
				for (int32 SoftIndex = 0; SoftIndex < SoftTargets.Num(); ++SoftIndex)
				{
					if (SoftTargets[SoftIndex] == HardTargets[DepIndex])
					{
						PairedSoftCount = SoftIndex < Node->SoftDependencyCounts.Num()
							? Node->SoftDependencyCounts[SoftIndex] : 0;
						break;
					}
				}
			}

			// A pak edge is weighted and directed; an asset edge keeps the plain 2px line.
			DrawConnection(AllottedGeometry, OutDrawElements, LayerId, StartPos, EndPos, LineColor,
				Node->bIsContainer ? IoStoreViewer::ContainerEdgeThickness(HardCount + PairedSoftCount) : 2.0f,
				Node->bIsContainer);

			if (Node->bIsContainer && HardCount > 0)
			{
				FVector2D MidPoint = (StartPos + EndPos) * 0.5f;
				FSlateFontInfo FontInfo = FAppStyle::GetFontStyle("NormalFont");
				FontInfo.Size = FMath::Max(8.0f, 9.0f * ZoomLevel);

				FString CountText = PairedSoftCount > 0
					? FString::Printf(TEXT("H:%d S:%d"), HardCount, PairedSoftCount)
					: FString::Printf(TEXT("H:%d"), HardCount);

				FSlateDrawElement::MakeText(
					OutDrawElements,
					LayerId + 1,
					AllottedGeometry.ToPaintGeometry(FVector2f::ZeroVector, FSlateLayoutTransform(FVector2f(MidPoint))),
					CountText,
					FontInfo,
					ESlateDrawEffect::None,
					FLinearColor(0.0f, 1.0f, 0.0f)
				);
			}
		}

		// Draw soft dependencies
		for (int32 DepIndex = 0; DepIndex < SoftTargets.Num(); ++DepIndex)
		{
			if (SoftTargets[DepIndex] == INDEX_NONE)
			{
				continue;
			}
			// Already drawn, with both counts, by the hard pass above.
			if (Node->bIsContainer && HardTargets.Contains(SoftTargets[DepIndex]))
			{
				continue;
			}

			const FVector2D& EndPos = NodeScreenCentres[SoftTargets[DepIndex]];

			if (!IsSegmentVisible(StartPos, EndPos, VisibleRect, CullMargin))
			{
				continue;
			}
			const TSharedPtr<FGraphNode>& DepNode = AllNodes[SoftTargets[DepIndex]];

			// Determine line color - Blue if this edge is on a path from selected to matched
			FLinearColor LineColor = FLinearColor(0.9f, 0.6f, 0.0f); // Default orange

			// Highlight blue if this edge is part of a path
			bool bShouldHighlight = false;

			// Determine which side of the tree we're on
			if (SelectedNode.IsValid())
			{
				bool bIsRightSide = Node->Position.X >= SelectedNode->Position.X;

				if (bIsRightSide)
				{
					// Right side (dependencies): Check dependency path only
					bShouldHighlight = NodeReachableFromSelected.FindRef(Node) && NodeCanReachMatched.FindRef(DepNode);
				}
				else
				{
					// Left side (referencers): Check referencer path only
					// Both nodes must be reachable from a matched node
					bShouldHighlight = NodeReachableFromMatched.FindRef(Node) && NodeReachableFromMatched.FindRef(DepNode);
				}
			}

			if (bShouldHighlight)
			{
				LineColor = FLinearColor(0.0f, 0.4f, 0.9f); // Blue for path edges
			}

			// For container nodes, draw dependency count on the line (from parallel array)
			int32 SoftCount = (DepIndex < Node->SoftDependencyCounts.Num()) ? Node->SoftDependencyCounts[DepIndex] : 0;

			DrawConnection(AllottedGeometry, OutDrawElements, LayerId, StartPos, EndPos, LineColor,
				Node->bIsContainer ? IoStoreViewer::ContainerEdgeThickness(SoftCount) : 1.5f,
				Node->bIsContainer);

			if (Node->bIsContainer && SoftCount > 0)
			{
				FVector2D MidPoint = (StartPos + EndPos) * 0.5f;
				FSlateFontInfo FontInfo = FAppStyle::GetFontStyle("NormalFont");
				FontInfo.Size = FMath::Max(8.0f, 9.0f * ZoomLevel);

				FString CountText = FString::Printf(TEXT("S:%d"), SoftCount);

				FSlateDrawElement::MakeText(
					OutDrawElements,
					LayerId + 1,
					AllottedGeometry.ToPaintGeometry(FVector2f::ZeroVector, FSlateLayoutTransform(FVector2f(MidPoint))),
					CountText,
					FontInfo,
					ESlateDrawEffect::None,
					FLinearColor(0.9f, 0.6f, 0.0f)
				);
			}
		}
	}

	// Draw nodes
	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		if (!IsNodeVisible(Node, VisibleRect, CullMargin))
		{
			continue;
		}
		DrawNode(AllottedGeometry, OutDrawElements, LayerId, Node);
	}

	// Pop the clipping zone
	OutDrawElements.PopClip();

	return LayerId;
}

bool SDependencyGraphPanel::IsNodeVisible(const TSharedPtr<FGraphNode>& Node, const FSlateRect& CullingRect, float Margin) const
{
	if (!Node.IsValid())
	{
		return false;
	}

	const FVector2D TopLeft = GetNodeScreenPosition(Node);
	const FVector2D BottomRight = TopLeft + Node->Size * ZoomLevel;

	// Margin rather than the bare box: a node sitting just off screen still has edges drawn to it
	// whose arrowheads land inside the view.
	return IoStoreViewer::IsBoxVisible(
		TopLeft.X, TopLeft.Y, BottomRight.X, BottomRight.Y,
		CullingRect.Left, CullingRect.Top, CullingRect.Right, CullingRect.Bottom,
		Margin);
}

bool SDependencyGraphPanel::IsSegmentVisible(const FVector2D& Start, const FVector2D& End, const FSlateRect& CullingRect, float Margin) const
{
	// Margin covers the spline's bow and stroke off its chord; see IoStoreViewer::SplineCullMargin.
	// DrawConnection shapes its cubic from the same SplineControlPull the margin is derived from.
	return IoStoreViewer::IsSegmentVisible(
		Start.X, Start.Y, End.X, End.Y,
		CullingRect.Left, CullingRect.Top, CullingRect.Right, CullingRect.Bottom,
		Margin);
}

void SDependencyGraphPanel::DrawNode(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32& LayerId,
	TSharedPtr<FGraphNode> Node) const
{
	if (!Node.IsValid())
	{
		return;
	}

	// Handle container nodes differently
	if (Node->bIsContainer)
	{
		FVector2D ScreenPos = GetNodeScreenPosition(Node);
		FVector2D ScreenSize = Node->Size * ZoomLevel;

		const FLinearColor NodeColor = IoStoreViewer::GetContainerNodeColor(MatchedNodes.Contains(Node));

		// Draw node background
		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerId++,
			AllottedGeometry.ToPaintGeometry(FVector2f(ScreenSize), FSlateLayoutTransform(FVector2f(ScreenPos))),
			FAppStyle::GetBrush("WhiteBrush"),
			ESlateDrawEffect::None,
			NodeColor
		);

		// Same gate as asset nodes: zoomed out, the fixed-size border and label would cover the
		// fill, which is all that shows a search match.
		if (ScreenSize.X < MinLabelNodeWidthPixels)
		{
			return;
		}

		// Draw border
		TArray<FVector2f> BorderPoints;
		BorderPoints.Add(FVector2f(ScreenPos));
		BorderPoints.Add(FVector2f(ScreenPos + FVector2D(ScreenSize.X, 0)));
		BorderPoints.Add(FVector2f(ScreenPos + ScreenSize));
		BorderPoints.Add(FVector2f(ScreenPos + FVector2D(0, ScreenSize.Y)));
		BorderPoints.Add(FVector2f(ScreenPos));

		FSlateDrawElement::MakeLines(
			OutDrawElements,
			LayerId++,
			AllottedGeometry.ToPaintGeometry(),
			BorderPoints,
			ESlateDrawEffect::None,
			FLinearColor(0.3f, 0.3f, 0.3f),
			true,
			2.0f
		);

		// Draw container name
		FSlateFontInfo FontInfo = FAppStyle::GetFontStyle("NormalFont");
		FontInfo.Size = FMath::Max(8.0f, 10.0f * ZoomLevel);

		FString NodeText = Node->ContainerName;
		if (NodeText.Len() > 25)
		{
			NodeText = NodeText.Left(22) + TEXT("...");
		}

		FVector2D TextPos = ScreenPos + FVector2D(5 * ZoomLevel, 5 * ZoomLevel);
		FSlateDrawElement::MakeText(
			OutDrawElements,
			LayerId++,
			AllottedGeometry.ToPaintGeometry(FVector2f(ScreenSize), FSlateLayoutTransform(FVector2f(TextPos))),
			NodeText,
			FontInfo,
			ESlateDrawEffect::None,
			FLinearColor::White
		);

		return;
	}

	// Regular asset node
	if (!Node->AssetInfo.IsValid())
	{
		return;
	}

	FVector2D ScreenPos = GetNodeScreenPosition(Node);
	FVector2D ScreenSize = Node->Size * ZoomLevel;

	// Selection and regex-match colors deliberately take precedence over the
	// container-variant color below: the search highlight is what the user is actively
	// looking for, so it must never be masked by the variant tint.
	FLinearColor NodeColor;
	if (Node == SelectedNode)
	{
		NodeColor = FLinearColor(0.0f, 0.7f, 0.0f); // Green for selected
	}
	else if (MatchedNodes.Contains(Node) || FilterHighlightedNodes.Contains(Node))
	{
		NodeColor = IoStoreViewer::SearchMatchNodeColor;
	}
	else if (Node->AssetInfo.IsValid() && Node->AssetInfo->IsOnDemandContainer())
	{
		NodeColor = FLinearColor(0.55f, 0.15f, 0.7f); // Purple for .uondemandtoc content
	}
	else
	{
		NodeColor = FLinearColor(0.7f, 0.0f, 0.0f); // Red for .utoc / resident content
	}

	// Draw node background
	FSlateDrawElement::MakeBox(
		OutDrawElements,
		LayerId++,
		AllottedGeometry.ToPaintGeometry(FVector2f(ScreenSize), FSlateLayoutTransform(FVector2f(ScreenPos))),
		FAppStyle::GetBrush("WhiteBrush"),
		ESlateDrawEffect::None,
		NodeColor
	);

	// An antialiased polyline is by far the most expensive thing a node draws -- ~37 KB of render
	// data each, against ~2 KB for the box -- so a graph with thousands of nodes on screen cannot
	// afford one per node.
	//
	// Gated on apparent size: zoomed out the outline is indistinguishable from the filled box, so
	// dropping it costs nothing to read and keeps a whole-build graph affordable. Zoom in and the
	// detail comes back for the nodes actually being inspected.
	if (ScreenSize.X < MinLabelNodeWidthPixels)
	{
		return;
	}

	// Draw node border as an outline
	TArray<FVector2f> BorderPoints;
	BorderPoints.Add(FVector2f(ScreenPos)); // Top-left
	BorderPoints.Add(FVector2f(ScreenPos + FVector2D(ScreenSize.X, 0))); // Top-right
	BorderPoints.Add(FVector2f(ScreenPos + ScreenSize)); // Bottom-right
	BorderPoints.Add(FVector2f(ScreenPos + FVector2D(0, ScreenSize.Y))); // Bottom-left
	BorderPoints.Add(FVector2f(ScreenPos)); // Close the loop

	FSlateDrawElement::MakeLines(
		OutDrawElements,
		LayerId++,
		AllottedGeometry.ToPaintGeometry(),
		BorderPoints,
		ESlateDrawEffect::None,
		FLinearColor(0.2f, 0.2f, 0.2f), // Dark gray border
		true,
		2.0f // Border thickness
	);

	// Draw node text - Extract just the filename without path
	FSlateFontInfo FontInfo = FAppStyle::GetFontStyle("NormalFont");
	FontInfo.Size = FMath::Max(8.0f, 10.0f * ZoomLevel);

	// Extract just the filename from the full path
	FString FullPath = Node->DisplayName;
	FString NodeText = FPaths::GetCleanFilename(FullPath);

	// Remove extension if present
	if (NodeText.EndsWith(TEXT(".uasset")) || NodeText.EndsWith(TEXT(".umap")))
	{
		NodeText = FPaths::GetBaseFilename(NodeText);
	}

	// Truncate if still too long
	if (NodeText.Len() > 25)
	{
		NodeText = NodeText.Left(22) + TEXT("...");
	}

	FVector2D TextPos = ScreenPos + FVector2D(5 * ZoomLevel, 5 * ZoomLevel);
	FSlateDrawElement::MakeText(
		OutDrawElements,
		LayerId++,
		AllottedGeometry.ToPaintGeometry(FVector2f(ScreenSize), FSlateLayoutTransform(FVector2f(TextPos))),
		NodeText,
		FontInfo,
		ESlateDrawEffect::None,
		FLinearColor::White
	);

	// Draw size summary on its own line: "X.XX MB | Y.YY MB incl"
	// Surfaces transitive cost inline so users don't have to select+read the
	// info panel for each node. Inclusive == exclusive when no hard deps.
	FString SizeText = FString::Printf(
		TEXT("%.2f MB | %.2f MB incl"),
		Node->AssetInfo->Size / (1024.0 * 1024.0),
		Node->AssetInfo->InclusiveSize / (1024.0 * 1024.0));
	FVector2D SizeTextPos = ScreenPos + FVector2D(5 * ZoomLevel, ScreenSize.Y * 0.5f - 7 * ZoomLevel);
	FSlateDrawElement::MakeText(
		OutDrawElements,
		LayerId++,
		AllottedGeometry.ToPaintGeometry(FVector2f(ScreenSize), FSlateLayoutTransform(FVector2f(SizeTextPos))),
		SizeText,
		FontInfo,
		ESlateDrawEffect::None,
		FLinearColor(0.85f, 0.85f, 0.6f)
	);

	// Draw dependency count
	FString DepText = FString::Printf(TEXT("H:%d S:%d"),
		Node->AssetInfo->HardDependencies.Num(),
		Node->AssetInfo->SoftDependencies.Num());

	// ScreenSize already includes ZoomLevel (computed as Node->Size * ZoomLevel)
	// Apply ZoomLevel only to the constant offset, not to ScreenSize.Y again
	FVector2D DepTextPos = ScreenPos + FVector2D(5 * ZoomLevel, ScreenSize.Y - 20 * ZoomLevel);
	FSlateDrawElement::MakeText(
		OutDrawElements,
		LayerId++,
		AllottedGeometry.ToPaintGeometry(FVector2f(ScreenSize), FSlateLayoutTransform(FVector2f(DepTextPos))),
		DepText,
		FontInfo,
		ESlateDrawEffect::None,
		FLinearColor(0.7f, 0.7f, 0.7f)
	);
}

void SDependencyGraphPanel::DrawConnection(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32& LayerId,
	const FVector2D& Start, const FVector2D& End, const FLinearColor& Color, float Thickness, bool bArrowhead) const
{
	FVector2D SplineEndTangent = FVector2D::ZeroVector;

	if (bArrowhead)
	{
		// Container edges bow toward the middle of the view. On a ring layout straight chords all
		// cross the centre and each other, which is what made the original circular view
		// unreadable; curving them lets a dense bundle be followed by eye.
		const FVector2D Mid = (Start + End) * 0.5f;
		const FVector2D Along = End - Start;
		const FVector2D Normal = FVector2D(-Along.Y, Along.X).GetSafeNormal();
		// Bow proportional to span, so short hops stay near-straight and long chords curve most.
		const float Bow = FMath::Min(Along.Size() * 0.22f, IoStoreViewer::SplineBowCapPixels * ZoomLevel);
		const FVector2D Control = Mid + Normal * Bow;

		// Kept for the arrowhead below: it must point along the curve where it arrives, not along
		// the straight chord, or it sits at a visibly wrong angle to its own line.
		SplineEndTangent = End - (End + (Control - End) * IoStoreViewer::SplineControlPull);

		FSlateDrawElement::MakeCubicBezierSpline(
			OutDrawElements,
			LayerId++,
			AllottedGeometry.ToPaintGeometry(),
			FVector2f(Start),
			FVector2f(Start + (Control - Start) * IoStoreViewer::SplineControlPull),
			FVector2f(End + (Control - End) * IoStoreViewer::SplineControlPull),
			FVector2f(End),
			Thickness * ZoomLevel,
			ESlateDrawEffect::None,
			Color);
	}
	else
	{
		TArray<FVector2f> LinePoints;
		LinePoints.Add(FVector2f(Start));
		LinePoints.Add(FVector2f(End));

		FSlateDrawElement::MakeLines(
			OutDrawElements,
			LayerId++,
			AllottedGeometry.ToPaintGeometry(),
			LinePoints,
			ESlateDrawEffect::None,
			Color,
			true,
			Thickness * ZoomLevel
		);
	}

	if (!bArrowhead)
	{
		return;
	}

	// Direction matters for pak dependencies -- "chunk 30 needs chunk 100" and the reverse are
	// different facts, and with cycles present the reader cannot infer it from the layout.
	const FVector2D Along = End - Start;
	const float Length = Along.Size();
	if (Length < KINDA_SMALL_NUMBER)
	{
		return;
	}

	// Along the curve if one was drawn, else along the straight line.
	const FVector2D Unit = SplineEndTangent.IsNearlyZero()
		? Along / Length
		: SplineEndTangent.GetSafeNormal();
	const FVector2D Normal(-Unit.Y, Unit.X);

	// Stop short of the destination. Edges are drawn to node centres and nodes paint an opaque
	// background over them afterwards, so an arrowhead ending at the centre is covered completely
	// and the edge communicates no direction at all.
	//
	// The setback is where Unit leaves the node's box, not a fixed radius: nodes are several times
	// wider than they are tall, so backing off by half the width left arrows from above and below
	// floating clear of the node they point at. Endpoints are already in screen space, so the box
	// has to be scaled to match.
	const FVector2D HalfExtent = FVector2D(NodeWidth, NodeHeight) * 0.5f * ZoomLevel;
	const float ToEdgeX = FMath::Abs(Unit.X) > KINDA_SMALL_NUMBER ? HalfExtent.X / FMath::Abs(Unit.X) : TNumericLimits<float>::Max();
	const float ToEdgeY = FMath::Abs(Unit.Y) > KINDA_SMALL_NUMBER ? HalfExtent.Y / FMath::Abs(Unit.Y) : TNumericLimits<float>::Max();
	const FVector2D Tip = End - Unit * FMath::Min3(ToEdgeX, ToEdgeY, Length * 0.5f);
	// Scaled with the line so a heavy edge does not get a pinhead, and clamped so a short edge
	// is not swallowed by its own arrow.
	const float HeadLength = FMath::Min(14.0f * ZoomLevel + Thickness, Length * 0.4f);
	const float HeadWidth = HeadLength * 0.5f;

	TArray<FVector2f> Head;
	Head.Add(FVector2f(Tip - Unit * HeadLength + Normal * HeadWidth));
	Head.Add(FVector2f(Tip));
	Head.Add(FVector2f(Tip - Unit * HeadLength - Normal * HeadWidth));

	FSlateDrawElement::MakeLines(
		OutDrawElements,
		LayerId++,
		AllottedGeometry.ToPaintGeometry(),
		Head,
		ESlateDrawEffect::None,
		Color,
		true,
		FMath::Max(Thickness, 2.0f) * ZoomLevel
	);
}

FReply SDependencyGraphPanel::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		// Single-click handling lives here. Slate dispatches the second click of a double-click
		// to OnMouseButtonDoubleClick, not back through OnMouseButtonDown — that's where the
		// double-click activation lives.
		return FReply::Unhandled();
	}
	else if (MouseEvent.GetEffectingButton() == EKeys::MiddleMouseButton)
	{
		bIsPanning = true;
		LastMousePosition = FVector2D(MouseEvent.GetScreenSpacePosition());
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}
	else if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		// RMB starts a potential pan; we decide on RMB-up whether it was a pan or a context-menu click.
		bRMBPotentialPan = true;
		bRMBDragged = false;
		RMBDownScreenPos = FVector2D(MouseEvent.GetScreenSpacePosition());
		LastMousePosition = RMBDownScreenPos;

		FVector2D LocalMousePos = FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
		RightClickedNode = FindNodeAtPosition(LocalMousePos, MyGeometry);

		return FReply::Handled().CaptureMouse(SharedThis(this));
	}

	return FReply::Unhandled();
}

FReply SDependencyGraphPanel::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::MiddleMouseButton && bIsPanning)
	{
		bIsPanning = false;
		return FReply::Handled().ReleaseMouseCapture();
	}

	if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton && bRMBPotentialPan)
	{
		const bool bWasDragged = bRMBDragged;
		bRMBPotentialPan = false;
		bRMBDragged = false;

		// Pure RMB click (no drag) → show the context menu. Drag-and-release was a pan and
		// the user does not expect a menu after panning.
		if (!bWasDragged)
		{
			TSharedPtr<SWidget> MenuContent = OnGraphContextMenuOpening();
			if (MenuContent.IsValid())
			{
				FSlateApplication::Get().PushMenu(
					AsShared(),
					FWidgetPath(),
					MenuContent.ToSharedRef(),
					MouseEvent.GetScreenSpacePosition(),
					FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu)
				);
			}
		}
		return FReply::Handled().ReleaseMouseCapture();
	}

	return FReply::Unhandled();
}

FReply SDependencyGraphPanel::OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	const FVector2D LocalMousePos = FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	TSharedPtr<FGraphNode> ClickedNode = FindNodeAtPosition(LocalMousePos, MyGeometry);
	if (!ClickedNode.IsValid())
	{
		return FReply::Unhandled();
	}

	// A collapsed cycle opens instead of activating: it stands for several containers, so there
	// is no single asset to navigate to. Rebuilding is what applies it -- the collapse decision
	// lives in RebuildGraphContainers, which reads ExpandedClusters.
	if (ClickedNode->IsCluster())
	{
		ExpandedClusters.Add(ClickedNode->ContainerName);
		RebuildGraphContainers();
		return FReply::Handled();
	}

	// The way back out: any member of an open cycle closes it.
	if (!ClickedNode->CollapsesToCluster.IsEmpty())
	{
		ExpandedClusters.Remove(ClickedNode->CollapsesToCluster);
		RebuildGraphContainers();
		return FReply::Handled();
	}

	// Activate the node: select it and fire the delegate so the widget navigates to the asset
	// (same effect as picking it from the asset list).
	SelectedNode = ClickedNode;
	if (OnNodeActivatedDelegate.IsBound() && ClickedNode->AssetInfo.IsValid())
	{
		OnNodeActivatedDelegate.Execute(ClickedNode->AssetInfo);
	}
	return FReply::Handled();
}

FReply SDependencyGraphPanel::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bIsPanning)
	{
		FVector2D CurrentMousePosition = FVector2D(MouseEvent.GetScreenSpacePosition());
		FVector2D Delta = CurrentMousePosition - LastMousePosition;
		ViewOffset += Delta;
		LastMousePosition = CurrentMousePosition;
		return FReply::Handled();
	}

	if (bRMBPotentialPan)
	{
		FVector2D CurrentMousePosition = FVector2D(MouseEvent.GetScreenSpacePosition());
		FVector2D Delta = CurrentMousePosition - LastMousePosition;

		// Promote to pan once the cursor has moved past a small dead zone — small jitter on
		// click should not consume the context menu.
		const float DragThresholdPixels = 4.0f;
		if (!bRMBDragged && (CurrentMousePosition - RMBDownScreenPos).SizeSquared() > FMath::Square(DragThresholdPixels))
		{
			bRMBDragged = true;
			// Once the gesture is a pan, the node hit on RMB-down is no longer relevant —
			// clear it so a stray context menu (e.g., from another path) wouldn't operate
			// on a stale value.
			RightClickedNode.Reset();
		}

		if (bRMBDragged)
		{
			ViewOffset += Delta;
		}
		LastMousePosition = CurrentMousePosition;
		return FReply::Handled();
	}

	// Update hovered node for tooltip
	FVector2D LocalMousePos = FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	HoveredNode = FindNodeAtPosition(LocalMousePos, MyGeometry);
	return FReply::Unhandled();
}

FReply SDependencyGraphPanel::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	float WheelDelta = MouseEvent.GetWheelDelta();
	float NewZoom = ZoomLevel * (1.0f + WheelDelta * 0.1f);
	NewZoom = FMath::Clamp(NewZoom, 0.02f, 3.0f);

	// Zoom towards mouse position
	FVector2D MousePos = FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	FVector2D WorldPosBeforeZoom = (MousePos - ViewOffset) / ZoomLevel;
	ZoomLevel = NewZoom;
	ViewOffset = MousePos - (WorldPosBeforeZoom * ZoomLevel);

	return FReply::Handled();
}

void SDependencyGraphPanel::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	// Slate revokes mouse capture in scenarios we don't drive directly (Alt-Tab, popup
	// stealing focus, modal opening, focus loss). Reset all drag-state flags so the next
	// interaction starts clean — otherwise the panel could be "stuck" in a panning state
	// without a button held, or eat the next context menu.
	bIsPanning = false;
	bRMBPotentialPan = false;
	bRMBDragged = false;
	// Do NOT reset RightClickedNode here — pushing the RMB context menu popup IS what
	// triggers this capture-lost callback, so clearing the click target would always
	// fire BEFORE the user could click "Copy Asset", making that entry a no-op.
}

TSharedPtr<FGraphNode> SDependencyGraphPanel::FindNodeAtPosition(const FVector2D& ScreenPosition, const FGeometry& MyGeometry) const
{
	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		if (!Node.IsValid())
		{
			continue;
		}

		FVector2D NodeScreenPos = GetNodeScreenPosition(Node);
		FVector2D NodeScreenSize = Node->Size * ZoomLevel;

		// Check if point is inside node bounds
		if (ScreenPosition.X >= NodeScreenPos.X && ScreenPosition.X <= NodeScreenPos.X + NodeScreenSize.X &&
		    ScreenPosition.Y >= NodeScreenPos.Y && ScreenPosition.Y <= NodeScreenPos.Y + NodeScreenSize.Y)
		{
			return Node;
		}
	}

	return nullptr;
}

FText SDependencyGraphPanel::GetTooltipText() const
{
	// Return empty if no hovered node
	if (!HoveredNode.IsValid())
	{
		return FText::GetEmpty();
	}

	FString TooltipText;

	// Handle container nodes
	if (HoveredNode->bIsContainer)
	{
		// Count total dependencies from this container (using parallel arrays)
		int32 TotalHardDeps = 0;
		int32 TotalSoftDeps = 0;
		for (int32 DepIndex = 0; DepIndex < HoveredNode->HardDependencies.Num(); ++DepIndex)
		{
			if (HoveredNode->HardDependencies[DepIndex].Pin().IsValid())
			{
				if (DepIndex < HoveredNode->HardDependencyCounts.Num())
				{
					TotalHardDeps += HoveredNode->HardDependencyCounts[DepIndex];
				}
			}
		}
		for (int32 DepIndex = 0; DepIndex < HoveredNode->SoftDependencies.Num(); ++DepIndex)
		{
			if (HoveredNode->SoftDependencies[DepIndex].Pin().IsValid())
			{
				if (DepIndex < HoveredNode->SoftDependencyCounts.Num())
				{
					TotalSoftDeps += HoveredNode->SoftDependencyCounts[DepIndex];
				}
			}
		}

		TooltipText = FString::Printf(
			TEXT("Container: %s\n")
			TEXT("Total Hard Dependencies: %d\n")
			TEXT("Total Soft Dependencies: %d"),
			*HoveredNode->ContainerName,
			TotalHardDeps,
			TotalSoftDeps
		);
	}
	// Handle regular asset nodes
	else if (HoveredNode->AssetInfo.IsValid())
	{
		const TSharedPtr<FIoStoreAssetInfo>& Asset = HoveredNode->AssetInfo;

		// Convert ChunkId to string
		FString ChunkIdStr;
		Asset->ChunkId.ToString(ChunkIdStr);

		// Convert PackageId to string
		FString PackageIdStr = Asset->PackageId.IsValid() ?
			FString::Printf(TEXT("%016llX"), Asset->PackageId.Value()) :
			TEXT("Invalid");

		TooltipText = FString::Printf(
			TEXT("Asset: %s\n")
			TEXT("Chunk ID: %s\n")
			TEXT("Package ID: %s\n")
			TEXT("Container: %s\n")
			TEXT("Size: %.2f MB\n")
			TEXT("Compressed: %.2f MB\n")
			TEXT("Hard Dependencies: %d\n")
			TEXT("Soft Dependencies: %d"),
			*HoveredNode->DisplayName,
			*ChunkIdStr,
			*PackageIdStr,
			*Asset->ContainerName,
			Asset->Size / (1024.0f * 1024.0f),
			Asset->CompressedSize / (1024.0f * 1024.0f),
			Asset->HardDependencies.Num(),
			Asset->SoftDependencies.Num()
		);
	}
	else
	{
		return FText::GetEmpty();
	}

	return FText::FromString(TooltipText);
}

void SDependencyGraphPanel::OnGraphSearchTextChanged(const FText& InText)
{
	GraphSearchText = InText;
	PerformSearch();
}

void SDependencyGraphPanel::PerformSearch()
{
	MatchedNodes.Empty();

	FString SearchPattern = GraphSearchText.ToString();
	if (SearchPattern.IsEmpty())
	{
		return;
	}

	// Try to compile the regex pattern
	FRegexPattern Pattern(SearchPattern, ERegexPatternFlags::CaseInsensitive);

	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		if (!Node.IsValid())
		{
			continue;
		}

		bool bMatches = false;

		// For container nodes, match against container name
		if (Node->bIsContainer)
		{
			FRegexMatcher Matcher(Pattern, Node->ContainerName);
			if (Matcher.FindNext())
			{
				bMatches = true;
			}
		}
		// For asset nodes, match against filename, package name, or container name
		else if (Node->AssetInfo.IsValid())
		{
			// Match against filename
			FRegexMatcher FilenameMatcher(Pattern, Node->DisplayName);
			if (FilenameMatcher.FindNext())
			{
				bMatches = true;
			}

			// Match against package name
			if (!bMatches && !Node->AssetInfo->PackageName.IsEmpty())
			{
				FRegexMatcher PackageMatcher(Pattern, Node->AssetInfo->PackageName);
				if (PackageMatcher.FindNext())
				{
					bMatches = true;
				}
			}

			// Match against container name
			if (!bMatches && !Node->AssetInfo->ContainerName.IsEmpty())
			{
				FRegexMatcher ContainerMatcher(Pattern, Node->AssetInfo->ContainerName);
				if (ContainerMatcher.FindNext())
				{
					bMatches = true;
				}
			}
		}

		if (bMatches)
		{
			MatchedNodes.Add(Node);
		}
	}

	// Compute paths from selected node to matched nodes
	ComputePathsToMatchedNodes();
}

void SDependencyGraphPanel::BuildReverseEdges() const
{
	ReverseEdges.Empty();

	// Build reverse edge map for efficient incoming-edge queries (avoids O(N) scans per node)
	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		if (Node.IsValid())
		{
			// For each dependency of this node, add this node to its reverse edge list
			for (const TWeakPtr<FGraphNode>& WeakDep : Node->HardDependencies)
			{
				if (TSharedPtr<FGraphNode> Dep = WeakDep.Pin())
				{
					ReverseEdges.FindOrAdd(Dep).Add(Node);
				}
			}
			for (const TWeakPtr<FGraphNode>& WeakDep : Node->SoftDependencies)
			{
				if (TSharedPtr<FGraphNode> Dep = WeakDep.Pin())
				{
					ReverseEdges.FindOrAdd(Dep).Add(Node);
				}
			}
		}
	}
}

void SDependencyGraphPanel::ComputePathsToMatchedNodes()
{
	// Clear caches
	NodeCanReachMatched.Empty();
	NodeReachableFromSelected.Empty();
	NodeReachableFromMatched.Empty();
	NodeCanReachSelected.Empty();

	// No paths to compute if no selected node or no matched nodes
	if (!SelectedNode.IsValid() || MatchedNodes.Num() == 0)
	{
		return;
	}

	// Build reverse edges for efficient path computation
	BuildReverseEdges();

	// Pre-compute all reachability for both dependency and referencer trees
	for (const TSharedPtr<FGraphNode>& Node : AllNodes)
	{
		if (Node.IsValid())
		{
			TSet<TSharedPtr<FGraphNode>> Visited;

			// For dependency tree: Selected → Node → Matched
			CanReachMatchedNode(Node, Visited);
			Visited.Empty();
			IsReachableFromSelected(Node, Visited);

			// For referencer tree: Matched → Node → Selected
			Visited.Empty();
			IsReachableFromMatched(Node, Visited);
			Visited.Empty();
			CanReachSelected(Node, Visited);
		}
	}
}

bool SDependencyGraphPanel::IsReachableFromSelected(TSharedPtr<FGraphNode> Node, TSet<TSharedPtr<FGraphNode>>& Visited) const
{
	if (!Node.IsValid())
	{
		return false;
	}

	// Check cache
	if (NodeReachableFromSelected.Contains(Node))
	{
		return NodeReachableFromSelected[Node];
	}

	// Selected node is always reachable from itself
	if (Node == SelectedNode)
	{
		NodeReachableFromSelected.Add(Node, true);
		return true;
	}

	// Prevent infinite recursion
	if (Visited.Contains(Node))
	{
		return false;
	}
	Visited.Add(Node);

	bool bReachable = false;

	// Forward direction: Check if any node that points to this node is reachable from selected
	// This handles the dependency tree (Selected -> Dependency)
	for (const TSharedPtr<FGraphNode>& OtherNode : AllNodes)
	{
		if (!OtherNode.IsValid())
		{
			continue;
		}

		// Check if OtherNode has this Node as a dependency
		bool bOtherPointsToThis = OtherNode->HardDependencies.Contains(Node) ||
		                          OtherNode->SoftDependencies.Contains(Node);

		if (bOtherPointsToThis && IsReachableFromSelected(OtherNode, Visited))
		{
			bReachable = true;
			break;
		}
	}

	// Backward direction: Check if this node points to selected (directly or indirectly)
	// This handles the referencer tree (Referencer -> Selected)
	if (!bReachable)
	{
		TSet<TSharedPtr<FGraphNode>> BackwardVisited;
		if (CanReachNode(Node, SelectedNode, BackwardVisited))
		{
			bReachable = true;
		}
	}

	NodeReachableFromSelected.Add(Node, bReachable);
	return bReachable;
}

bool SDependencyGraphPanel::CanReachMatchedNode(TSharedPtr<FGraphNode> Node, TSet<TSharedPtr<FGraphNode>>& Visited) const
{
	if (!Node.IsValid())
	{
		return false;
	}

	// Check cache
	if (NodeCanReachMatched.Contains(Node))
	{
		return NodeCanReachMatched[Node];
	}

	// If this node is a matched node, it can reach a matched node (itself)
	if (MatchedNodes.Contains(Node))
	{
		NodeCanReachMatched.Add(Node, true);
		return true;
	}

	// Prevent infinite recursion
	if (Visited.Contains(Node))
	{
		return false;
	}
	Visited.Add(Node);

	// Check if any hard dependency can reach a matched node
	bool bCanReach = false;
	for (const TWeakPtr<FGraphNode>& WeakDep : Node->HardDependencies)
	{
		if (TSharedPtr<FGraphNode> Dep = WeakDep.Pin())
		{
			if (CanReachMatchedNode(Dep, Visited))
			{
				bCanReach = true;
				break;
			}
		}
	}

	// Check soft dependencies if no path found through hard dependencies
	if (!bCanReach)
	{
		for (const TWeakPtr<FGraphNode>& WeakDep : Node->SoftDependencies)
		{
			if (TSharedPtr<FGraphNode> Dep = WeakDep.Pin())
			{
				if (CanReachMatchedNode(Dep, Visited))
				{
					bCanReach = true;
					break;
				}
			}
		}
	}

	NodeCanReachMatched.Add(Node, bCanReach);
	return bCanReach;
}

bool SDependencyGraphPanel::CanReachNode(TSharedPtr<FGraphNode> FromNode, TSharedPtr<FGraphNode> ToNode, TSet<TSharedPtr<FGraphNode>>& Visited) const
{
	if (!FromNode.IsValid() || !ToNode.IsValid())
	{
		return false;
	}

	// Found the target
	if (FromNode == ToNode)
	{
		return true;
	}

	// Prevent infinite recursion
	if (Visited.Contains(FromNode))
	{
		return false;
	}
	Visited.Add(FromNode);

	// Check if any hard dependency can reach the target
	for (const TWeakPtr<FGraphNode>& WeakDep : FromNode->HardDependencies)
	{
		if (TSharedPtr<FGraphNode> Dep = WeakDep.Pin())
		{
			if (CanReachNode(Dep, ToNode, Visited))
			{
				return true;
			}
		}
	}

	// Check soft dependencies
	for (const TWeakPtr<FGraphNode>& WeakDep : FromNode->SoftDependencies)
	{
		if (TSharedPtr<FGraphNode> Dep = WeakDep.Pin())
		{
			if (CanReachNode(Dep, ToNode, Visited))
			{
				return true;
			}
		}
	}

	return false;
}

bool SDependencyGraphPanel::IsReachableFromMatched(TSharedPtr<FGraphNode> Node, TSet<TSharedPtr<FGraphNode>>& Visited) const
{
	if (!Node.IsValid())
	{
		return false;
	}

	// Check cache
	if (NodeReachableFromMatched.Contains(Node))
	{
		return NodeReachableFromMatched[Node];
	}

	// Matched nodes are reachable from themselves
	if (MatchedNodes.Contains(Node))
	{
		NodeReachableFromMatched.Add(Node, true);
		return true;
	}

	// Prevent infinite recursion
	if (Visited.Contains(Node))
	{
		return false;
	}
	Visited.Add(Node);

	// Check if any node that points to this node is reachable from a matched node
	// Use reverse edge map for O(1) incoming edge lookup instead of O(N) AllNodes scan
	bool bReachable = false;
	if (const TArray<TSharedPtr<FGraphNode>>* IncomingNodes = ReverseEdges.Find(Node))
	{
		for (const TSharedPtr<FGraphNode>& OtherNode : *IncomingNodes)
		{
			if (OtherNode.IsValid() && IsReachableFromMatched(OtherNode, Visited))
			{
				bReachable = true;
				break;
			}
		}
	}

	NodeReachableFromMatched.Add(Node, bReachable);
	return bReachable;
}

bool SDependencyGraphPanel::CanReachSelected(TSharedPtr<FGraphNode> Node, TSet<TSharedPtr<FGraphNode>>& Visited) const
{
	if (!Node.IsValid())
	{
		return false;
	}

	// Check cache
	if (NodeCanReachSelected.Contains(Node))
	{
		return NodeCanReachSelected[Node];
	}

	// If this node is the selected node, it can reach itself
	if (Node == SelectedNode)
	{
		NodeCanReachSelected.Add(Node, true);
		return true;
	}

	// Prevent infinite recursion
	if (Visited.Contains(Node))
	{
		return false;
	}
	Visited.Add(Node);

	// Check if any hard dependency can reach the selected node
	bool bCanReach = false;
	for (const TWeakPtr<FGraphNode>& WeakDep : Node->HardDependencies)
	{
		if (TSharedPtr<FGraphNode> Dep = WeakDep.Pin())
		{
			if (CanReachSelected(Dep, Visited))
			{
				bCanReach = true;
				break;
			}
		}
	}

	// Check soft dependencies if no path found through hard dependencies
	if (!bCanReach)
	{
		for (const TWeakPtr<FGraphNode>& WeakDep : Node->SoftDependencies)
		{
			if (TSharedPtr<FGraphNode> Dep = WeakDep.Pin())
			{
				if (CanReachSelected(Dep, Visited))
				{
					bCanReach = true;
					break;
				}
			}
		}
	}

	NodeCanReachSelected.Add(Node, bCanReach);
	return bCanReach;
}

TSharedPtr<SWidget> SDependencyGraphPanel::OnGraphContextMenuOpening()
{
	FMenuBuilder MenuBuilder(true, nullptr);

	// If we right-clicked on a node, show "Copy Asset" option first
	if (RightClickedNode.IsValid())
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CopyAsset", "Copy Asset"),
			LOCTEXT("CopyAssetTooltip", "Copy this asset's information to clipboard"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SDependencyGraphPanel::CopyNodeAssetToClipboard))
		);

		// The two directions are separate entries rather than one command with a prompt: on a base
		// chunk, incoming runs to over a million rows while outgoing is a couple of thousand, so
		// the expensive one should never be the accidental click.
		if (RightClickedNode->bIsContainer && OnExportContainerAssetsDelegate.IsBound())
		{
			MenuBuilder.AddSubMenu(
				LOCTEXT("ExportContainerAssets", "Export Assets"),
				LOCTEXT("ExportContainerAssetsTooltip",
					"Export the assets that justify this container's dependencies"),
				FNewMenuDelegate::CreateLambda([this](FMenuBuilder& SubMenu)
				{
					SubMenu.AddMenuEntry(
						LOCTEXT("ExportOutgoing", "Outgoing (what this depends on)"),
						LOCTEXT("ExportOutgoingTooltip",
							"Every reference from this container out to another"),
						FSlateIcon(),
						FUIAction(FExecuteAction::CreateSP(this,
							&SDependencyGraphPanel::RequestContainerAssetExport,
							EContainerJustificationDirection::Outgoing)));

					SubMenu.AddMenuEntry(
						LOCTEXT("ExportIncoming", "Incoming (what depends on this)"),
						LOCTEXT("ExportIncomingTooltip",
							"Every reference into this container. On a widely shared container this "
							"can run to over a million rows."),
						FSlateIcon(),
						FUIAction(FExecuteAction::CreateSP(this,
							&SDependencyGraphPanel::RequestContainerAssetExport,
							EContainerJustificationDirection::Incoming)));
				}));
		}

		MenuBuilder.AddSeparator();
	}

	MenuBuilder.AddMenuEntry(
		LOCTEXT("CopyEntireGraph", "Copy Entire Tree"),
		LOCTEXT("CopyEntireGraphTooltip", "Copy the entire dependency tree to clipboard"),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SDependencyGraphPanel::CopyEntireGraphToClipboard))
	);

	// Only show "Copy Highlighted Path" if there are matched nodes
	if (MatchedNodes.Num() > 0)
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CopyHighlightedPath", "Copy Highlighted Path"),
			LOCTEXT("CopyHighlightedPathTooltip", "Copy only the highlighted (blue) path to clipboard"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SDependencyGraphPanel::CopyHighlightedPathToClipboard))
		);
	}

	return MenuBuilder.MakeWidget();
}

void SDependencyGraphPanel::RequestContainerAssetExport(EContainerJustificationDirection Direction)
{
	// The menu is built from RightClickedNode, but the entry is executed later, so re-check rather
	// than trusting it still points at a container the graph can resolve.
	if (RightClickedNode.IsValid() && RightClickedNode->bIsContainer && !RightClickedNode->bIsCycleCluster)
	{
		OnExportContainerAssetsDelegate.ExecuteIfBound(RightClickedNode->ContainerName, Direction);
	}
}

void SDependencyGraphPanel::CopyTreeToClipboardHelper(TSharedPtr<FGraphNode> Node, bool bOnlyHighlighted, bool bShowSelectedMarker)
{
	if (!Node.IsValid())
	{
		return;
	}

	FString TreeText;

	// Build referencers (left side) - start at max depth and work outward to leaves at indent 0
	FString ReferencerText;
	TSet<TSharedPtr<FGraphNode>> ReferencerVisited;
	BuildReferencerTreeTextRecursive(Node, CurrentReferencerDepth, ReferencerVisited, ReferencerText, bOnlyHighlighted, 0, CurrentReferencerDepth);

	// Build dependencies (right side)
	FString DependencyText;
	TSet<TSharedPtr<FGraphNode>> DependencyVisited;
	BuildTreeTextRecursive(Node, 0, DependencyVisited, DependencyText, bOnlyHighlighted, 0, CurrentDependencyDepth + 1);

	// Combine sections
	if (!ReferencerText.IsEmpty())
	{
		TreeText += bOnlyHighlighted ? TEXT("=== REFERENCERS (paths to selected) ===\n") : TEXT("=== REFERENCERS ===\n");
		TreeText += ReferencerText;
		TreeText += TEXT("\n");
	}

	// Add explicit [SELECTED] marker if requested
	if (bShowSelectedMarker)
	{
		FString SelectedNodeInfo;
		if (Node->bIsContainer)
		{
			SelectedNodeInfo = FString::Printf(TEXT("[SELECTED] %s (Container)\n"), *Node->ContainerName);
		}
		else if (Node->AssetInfo.IsValid())
		{
			FString ChunkIdStr;
			Node->AssetInfo->ChunkId.ToString(ChunkIdStr);
			SelectedNodeInfo = FString::Printf(TEXT("[SELECTED] %s (0x%s) %s\n"),
				*Node->DisplayName,
				*ChunkIdStr,
				*Node->AssetInfo->ContainerName);
		}
		TreeText += SelectedNodeInfo;
	}

	if (!DependencyText.IsEmpty())
	{
		if (bShowSelectedMarker)
		{
			TreeText += TEXT("\n");
		}
		TreeText += bOnlyHighlighted ? TEXT("=== DEPENDENCIES (paths from selected) ===\n") : TEXT("=== DEPENDENCIES ===\n");
		TreeText += DependencyText;
	}

	if (!TreeText.IsEmpty())
	{
		FPlatformApplicationMisc::ClipboardCopy(*TreeText);
	}
}

void SDependencyGraphPanel::CopyEntireGraphToClipboard()
{
	if (!RootNode.IsValid())
	{
		// Fallback: For "All Assets" view or "Container" view, list all nodes
		if (AllNodes.Num() > 0)
		{
			FString TreeText;
			TSet<TSharedPtr<FGraphNode>> Visited;
			for (const TSharedPtr<FGraphNode>& Node : AllNodes)
			{
				if (Node.IsValid() && !Visited.Contains(Node))
				{
					BuildTreeTextRecursive(Node, 0, Visited, TreeText, false, 0, MaxClipboardDepth);
				}
			}
			if (!TreeText.IsEmpty())
			{
				FPlatformApplicationMisc::ClipboardCopy(*TreeText);
			}
		}
		return;
	}

	CopyTreeToClipboardHelper(RootNode, /*bOnlyHighlighted=*/false, /*bShowSelectedMarker=*/true);
}

void SDependencyGraphPanel::CopyHighlightedPathToClipboard()
{
	if (!SelectedNode.IsValid() || MatchedNodes.Num() == 0)
	{
		return;
	}

	CopyTreeToClipboardHelper(SelectedNode, /*bOnlyHighlighted=*/true, /*bShowSelectedMarker=*/true);
}

void SDependencyGraphPanel::CopyNodeAssetToClipboard()
{
	if (!RightClickedNode.IsValid())
	{
		return;
	}

	FString AssetText;

	// Handle container nodes
	if (RightClickedNode->bIsContainer)
	{
		// Count total dependencies from this container (using parallel arrays)
		int32 TotalHardDeps = 0;
		int32 TotalSoftDeps = 0;
		for (int32 DepIndex = 0; DepIndex < RightClickedNode->HardDependencies.Num(); ++DepIndex)
		{
			if (RightClickedNode->HardDependencies[DepIndex].Pin().IsValid())
			{
				if (DepIndex < RightClickedNode->HardDependencyCounts.Num())
				{
					TotalHardDeps += RightClickedNode->HardDependencyCounts[DepIndex];
				}
			}
		}
		for (int32 DepIndex = 0; DepIndex < RightClickedNode->SoftDependencies.Num(); ++DepIndex)
		{
			if (RightClickedNode->SoftDependencies[DepIndex].Pin().IsValid())
			{
				if (DepIndex < RightClickedNode->SoftDependencyCounts.Num())
				{
					TotalSoftDeps += RightClickedNode->SoftDependencyCounts[DepIndex];
				}
			}
		}

		AssetText = FString::Printf(
			TEXT("Container: %s\n")
			TEXT("Total Hard Dependencies: %d\n")
			TEXT("Total Soft Dependencies: %d"),
			*RightClickedNode->ContainerName,
			TotalHardDeps,
			TotalSoftDeps
		);
	}
	// Handle regular asset nodes
	else if (RightClickedNode->AssetInfo.IsValid())
	{
		const TSharedPtr<FIoStoreAssetInfo>& Asset = RightClickedNode->AssetInfo;

		// Convert ChunkId to string
		FString ChunkIdStr;
		Asset->ChunkId.ToString(ChunkIdStr);

		// Convert PackageId to string
		FString PackageIdStr = Asset->PackageId.IsValid() ?
			FString::Printf(TEXT("%016llX"), Asset->PackageId.Value()) :
			TEXT("Invalid");

		AssetText = FString::Printf(
			TEXT("Asset: %s\n")
			TEXT("Chunk ID: %s\n")
			TEXT("Package ID: %s\n")
			TEXT("Container: %s\n")
			TEXT("Size: %.2f MB\n")
			TEXT("Compressed: %.2f MB\n")
			TEXT("Compression: %s\n")
			TEXT("Partition: %d\n")
			TEXT("Hard Dependencies: %d\n")
			TEXT("Soft Dependencies: %d"),
			*RightClickedNode->DisplayName,
			*ChunkIdStr,
			*PackageIdStr,
			*Asset->ContainerName,
			Asset->Size / (1024.0f * 1024.0f),
			Asset->CompressedSize / (1024.0f * 1024.0f),
			Asset->bIsCompressed ? TEXT("Yes") : TEXT("No"),
			Asset->PartitionIndex,
			Asset->HardDependencies.Num(),
			Asset->SoftDependencies.Num()
		);

		// Add hard dependencies list
		if (Asset->HardDependencies.Num() > 0)
		{
			AssetText += TEXT("\n\nHard Dependencies:\n");
			for (const FAssetDependency& HardDep : Asset->HardDependencies)
			{
				// Try to find the dependency asset to get its chunk ID
				TSharedPtr<FIoStoreAssetInfo> DepAssetPtr = LookupAsset(HardDep.PackageId);
				if (DepAssetPtr.IsValid())
				{
					FString DepChunkIdStr;
					DepAssetPtr->ChunkId.ToString(DepChunkIdStr);
					AssetText += FString::Printf(TEXT("  - %s (0x%s)\n"),
						*DisplayNameFor(DepAssetPtr),
						*DepChunkIdStr);
				}
				else
				{
					// If we can't find the asset, just show the package name
					AssetText += FString::Printf(TEXT("  - %s\n"), *HardDep.PackageName);
				}
			}
		}

		// Add soft dependencies list
		if (Asset->SoftDependencies.Num() > 0)
		{
			AssetText += TEXT("\nSoft Dependencies:\n");
			for (const FAssetDependency& SoftDep : Asset->SoftDependencies)
			{
				// Try to find the dependency asset to get its chunk ID
				TSharedPtr<FIoStoreAssetInfo> DepAssetPtr = LookupAsset(SoftDep.PackageId);
				if (DepAssetPtr.IsValid())
				{
					FString DepChunkIdStr;
					DepAssetPtr->ChunkId.ToString(DepChunkIdStr);
					AssetText += FString::Printf(TEXT("  - %s (0x%s)\n"),
						*DisplayNameFor(DepAssetPtr),
						*DepChunkIdStr);
				}
				else
				{
					// If we can't find the asset, just show the package name
					AssetText += FString::Printf(TEXT("  - %s\n"), *SoftDep.PackageName);
				}
			}
		}
	}

	if (!AssetText.IsEmpty())
	{
		FPlatformApplicationMisc::ClipboardCopy(*AssetText);
	}
}

void SDependencyGraphPanel::BuildTreeTextRecursive(TSharedPtr<FGraphNode> Node, int32 Indent, TSet<TSharedPtr<FGraphNode>>& Visited, FString& OutText, bool bOnlyHighlighted, int32 CurrentDepth, int32 MaxDepth) const
{
	if (!Node.IsValid() || Visited.Contains(Node))
	{
		return;
	}

	// Check depth limit
	if (CurrentDepth >= MaxDepth)
	{
		return;
	}

	Visited.Add(Node);

	// Create indentation
	FString IndentStr;
	for (int32 i = 0; i < Indent; ++i)
	{
		IndentStr += TEXT("   ");
	}

	// Format node information
	FString NodeInfo;
	if (Node->bIsContainer)
	{
		NodeInfo = FString::Printf(TEXT("%s%s (Container)\n"), *IndentStr, *Node->ContainerName);
	}
	else if (Node->AssetInfo.IsValid())
	{
		FString ChunkIdStr;
		Node->AssetInfo->ChunkId.ToString(ChunkIdStr);

		NodeInfo = FString::Printf(TEXT("%s%s (0x%s) %s\n"),
			*IndentStr,
			*Node->DisplayName,
			*ChunkIdStr,
			*Node->AssetInfo->ContainerName);
	}

	OutText += NodeInfo;

	// Process dependencies
	TArray<TSharedPtr<FGraphNode>> DepsToProcess;

	// Combine hard and soft dependencies
	for (const TWeakPtr<FGraphNode>& WeakDep : Node->HardDependencies)
	{
		if (TSharedPtr<FGraphNode> Dep = WeakDep.Pin())
		{
			DepsToProcess.Add(Dep);
		}
	}
	for (const TWeakPtr<FGraphNode>& WeakDep : Node->SoftDependencies)
	{
		if (TSharedPtr<FGraphNode> Dep = WeakDep.Pin())
		{
			DepsToProcess.Add(Dep);
		}
	}

	for (const TSharedPtr<FGraphNode>& Dep : DepsToProcess)
	{
		if (!Dep.IsValid())
		{
			continue;
		}

		// If only showing highlighted path, check if this edge is highlighted
		if (bOnlyHighlighted)
		{
			bool bShouldInclude = false;

			if (SelectedNode.IsValid())
			{
				bool bIsRightSide = Node->Position.X >= SelectedNode->Position.X;

				if (bIsRightSide)
				{
					// Right side: use dependency path check
					bShouldInclude = NodeReachableFromSelected.FindRef(Node) && NodeCanReachMatched.FindRef(Dep);
				}
				else
				{
					// Left side: use referencer path check
					bShouldInclude = NodeReachableFromMatched.FindRef(Node) && NodeReachableFromMatched.FindRef(Dep);
				}
			}

			// Skip this dependency if it's not on the highlighted path
			if (!bShouldInclude)
			{
				continue;
			}
		}

		BuildTreeTextRecursive(Dep, Indent + 1, Visited, OutText, bOnlyHighlighted, CurrentDepth + 1, MaxDepth);
	}
}

void SDependencyGraphPanel::BuildReferencerTreeTextRecursive(TSharedPtr<FGraphNode> Node, int32 Indent, TSet<TSharedPtr<FGraphNode>>& Visited, FString& OutText, bool bOnlyHighlighted, int32 CurrentDepth, int32 MaxDepth) const
{
	if (!Node.IsValid())
	{
		return;
	}

	// Check depth limit
	if (CurrentDepth >= MaxDepth)
	{
		return;
	}

	// Collect all unique reference paths from leaf nodes to the selected node
	TArray<TArray<TSharedPtr<FGraphNode>>> AllPaths;
	TArray<TSharedPtr<FGraphNode>> CurrentPath;
	TSet<TSharedPtr<FGraphNode>> PathVisited;

	CollectReferencePaths(Node, CurrentPath, PathVisited, AllPaths, bOnlyHighlighted, 0, MaxDepth);

	// Print each path separately
	int32 PathIndex = 1;
	for (const TArray<TSharedPtr<FGraphNode>>& Path : AllPaths)
	{
		if (Path.Num() == 0)
		{
			continue;
		}

		// Header for each path
		if (AllPaths.Num() > 1)
		{
			OutText += FString::Printf(TEXT("\nReference Path %d of %d:\n"), PathIndex, AllPaths.Num());
		}

		// Print each node in the path in reverse order (leaf -> parent -> selected)
		// This shows the chain of references leading TO the selected asset
		for (int32 i = Path.Num() - 1; i >= 0; --i)
		{
			const TSharedPtr<FGraphNode>& PathNode = Path[i];

			// Simple indentation (3 spaces per level, matching dependency tree format)
			// Deepest indent for selected (i=0), least indent for leaf (i=Path.Num()-1)
			int32 IndentLevel = Path.Num() - 1 - i;
			FString IndentStr;
			for (int32 j = 0; j < IndentLevel; ++j)
			{
				IndentStr += TEXT("   ");
			}

			// Format node information (matching dependency tree format)
			if (PathNode->bIsContainer)
			{
				OutText += FString::Printf(TEXT("%s%s (Container)\n"), *IndentStr, *PathNode->ContainerName);
			}
			else if (PathNode->AssetInfo.IsValid())
			{
				FString ChunkIdStr;
				PathNode->AssetInfo->ChunkId.ToString(ChunkIdStr);
				OutText += FString::Printf(TEXT("%s%s (0x%s) %s\n"),
					*IndentStr,
					*PathNode->DisplayName,
					*ChunkIdStr,
					*PathNode->AssetInfo->ContainerName);
			}
		}

		PathIndex++;
	}
}

void SDependencyGraphPanel::CollectReferencePaths(
	TSharedPtr<FGraphNode> Node,
	TArray<TSharedPtr<FGraphNode>>& CurrentPath,
	TSet<TSharedPtr<FGraphNode>>& PathVisited,
	TArray<TArray<TSharedPtr<FGraphNode>>>& OutPaths,
	bool bOnlyHighlighted,
	int32 CurrentDepth,
	int32 MaxDepth) const
{
	if (!Node.IsValid() || PathVisited.Contains(Node))
	{
		return;
	}

	// Check depth limit (CurrentDepth is number of referencer levels from selected node)
	if (CurrentDepth > MaxDepth)
	{
		return;
	}

	// Add current node to the path
	CurrentPath.Add(Node);
	PathVisited.Add(Node);

	// Find all nodes that reference this node using ReverseEdges map (O(E) instead of O(N²))
	TArray<TSharedPtr<FGraphNode>> Referencers;
	if (const TArray<TSharedPtr<FGraphNode>>* IncomingNodes = ReverseEdges.Find(Node))
	{
		for (const TSharedPtr<FGraphNode>& OtherNode : *IncomingNodes)
		{
			if (!OtherNode.IsValid())
			{
				continue;
			}

			// If only showing highlighted path, check if this edge is highlighted
			if (bOnlyHighlighted)
			{
				bool bShouldInclude = NodeReachableFromMatched.FindRef(OtherNode) && NodeReachableFromMatched.FindRef(Node);
				if (!bShouldInclude)
				{
					continue;
				}
			}

			Referencers.Add(OtherNode);
		}
	}

	// If this is a leaf node (no referencers), save the current path
	if (Referencers.Num() == 0)
	{
		OutPaths.Add(CurrentPath);
	}
	else
	{
		// Recursively explore each referencer at next depth level
		for (const TSharedPtr<FGraphNode>& Referencer : Referencers)
		{
			CollectReferencePaths(Referencer, CurrentPath, PathVisited, OutPaths, bOnlyHighlighted, CurrentDepth + 1, MaxDepth);
		}
	}

	// Backtrack
	CurrentPath.Pop();
	PathVisited.Remove(Node);
}

#undef LOCTEXT_NAMESPACE
