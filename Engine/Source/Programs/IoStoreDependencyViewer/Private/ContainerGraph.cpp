// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ContainerGraph.h"

#include "IoStoreLoader.h"
#include "ViewerPresentation.h"
#include "Misc/PathViews.h"

namespace
{
	/** Key for the edge map; TPair of node indices hashes fine and keeps lookups off strings. */
	using FEdgeKey = TPair<int32, int32>;

	/**
	 * Tarjan's strongly-connected components, iterative.
	 *
	 * Iterative rather than recursive because the recursion depth is the length of the longest
	 * dependency chain between paks, which is build data and not something to trust a stack with.
	 */
	TArray<TArray<int32>> FindCycles(int32 NumNodes, const TArray<TArray<int32>>& Successors)
	{
		TArray<int32> Index, LowLink, StackPos;
		TArray<bool> OnStack;
		Index.Init(INDEX_NONE, NumNodes);
		LowLink.Init(0, NumNodes);
		OnStack.Init(false, NumNodes);

		TArray<int32> Stack;
		TArray<TArray<int32>> Components;
		int32 NextIndex = 0;

		// (node, next successor to visit)
		TArray<TPair<int32, int32>> Work;

		for (int32 Root = 0; Root < NumNodes; ++Root)
		{
			if (Index[Root] != INDEX_NONE)
			{
				continue;
			}

			Work.Reset();
			Work.Emplace(Root, 0);

			while (Work.Num() > 0)
			{
				const int32 Node = Work.Last().Key;
				int32& NextEdge = Work.Last().Value;

				if (NextEdge == 0)
				{
					Index[Node] = LowLink[Node] = NextIndex++;
					Stack.Push(Node);
					OnStack[Node] = true;
				}

				if (NextEdge < Successors[Node].Num())
				{
					const int32 Next = Successors[Node][NextEdge++];
					if (Index[Next] == INDEX_NONE)
					{
						Work.Emplace(Next, 0);
					}
					else if (OnStack[Next])
					{
						LowLink[Node] = FMath::Min(LowLink[Node], Index[Next]);
					}
					continue;
				}

				// Node is finished: fold its low-link into its parent, and close a root.
				Work.Pop();
				if (Work.Num() > 0)
				{
					const int32 Parent = Work.Last().Key;
					LowLink[Parent] = FMath::Min(LowLink[Parent], LowLink[Node]);
				}

				if (LowLink[Node] == Index[Node])
				{
					TArray<int32> Component;
					int32 Member = INDEX_NONE;
					do
					{
						Member = Stack.Pop();
						OnStack[Member] = false;
						Component.Add(Member);
					} while (Member != Node);

					// A single node is only a cycle if it depends on itself, which cannot happen
					// here: a self-edge means both assets are in the same container, and those
					// are not counted as crossings.
					if (Component.Num() > 1)
					{
						Component.Sort();
						Components.Add(MoveTemp(Component));
					}
				}
			}
		}

		return Components;
	}
}

TArray<FContainerCluster> ClusterByCoupling(const FContainerGraph& Graph, int64 MinCoupling)
{
	const int32 NumNodes = Graph.Nodes.Num();

	// Undirected coupling per unordered pair.
	TMap<TPair<int32, int32>, int64> Coupling;
	// Same tolerance AssignLayers documents: an edge naming a node that is not there is ignored
	// rather than indexed with. Shared by both passes over Edges below -- stated once, because
	// guarding only the first pass still leaves the second one indexing out of bounds.
	auto IsInRange = [NumNodes](const FContainerEdge& Edge)
	{
		return Edge.FromIndex >= 0 && Edge.FromIndex < NumNodes
			&& Edge.ToIndex >= 0 && Edge.ToIndex < NumNodes;
	};

	for (const FContainerEdge& Edge : Graph.Edges)
	{
		if (!IsInRange(Edge))
		{
			continue;
		}

		const int32 Low = FMath::Min(Edge.FromIndex, Edge.ToIndex);
		const int32 High = FMath::Max(Edge.FromIndex, Edge.ToIndex);
		Coupling.FindOrAdd(TPair<int32, int32>(Low, High)) +=
			static_cast<int64>(Edge.HardCount) + Edge.SoftCount;
	}

	// Union-find over the pairs that clear the threshold.
	TArray<int32> Parent;
	Parent.SetNum(NumNodes);
	for (int32 i = 0; i < NumNodes; ++i)
	{
		Parent[i] = i;
	}
	TFunction<int32(int32)> Find = [&Parent, &Find](int32 X) -> int32
	{
		while (Parent[X] != X)
		{
			Parent[X] = Parent[Parent[X]];   // halve the path as we go
			X = Parent[X];
		}
		return X;
	};

	for (const TPair<TPair<int32, int32>, int64>& Entry : Coupling)
	{
		if (Entry.Value < MinCoupling)
		{
			continue;
		}
		const int32 A = Find(Entry.Key.Key);
		const int32 B = Find(Entry.Key.Value);
		if (A != B)
		{
			Parent[A] = B;
		}
	}

	TMap<int32, FContainerCluster> ByRoot;
	for (int32 i = 0; i < NumNodes; ++i)
	{
		ByRoot.FindOrAdd(Find(i)).Members.Add(i);
	}

	// Internal weight counts an edge only when both ends landed in the same cluster.
	for (const FContainerEdge& Edge : Graph.Edges)
	{
		if (!IsInRange(Edge))
		{
			continue;
		}

		const int32 Root = Find(Edge.FromIndex);
		if (Root == Find(Edge.ToIndex))
		{
			ByRoot[Root].InternalWeight += static_cast<int64>(Edge.HardCount) + Edge.SoftCount;
		}
	}

	TArray<FContainerCluster> Clusters;
	ByRoot.GenerateValueArray(Clusters);
	for (FContainerCluster& Cluster : Clusters)
	{
		Cluster.Members.Sort();
	}
	// Largest first so a layout can place the dominant ring before the spokes; first-member index
	// breaks ties, because TMap iteration order is not something to depend on.
	Clusters.Sort([](const FContainerCluster& A, const FContainerCluster& B)
	{
		if (A.Members.Num() != B.Members.Num())
		{
			return A.Members.Num() > B.Members.Num();
		}
		return A.Members[0] < B.Members[0];
	});
	return Clusters;
}

FString ContainerIdentity(const FString& ContainerName)
{
	// Drop the container extension so a .utoc and its .uondemandtoc twin are one node. They share
	// every chunk id, so left separate they would duplicate the pak and show an edge to itself.
	//
	// Only these extensions, rather than whatever follows the last dot: callers pass names that
	// are already identities (graph node names, and the container the GUI right-clicked), so this
	// has to be idempotent. A generic strip keeps eating segments -- pakchunk1-Windows.v1 would
	// become pakchunk1-Windows and then match nothing in the graph.
	//
	// .o.utoc before .utoc, or the optional variant leaves a trailing ".o" behind.
	static const TCHAR* ContainerExtensions[] = { TEXT(".uondemandtoc"), TEXT(".o.utoc"), TEXT(".utoc") };

	FString Identity = ContainerName;
	for (const TCHAR* Extension : ContainerExtensions)
	{
		if (Identity.EndsWith(Extension, ESearchCase::IgnoreCase))
		{
			Identity.LeftChopInline(FCString::Strlen(Extension));
			break;
		}
	}
	return Identity;
}

int32 FContainerGraph::FindNode(const FString& Name) const
{
	return Nodes.IndexOfByPredicate(
		[&Name](const FContainerNode& Node) { return Node.Name == Name; });
}

const FContainerEdge* FContainerGraph::FindEdge(int32 FromIndex, int32 ToIndex) const
{
	return Edges.FindByPredicate([FromIndex, ToIndex](const FContainerEdge& Edge)
	{
		return Edge.FromIndex == FromIndex && Edge.ToIndex == ToIndex;
	});
}

int32 FContainerGraph::TotalCrossings() const
{
	int32 Total = 0;
	for (const FContainerEdge& Edge : Edges)
	{
		Total += Edge.HardCount + Edge.SoftCount;
	}
	return Total;
}

FContainerGraph BuildContainerGraph(const IAssetGraph& Graph, int32 SampleCap)
{
	FContainerGraph Result;
	TMap<FString, int32> NodeIndexByName;
	TMap<FEdgeKey, int32> EdgeIndexByKey;
	TSet<TPair<int32, FIoChunkId>> SeenInNode;

	// Keyed on the raw container name rather than the identity, so ContainerIdentity runs once per
	// distinct container instead of once per asset and once per resolved dependency: tens of calls
	// rather than millions, each of which allocates an FString to produce one of a few dozen
	// answers. This runs on the game thread every time the view rebuilds.
	TMap<FString, int32> NodeIndexByContainer;
	auto NodeIndexFor = [&](const FString& ContainerName) -> int32
	{
		if (const int32* Known = NodeIndexByContainer.Find(ContainerName))
		{
			return *Known;
		}

		const FString Identity = ContainerIdentity(ContainerName);
		int32 Index = INDEX_NONE;
		if (const int32* Existing = NodeIndexByName.Find(Identity))
		{
			Index = *Existing;
		}
		else
		{
			Index = Result.Nodes.Num();
			FContainerNode& Node = Result.Nodes.AddDefaulted_GetRef();
			Node.Name = Identity;
			NodeIndexByName.Add(Identity, Index);
		}
		NodeIndexByContainer.Add(ContainerName, Index);
		return Index;
	};

	// One pass. ForEachAsset holds whatever lock the graph needs for the whole walk, and on a
	// published view that is no lock at all.
	Graph.ForEachAsset([&](const TSharedPtr<FIoStoreAssetInfo>& Asset)
	{
		if (!Asset.IsValid())
		{
			return;
		}

		const int32 FromIndex = NodeIndexFor(Asset->ContainerName);

		// A .utoc and its .uondemandtoc twin list the same chunks, and the collection keeps one
		// entry per (container, chunk) rather than per chunk -- so collapsing the twins to one node
		// means the same chunk arrives here twice carrying the same dependency list. Counting it
		// once per node keeps the promises this header makes: one crossing per dependency, sizes
		// summed over the assets attributed to the container. FAssetCollection dedupes the twins
		// the same way on the referencer edges it builds (see its SeenReferencers pass).
		//
		// Keyed per node, not globally: a package genuinely present in two different paks is two
		// assets in two containers, and both of those are real.
		bool bAlreadyCounted = false;
		SeenInNode.Add(TPair<int32, FIoChunkId>(FromIndex, Asset->ChunkId), &bAlreadyCounted);
		if (bAlreadyCounted)
		{
			return;
		}

		FContainerNode& FromNode = Result.Nodes[FromIndex];
		++FromNode.AssetCount;
		FromNode.Size += Asset->Size;
		FromNode.CompressedSize += Asset->CompressedSize;

		auto AddCrossings = [&](const TArray<FAssetDependency>& Deps, bool bHard)
		{
			for (const FAssetDependency& Dep : Deps)
			{
				const TSharedPtr<FIoStoreAssetInfo> DepAsset = Graph.FindAssetByPackageId(Dep.PackageId);
				if (!DepAsset.IsValid())
				{
					// An unresolved package id names no container, so it cannot place an edge.
					continue;
				}

				const int32 ToIndex = NodeIndexFor(DepAsset->ContainerName);
				if (ToIndex == FromIndex)
				{
					continue;
				}

				const FEdgeKey Key(FromIndex, ToIndex);
				int32* EdgeIndex = EdgeIndexByKey.Find(Key);
				if (!EdgeIndex)
				{
					const int32 NewIndex = Result.Edges.Num();
					FContainerEdge& NewEdge = Result.Edges.AddDefaulted_GetRef();
					NewEdge.FromIndex = FromIndex;
					NewEdge.ToIndex = ToIndex;
					EdgeIndex = &EdgeIndexByKey.Add(Key, NewIndex);
				}

				FContainerEdge& Edge = Result.Edges[*EdgeIndex];
				(bHard ? Edge.HardCount : Edge.SoftCount) += 1;

				if (Edge.SampleJustifications.Num() < SampleCap)
				{
					Edge.SampleJustifications.Emplace(
						IoStoreViewer::GetDisplayFileName(Asset, &Graph),
						IoStoreViewer::GetDisplayFileName(DepAsset, &Graph));
				}
			}
		};

		AddCrossings(Asset->HardDependencies, true);
		AddCrossings(Asset->SoftDependencies, false);
	});

	// Cycles, and the back edges that close them.
	TArray<TArray<int32>> Successors;
	Successors.SetNum(Result.Nodes.Num());
	for (const FContainerEdge& Edge : Result.Edges)
	{
		Successors[Edge.FromIndex].Add(Edge.ToIndex);
	}
	Result.Cycles = FindCycles(Result.Nodes.Num(), Successors);

	// An edge is a back edge when both ends sit in the same cycle: that is the pair a tree layout
	// cannot draw without either marking it or collapsing the component.
	TArray<int32> ComponentOf;
	ComponentOf.Init(INDEX_NONE, Result.Nodes.Num());
	for (int32 CycleIndex = 0; CycleIndex < Result.Cycles.Num(); ++CycleIndex)
	{
		for (int32 Node : Result.Cycles[CycleIndex])
		{
			ComponentOf[Node] = CycleIndex;
		}
	}
	for (FContainerEdge& Edge : Result.Edges)
	{
		Edge.IsBackEdge = ComponentOf[Edge.FromIndex] != INDEX_NONE
			&& ComponentOf[Edge.FromIndex] == ComponentOf[Edge.ToIndex];
	}

	return Result;
}

TArray<TPair<FString, FString>> CollectEdgeJustifications(
	const IAssetGraph& Graph,
	const FString& FromContainer,
	const FString& ToContainer)
{
	const FString From = ContainerIdentity(FromContainer);
	const FString To = ContainerIdentity(ToContainer);

	TArray<TPair<FString, FString>> Pairs;
	// Same twin duplication BuildContainerGraph guards against -- this list has to agree with the
	// counts it produced, so it has to drop the same repeats.
	TSet<FIoChunkId> Seen;
	Graph.ForEachAsset([&](const TSharedPtr<FIoStoreAssetInfo>& Asset)
	{
		if (!Asset.IsValid() || ContainerIdentity(Asset->ContainerName) != From)
		{
			return;
		}

		bool bAlreadySeen = false;
		Seen.Add(Asset->ChunkId, &bAlreadySeen);
		if (bAlreadySeen)
		{
			return;
		}

		auto Collect = [&](const TArray<FAssetDependency>& Deps)
		{
			for (const FAssetDependency& Dep : Deps)
			{
				const TSharedPtr<FIoStoreAssetInfo> DepAsset = Graph.FindAssetByPackageId(Dep.PackageId);
				if (DepAsset.IsValid() && ContainerIdentity(DepAsset->ContainerName) == To)
				{
					Pairs.Emplace(
						IoStoreViewer::GetDisplayFileName(Asset, &Graph),
						IoStoreViewer::GetDisplayFileName(DepAsset, &Graph));
				}
			}
		};

		Collect(Asset->HardDependencies);
		Collect(Asset->SoftDependencies);
	});

	return Pairs;
}

TArray<FContainerJustification> CollectContainerJustifications(
	const IAssetGraph& Graph,
	const FString& Container,
	EContainerJustificationDirection Direction)
{
	const FString Subject = ContainerIdentity(Container);
	const bool bWantOutgoing = Direction != EContainerJustificationDirection::Incoming;
	const bool bWantIncoming = Direction != EContainerJustificationDirection::Outgoing;

	TArray<FContainerJustification> Rows;
	// Keyed per container, not globally: BuildContainerGraph counts a package shipped in two
	// genuinely different paks as an asset in each, so a global key would drop the patch chunk's rows.
	TMap<FString, TSet<FIoChunkId>> SeenByContainer;
	Graph.ForEachAsset([&](const TSharedPtr<FIoStoreAssetInfo>& Asset)
	{
		if (!Asset.IsValid())
		{
			return;
		}

		// Before the dedupe, not after: an asset with no dependencies can produce no row in either
		// direction, and letting one claim the container/chunk slot would skip a twin that does
		// carry the package's references.
		if (Asset->HardDependencies.Num() == 0 && Asset->SoftDependencies.Num() == 0)
		{
			return;
		}

		const FString Owner = ContainerIdentity(Asset->ContainerName);
		const bool bOwnedBySubject = Owner == Subject;

		// Drop assets the chosen direction can produce no row for before paying for the dedupe
		// bookkeeping -- for one direction that is most of the graph.
		if (bOwnedBySubject ? !bWantOutgoing : !bWantIncoming)
		{
			return;
		}

		bool bAlreadySeen = false;
		SeenByContainer.FindOrAdd(Owner).Add(Asset->ChunkId, &bAlreadySeen);
		if (bAlreadySeen)
		{
			return;
		}

		auto Collect = [&](const TArray<FAssetDependency>& Deps)
		{
			for (const FAssetDependency& Dep : Deps)
			{
				const TSharedPtr<FIoStoreAssetInfo> DepAsset = Graph.FindAssetByPackageId(Dep.PackageId);
				if (!DepAsset.IsValid())
				{
					continue;
				}

				const FString DepOwner = ContainerIdentity(DepAsset->ContainerName);
				if (DepOwner == Owner)
				{
					continue;
				}

				if (bOwnedBySubject)
				{
					Rows.Add({
						IoStoreViewer::GetDisplayFileName(Asset, &Graph),
						IoStoreViewer::GetDisplayFileName(DepAsset, &Graph),
						DepOwner,
						true });
				}
				else if (DepOwner == Subject)
				{
					Rows.Add({
						IoStoreViewer::GetDisplayFileName(Asset, &Graph),
						IoStoreViewer::GetDisplayFileName(DepAsset, &Graph),
						Owner,
						false });
				}
			}
		};

		Collect(Asset->HardDependencies);
		Collect(Asset->SoftDependencies);
	});

	return Rows;
}

TArray<int32> AssignLayers(int32 NumNodes, const TArray<TPair<int32, int32>>& Edges)
{
	TArray<int32> Layers;
	if (NumNodes <= 0)
	{
		return Layers;
	}
	Layers.AddZeroed(NumNodes);

	TArray<TArray<int32>> Adjacency;
	Adjacency.AddDefaulted(NumNodes);
	for (const TPair<int32, int32>& Edge : Edges)
	{
		const bool bInRange =
			Edge.Key >= 0 && Edge.Key < NumNodes && Edge.Value >= 0 && Edge.Value < NumNodes;
		if (bInRange && Edge.Key != Edge.Value)
		{
			Adjacency[Edge.Key].AddUnique(Edge.Value);
		}
	}

	// Cycle removal: an iterative depth-first walk, dropping every edge that reaches a node still
	// on the current path. Those are exactly the edges that close a cycle, and removing them is
	// what leaves a DAG to layer. Iterative because a pak graph can be deep enough to blow a
	// recursive walk's stack.
	enum class EVisitState : uint8 { Unvisited, OnPath, Done };
	TArray<EVisitState> State;
	State.Init(EVisitState::Unvisited, NumNodes);

	TArray<TArray<int32>> Kept;
	Kept.AddDefaulted(NumNodes);

	// (node, index of the next neighbour to consider)
	TArray<TPair<int32, int32>> Stack;
	for (int32 Root = 0; Root < NumNodes; ++Root)
	{
		if (State[Root] != EVisitState::Unvisited)
		{
			continue;
		}

		State[Root] = EVisitState::OnPath;
		Stack.Emplace(Root, 0);
		while (Stack.Num() > 0)
		{
			TPair<int32, int32>& Top = Stack.Last();
			const int32 Node = Top.Key;
			if (Top.Value >= Adjacency[Node].Num())
			{
				State[Node] = EVisitState::Done;
				Stack.Pop();
				continue;
			}

			const int32 Next = Adjacency[Node][Top.Value++];
			if (State[Next] == EVisitState::OnPath)
			{
				continue;
			}

			Kept[Node].Add(Next);
			if (State[Next] == EVisitState::Unvisited)
			{
				State[Next] = EVisitState::OnPath;
				Stack.Emplace(Next, 0);
			}
		}
	}

	// Longest path by Kahn order over the kept edges. One pass, and exact -- the relaxation it
	// replaces was bounded by a pass count and so was only exact by luck.
	TArray<int32> InDegree;
	InDegree.AddZeroed(NumNodes);
	for (int32 Node = 0; Node < NumNodes; ++Node)
	{
		for (int32 Next : Kept[Node])
		{
			++InDegree[Next];
		}
	}

	TArray<int32> Ready;
	for (int32 Node = 0; Node < NumNodes; ++Node)
	{
		if (InDegree[Node] == 0)
		{
			Ready.Add(Node);
		}
	}

	for (int32 Cursor = 0; Cursor < Ready.Num(); ++Cursor)
	{
		const int32 Node = Ready[Cursor];
		for (int32 Next : Kept[Node])
		{
			Layers[Next] = FMath::Max(Layers[Next], Layers[Node] + 1);
			if (--InDegree[Next] == 0)
			{
				Ready.Add(Next);
			}
		}
	}

	return Layers;
}
