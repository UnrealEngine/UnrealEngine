// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ContainerGraph.h"
#include "IoStoreLoader.h"

DEFINE_LOG_CATEGORY_STATIC(LogContainerGraphTest, Log, All);

/**
 * Unit tests for the pak-to-pak dependency graph, invoked via -TestContainerGraphUnit.
 *
 * The cycle detection is the part worth testing hardest: pak dependencies really are circular, an
 * iterative Tarjan is easy to get subtly wrong, and a wrong answer there is invisible in the UI --
 * it just lays the tree out slightly oddly.
 */
namespace ContainerGraphTest
{
	struct FTestResult
	{
		int32 NumPassed = 0;
		int32 NumFailed = 0;

		void Report(const FString& TestName, bool bPassed, const FString& Detail = FString())
		{
			if (bPassed)
			{
				UE_LOGF(LogContainerGraphTest, Display, "  [PASS] %ls", *TestName);
				++NumPassed;
			}
			else
			{
				UE_LOGF(LogContainerGraphTest, Error, "  [FAIL] %ls: %ls", *TestName, *Detail);
				++NumFailed;
			}
		}
	};

	/** A graph built by hand: assets, their containers, and the edges between them. */
	class FFakeGraph : public IAssetGraph
	{
	public:
		TSharedPtr<FIoStoreAssetInfo> Add(const FString& Name, uint64 PackageIdValue, const FString& Container)
		{
			TSharedPtr<FIoStoreAssetInfo> Asset = MakeShared<FIoStoreAssetInfo>();
			Asset->FileName = Name;
			Asset->PackageName = Name;
			Asset->PackageId = FPackageId::FromValue(PackageIdValue);
			Asset->ChunkId = CreatePackageDataChunkId(Asset->PackageId);
			Asset->ContainerName = Container;
			Asset->Size = 100;
			Asset->CompressedSize = 50;
			AllAssets.Add(Asset);
			PackageIdToAsset.Add(Asset->PackageId, Asset);
			ChunkIdToAsset.Add(Asset->ChunkId, Asset);
			return Asset;
		}

		static void DependsOn(const TSharedPtr<FIoStoreAssetInfo>& From,
			const TSharedPtr<FIoStoreAssetInfo>& To, bool bSoft = false)
		{
			(bSoft ? From->SoftDependencies : From->HardDependencies).Emplace(To->PackageId, bSoft);
		}

		/** A dependency on a package that is not in the graph. */
		static void DependsOnMissing(const TSharedPtr<FIoStoreAssetInfo>& From, uint64 PackageIdValue)
		{
			From->HardDependencies.Emplace(FPackageId::FromValue(PackageIdValue), false);
		}

	protected:
		FCriticalSection* GetReadLock() const override { return nullptr; }
		const TArray<TSharedPtr<FIoStoreAssetInfo>>& GetAllAssetsUnlocked() const override { return AllAssets; }
		const TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>& GetChunkIdToAssetUnlocked() const override { return ChunkIdToAsset; }
		const TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>& GetPackageIdToAssetUnlocked() const override { return PackageIdToAsset; }
		const TMap<FPackageId, TArray<FAssetDependency>>& GetPackageIdToReferencersUnlocked() const override { return Referencers; }
		const TMap<FString, TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>>& GetContainerChunkMapsUnlocked() const override { return ChunkMaps; }

	private:
		TArray<TSharedPtr<FIoStoreAssetInfo>> AllAssets;
		TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>> ChunkIdToAsset;
		TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>> PackageIdToAsset;
		TMap<FPackageId, TArray<FAssetDependency>> Referencers;
		TMap<FString, TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>> ChunkMaps;
	};

	void RunEdgeTests(FTestResult& Result)
	{
		UE_LOGF(LogContainerGraphTest, Display, "Edges");

		FFakeGraph G;
		TSharedPtr<FIoStoreAssetInfo> A1 = G.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.utoc"));
		TSharedPtr<FIoStoreAssetInfo> A2 = G.Add(TEXT("/A/two"), 2, TEXT("pakchunk0-Windows.utoc"));
		TSharedPtr<FIoStoreAssetInfo> B1 = G.Add(TEXT("/B/one"), 3, TEXT("pakchunk1-Windows.utoc"));

		FFakeGraph::DependsOn(A1, B1);              // crosses
		FFakeGraph::DependsOn(A2, B1, /*soft*/ true); // crosses, soft
		FFakeGraph::DependsOn(A1, A2);              // same container, must not count
		FFakeGraph::DependsOnMissing(A1, 999);      // unresolved, must not count

		const FContainerGraph CG = BuildContainerGraph(G);

		Result.Report(TEXT("Twin-free build gives one node per container"),
			CG.Nodes.Num() == 2, FString::Printf(TEXT("got %d"), CG.Nodes.Num()));

		const int32 From = CG.FindNode(TEXT("pakchunk0-Windows"));
		const int32 To = CG.FindNode(TEXT("pakchunk1-Windows"));
		Result.Report(TEXT("Nodes are named without the extension"),
			From != INDEX_NONE && To != INDEX_NONE);
		if (From == INDEX_NONE || To == INDEX_NONE) return;

		Result.Report(TEXT("Asset counts and sizes are attributed to the right container"),
			CG.Nodes[From].AssetCount == 2 && CG.Nodes[From].Size == 200
			&& CG.Nodes[To].AssetCount == 1,
			FString::Printf(TEXT("from=%d/%llu to=%d"),
				CG.Nodes[From].AssetCount, CG.Nodes[From].Size, CG.Nodes[To].AssetCount));

		const FContainerEdge* Edge = CG.FindEdge(From, To);
		Result.Report(TEXT("One edge, counting hard and soft separately"),
			Edge && Edge->HardCount == 1 && Edge->SoftCount == 1,
			Edge ? FString::Printf(TEXT("hard=%d soft=%d"), Edge->HardCount, Edge->SoftCount)
				 : TEXT("no edge"));

		// The two negatives are the point: a same-container dependency is not a pak dependency,
		// and an unresolved package id names no container so it cannot place one.
		Result.Report(TEXT("Same-container and unresolved dependencies create no edge"),
			CG.Edges.Num() == 1 && CG.TotalCrossings() == 2,
			FString::Printf(TEXT("edges=%d crossings=%d"), CG.Edges.Num(), CG.TotalCrossings()));

		Result.Report(TEXT("Justifications name the assets on both ends"),
			Edge && Edge->SampleJustifications.Num() == 2
			&& Edge->SampleJustifications[0].Value == TEXT("/B/one"));

		// Edge is re-checked rather than assumed from the case above: a null here would crash the
		// suite instead of failing it, which is the one thing a test must never do.
		Result.Report(TEXT("No cycle is reported for an acyclic build"),
			CG.Cycles.Num() == 0 && Edge != nullptr && !Edge->IsBackEdge);
	}

	void RunTwinTests(FTestResult& Result)
	{
		UE_LOGF(LogContainerGraphTest, Display, "Container variants");

		// The .uondemandtoc twin shares the chunk ids of its .utoc. Left as separate nodes it
		// duplicates the pak and invents an edge between the halves of one container.
		FFakeGraph G;
		TSharedPtr<FIoStoreAssetInfo> Resident = G.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.utoc"));
		TSharedPtr<FIoStoreAssetInfo> OnDemand = G.Add(TEXT("/A/two"), 2, TEXT("pakchunk0-Windows.uondemandtoc"));
		FFakeGraph::DependsOn(Resident, OnDemand);

		const FContainerGraph CG = BuildContainerGraph(G);
		Result.Report(TEXT("A .utoc/.uondemandtoc pair collapses to one node"),
			CG.Nodes.Num() == 1, FString::Printf(TEXT("got %d"), CG.Nodes.Num()));
		Result.Report(TEXT("A dependency between twins is not a pak dependency"),
			CG.Edges.Num() == 0, FString::Printf(TEXT("got %d edges"), CG.Edges.Num()));

		// What a real twin pair looks like: the SAME packages listed by both variants, each entry
		// carrying the same dependency list. Collapsing the nodes without dropping the repeat
		// counts every asset and every crossing twice. Twinned containers are a large fraction of
		// a real build, so this is the common case and not an edge case.
		{
			FFakeGraph Twin;
			TSharedPtr<FIoStoreAssetInfo> Far = Twin.Add(TEXT("/B/one"), 3, TEXT("pakchunk1-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> Resident0 = Twin.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> Resident1 = Twin.Add(TEXT("/A/two"), 2, TEXT("pakchunk0-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> OnDemand0 = Twin.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.uondemandtoc"));
			TSharedPtr<FIoStoreAssetInfo> OnDemand1 = Twin.Add(TEXT("/A/two"), 2, TEXT("pakchunk0-Windows.uondemandtoc"));
			FFakeGraph::DependsOn(Resident0, Far);
			FFakeGraph::DependsOn(OnDemand0, Far);
			FFakeGraph::DependsOn(Resident1, Far, /*soft*/ true);
			FFakeGraph::DependsOn(OnDemand1, Far, /*soft*/ true);

			const FContainerGraph TwinCG = BuildContainerGraph(Twin);
			const int32 Pak0 = TwinCG.FindNode(TEXT("pakchunk0-Windows"));
			Result.Report(TEXT("A package listed by both twins is one asset, not two"),
				Pak0 != INDEX_NONE && TwinCG.Nodes[Pak0].AssetCount == 2,
				FString::Printf(TEXT("got %d"),
					Pak0 == INDEX_NONE ? -1 : TwinCG.Nodes[Pak0].AssetCount));
			Result.Report(TEXT("Its size is counted once"),
				Pak0 != INDEX_NONE && TwinCG.Nodes[Pak0].Size == 200,
				FString::Printf(TEXT("got %llu"),
					Pak0 == INDEX_NONE ? 0 : TwinCG.Nodes[Pak0].Size));
			Result.Report(TEXT("Its dependencies cross once each, not twice"),
				TwinCG.TotalCrossings() == 2,
				FString::Printf(TEXT("got %d"), TwinCG.TotalCrossings()));

			const TArray<TPair<FString, FString>> Full = CollectEdgeJustifications(
				Twin, TEXT("pakchunk0-Windows.utoc"), TEXT("pakchunk1-Windows.utoc"));
			Result.Report(TEXT("The exported justifications do not repeat either"),
				Full.Num() == 2, FString::Printf(TEXT("got %d"), Full.Num()));
		}

		// The optional variant is a third name for the same pak.
		{
			FFakeGraph Optional;
			Optional.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.utoc"));
			Optional.Add(TEXT("/A/two"), 2, TEXT("pakchunk0-Windows.o.utoc"));

			const FContainerGraph OptionalCG = BuildContainerGraph(Optional);
			Result.Report(TEXT("A .o.utoc collapses onto its pak, not onto a \".o\" node"),
				OptionalCG.Nodes.Num() == 1
					&& OptionalCG.FindNode(TEXT("pakchunk0-Windows")) != INDEX_NONE,
				OptionalCG.Nodes.Num() > 0 ? OptionalCG.Nodes[0].Name : TEXT("no nodes"));
		}

		// The dedupe is per container, so a package shipped in two genuinely different paks is
		// still two assets. Keying it globally would quietly erase patch chunks.
		{
			FFakeGraph Shared;
			Shared.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.utoc"));
			Shared.Add(TEXT("/A/one"), 1, TEXT("pakchunk1-Windows.utoc"));

			const FContainerGraph SharedCG = BuildContainerGraph(Shared);
			const int32 Pak0 = SharedCG.FindNode(TEXT("pakchunk0-Windows"));
			const int32 Pak1 = SharedCG.FindNode(TEXT("pakchunk1-Windows"));
			Result.Report(TEXT("The same package in two different paks counts in both"),
				Pak0 != INDEX_NONE && Pak1 != INDEX_NONE
					&& SharedCG.Nodes[Pak0].AssetCount == 1 && SharedCG.Nodes[Pak1].AssetCount == 1,
				FString::Printf(TEXT("got %d and %d"),
					Pak0 == INDEX_NONE ? -1 : SharedCG.Nodes[Pak0].AssetCount,
					Pak1 == INDEX_NONE ? -1 : SharedCG.Nodes[Pak1].AssetCount));
		}
	}

	void RunCycleTests(FTestResult& Result)
	{
		UE_LOGF(LogContainerGraphTest, Display, "Cycles");

		// A -> B -> C -> A, plus D hanging off C. The three-node ring is one component; D is not
		// part of it even though it is reachable from it.
		FFakeGraph G;
		TSharedPtr<FIoStoreAssetInfo> A = G.Add(TEXT("/a"), 1, TEXT("pakA.utoc"));
		TSharedPtr<FIoStoreAssetInfo> B = G.Add(TEXT("/b"), 2, TEXT("pakB.utoc"));
		TSharedPtr<FIoStoreAssetInfo> C = G.Add(TEXT("/c"), 3, TEXT("pakC.utoc"));
		TSharedPtr<FIoStoreAssetInfo> D = G.Add(TEXT("/d"), 4, TEXT("pakD.utoc"));
		FFakeGraph::DependsOn(A, B);
		FFakeGraph::DependsOn(B, C);
		FFakeGraph::DependsOn(C, A);
		FFakeGraph::DependsOn(C, D);

		const FContainerGraph CG = BuildContainerGraph(G);

		Result.Report(TEXT("One cycle found"),
			CG.Cycles.Num() == 1, FString::Printf(TEXT("got %d"), CG.Cycles.Num()));
		if (CG.Cycles.Num() != 1) return;

		Result.Report(TEXT("The cycle holds exactly the three paks in the ring"),
			CG.Cycles[0].Num() == 3, FString::Printf(TEXT("got %d members"), CG.Cycles[0].Num()));

		const int32 DIndex = CG.FindNode(TEXT("pakD"));
		Result.Report(TEXT("A pak merely reachable from the cycle is not in it"),
			!CG.Cycles[0].Contains(DIndex));

		int32 BackEdges = 0;
		for (const FContainerEdge& Edge : CG.Edges)
		{
			if (Edge.IsBackEdge) { ++BackEdges; }
		}
		// All three ring edges close the cycle; C->D does not.
		Result.Report(TEXT("Only the edges inside the cycle are back edges"),
			BackEdges == 3, FString::Printf(TEXT("got %d of %d"), BackEdges, CG.Edges.Num()));

		// A two-node cycle is the common real case (two paks referencing each other).
		FFakeGraph Pair;
		TSharedPtr<FIoStoreAssetInfo> P = Pair.Add(TEXT("/p"), 1, TEXT("pakP.utoc"));
		TSharedPtr<FIoStoreAssetInfo> Q = Pair.Add(TEXT("/q"), 2, TEXT("pakQ.utoc"));
		FFakeGraph::DependsOn(P, Q);
		FFakeGraph::DependsOn(Q, P);
		const FContainerGraph PairGraph = BuildContainerGraph(Pair);
		Result.Report(TEXT("A mutual pair is a cycle of two"),
			PairGraph.Cycles.Num() == 1 && PairGraph.Cycles[0].Num() == 2);

		// A self-dependency is same-container, so it is not a crossing and not a cycle.
		FFakeGraph Self;
		TSharedPtr<FIoStoreAssetInfo> S1 = Self.Add(TEXT("/s1"), 1, TEXT("pakS.utoc"));
		TSharedPtr<FIoStoreAssetInfo> S2 = Self.Add(TEXT("/s2"), 2, TEXT("pakS.utoc"));
		FFakeGraph::DependsOn(S1, S2);
		Result.Report(TEXT("A container depending on itself is not a cycle"),
			BuildContainerGraph(Self).Cycles.Num() == 0);
	}

	void RunClusteringTests(FTestResult& Result)
	{
		UE_LOGF(LogContainerGraphTest, Display, "ClusterByCoupling");

		// A tight pair (100 each way), a third container loosely attached (5), and an isolated one.
		FFakeGraph G;
		TSharedPtr<FIoStoreAssetInfo> A = G.Add(TEXT("/a"), 1, TEXT("pakA.utoc"));
		TSharedPtr<FIoStoreAssetInfo> B = G.Add(TEXT("/b"), 2, TEXT("pakB.utoc"));
		TSharedPtr<FIoStoreAssetInfo> C = G.Add(TEXT("/c"), 3, TEXT("pakC.utoc"));
		G.Add(TEXT("/d"), 4, TEXT("pakD.utoc"));
		for (int32 i = 0; i < 100; ++i)
		{
			FFakeGraph::DependsOn(A, B);
			FFakeGraph::DependsOn(B, A);
		}
		for (int32 i = 0; i < 5; ++i)
		{
			FFakeGraph::DependsOn(B, C);
		}

		const FContainerGraph CG = BuildContainerGraph(G);
		const int32 IA = CG.FindNode(TEXT("pakA"));
		const int32 IB = CG.FindNode(TEXT("pakB"));
		const int32 IC = CG.FindNode(TEXT("pakC"));
		const int32 ID = CG.FindNode(TEXT("pakD"));

		// Threshold between the two coupling levels: the pair binds, the loose one does not.
		TArray<FContainerCluster> Mid = ClusterByCoupling(CG, 50);
		Result.Report(TEXT("A tight pair clusters and a loose neighbour does not"),
			Mid.Num() == 3 && Mid[0].Members.Num() == 2
			&& Mid[0].Members.Contains(IA) && Mid[0].Members.Contains(IB),
			FString::Printf(TEXT("got %d clusters, largest %d"), Mid.Num(),
				Mid.Num() > 0 ? Mid[0].Members.Num() : 0));

		// Coupling is undirected: 100 each way is one 200-strong bond, not two of 100.
		Result.Report(TEXT("Coupling sums both directions"),
			ClusterByCoupling(CG, 150).Num() == 3,
			FString::Printf(TEXT("got %d"), ClusterByCoupling(CG, 150).Num()));

		Result.Report(TEXT("Internal weight counts only edges wholly inside the cluster"),
			Mid[0].InternalWeight == 200,
			FString::Printf(TEXT("got %lld"), Mid[0].InternalWeight));

		// Above everything: every container stands alone, and all of them are still reported --
		// a layout needs every node exactly once, including the ones nothing references.
		TArray<FContainerCluster> AllSingletons = ClusterByCoupling(CG, 100000);
		int32 Counted = 0;
		for (const FContainerCluster& Cluster : AllSingletons)
		{
			Counted += Cluster.Members.Num();
		}
		Result.Report(TEXT("A threshold above all coupling leaves every container a singleton"),
			AllSingletons.Num() == 4 && Counted == 4,
			FString::Printf(TEXT("got %d clusters covering %d nodes"), AllSingletons.Num(), Counted));

		// Below everything: the connected ones merge, the isolated one cannot.
		TArray<FContainerCluster> Loose = ClusterByCoupling(CG, 1);
		Result.Report(TEXT("A low threshold merges everything connected, leaving isolates alone"),
			Loose.Num() == 2 && Loose[0].Members.Num() == 3 && Loose[1].Members[0] == ID,
			FString::Printf(TEXT("got %d clusters, largest %d"), Loose.Num(),
				Loose.Num() > 0 ? Loose[0].Members.Num() : 0));

		// Deterministic: members ascending, clusters largest-first. A layout that places rings in
		// a different order on each rebuild would make the view jump for no reason.
		bool bOrdered = true;
		for (const FContainerCluster& Cluster : Mid)
		{
			for (int32 i = 1; i < Cluster.Members.Num(); ++i)
			{
				bOrdered &= Cluster.Members[i - 1] < Cluster.Members[i];
			}
		}
		for (int32 i = 1; i < Mid.Num(); ++i)
		{
			bOrdered &= Mid[i - 1].Members.Num() >= Mid[i].Members.Num();
		}
		Result.Report(TEXT("Members ascend and clusters come largest-first"), bOrdered);

		// Every node exactly once, at any threshold -- the invariant a layout depends on.
		bool bPartition = true;
		for (int64 Threshold : {int64(1), int64(50), int64(150), int64(100000)})
		{
			TSet<int32> Seen;
			for (const FContainerCluster& Cluster : ClusterByCoupling(CG, Threshold))
			{
				for (int32 Member : Cluster.Members)
				{
					bPartition &= !Seen.Contains(Member);
					Seen.Add(Member);
				}
			}
			bPartition &= Seen.Num() == CG.Nodes.Num();
		}
		Result.Report(TEXT("Clusters partition the containers at every threshold"), bPartition);
	}

	void RunSampleCapTests(FTestResult& Result)
	{
		UE_LOGF(LogContainerGraphTest, Display, "Justification sampling");

		FFakeGraph G;
		TSharedPtr<FIoStoreAssetInfo> Target = G.Add(TEXT("/target"), 1000, TEXT("pakB.utoc"));
		for (int32 i = 0; i < 50; ++i)
		{
			TSharedPtr<FIoStoreAssetInfo> Src =
				G.Add(FString::Printf(TEXT("/src%d"), i), i + 1, TEXT("pakA.utoc"));
			FFakeGraph::DependsOn(Src, Target);
		}

		const FContainerGraph CG = BuildContainerGraph(G, /*SampleCap*/ 5);
		const FContainerEdge* Edge = CG.FindEdge(CG.FindNode(TEXT("pakA")), CG.FindNode(TEXT("pakB")));

		// The cap bounds what is kept for display; it must not bound what is counted, or the UI
		// would under-report the weight of a heavy edge.
		Result.Report(TEXT("The count is exact beyond the sample cap"),
			Edge && Edge->HardCount == 50, Edge ? FString::Printf(TEXT("%d"), Edge->HardCount) : TEXT("none"));
		Result.Report(TEXT("The sample is capped"),
			Edge && Edge->SampleJustifications.Num() == 5,
			Edge ? FString::Printf(TEXT("%d"), Edge->SampleJustifications.Num()) : TEXT("none"));

		const TArray<TPair<FString, FString>> Full =
			CollectEdgeJustifications(G, TEXT("pakA.utoc"), TEXT("pakB.utoc"));
		Result.Report(TEXT("The full list is available on demand and is not capped"),
			Full.Num() == 50, FString::Printf(TEXT("got %d"), Full.Num()));
	}
	/**
	 * The tolerance ClusterByCoupling documents. Untested, it was half-implemented: the guard was
	 * on the coupling pass and not on the internal-weight pass, which indexes the same array.
	 */
	void RunClusterToleranceTests(FTestResult& Result)
	{
		UE_LOGF(LogContainerGraphTest, Display, "Clustering input tolerance");

		FContainerGraph G;
		G.Nodes.AddDefaulted(2);
		G.Nodes[0].Name = TEXT("pakA");
		G.Nodes[1].Name = TEXT("pakB");

		FContainerEdge& Real = G.Edges.AddDefaulted_GetRef();
		Real.FromIndex = 0;
		Real.ToIndex = 1;
		Real.HardCount = 500;

		// Both passes over Edges have to ignore these: the first accumulates coupling, the second
		// walks the union-find roots.
		FContainerEdge& OffEnd = G.Edges.AddDefaulted_GetRef();
		OffEnd.FromIndex = 7;
		OffEnd.ToIndex = 0;
		OffEnd.HardCount = 9000;
		FContainerEdge& Negative = G.Edges.AddDefaulted_GetRef();
		Negative.FromIndex = 0;
		Negative.ToIndex = INDEX_NONE;
		Negative.HardCount = 9000;

		const TArray<FContainerCluster> Clusters = ClusterByCoupling(G, 100);
		Result.Report(TEXT("Out-of-range edges do not group anything"),
			Clusters.Num() == 1 && Clusters[0].Members.Num() == 2,
			FString::Printf(TEXT("got %d clusters"), Clusters.Num()));
		Result.Report(TEXT("Nor do they contribute internal weight"),
			Clusters.Num() == 1 && Clusters[0].InternalWeight == 500,
			FString::Printf(TEXT("got %lld"),
				Clusters.Num() == 1 ? Clusters[0].InternalWeight : -1));
	}

	/**
	 * Layer assignment. Worth testing on its own because the layered container layout is only
	 * meaningful if these numbers are: a wrong layer shows as a slightly odd picture, never as an
	 * error, and the cyclic cases are reachable from the UI by expanding a cycle.
	 */
	void RunLayeringTests(FTestResult& Result)
	{
		{
			// 0 -> 1 -> 2 -> 3
			const TArray<int32> Layers = AssignLayers(4, {{0, 1}, {1, 2}, {2, 3}});
			Result.Report(TEXT("A chain layers in order"),
				Layers == TArray<int32>({0, 1, 2, 3}),
				FString::JoinBy(Layers, TEXT(","), [](int32 L) { return FString::FromInt(L); }));
		}
		{
			// 0 -> 1 -> 3 and 0 -> 2 -> 3: the long path decides, so 3 is at 2, not 1.
			const TArray<int32> Layers = AssignLayers(4, {{0, 1}, {0, 2}, {1, 3}, {2, 3}});
			Result.Report(TEXT("A diamond puts the join past its longest path"),
				Layers == TArray<int32>({0, 1, 1, 2}),
				FString::JoinBy(Layers, TEXT(","), [](int32 L) { return FString::FromInt(L); }));
		}
		{
			// 0 -> 1 -> 2 -> 0. The walk drops 2 -> 0, leaving the chain.
			const TArray<int32> Layers = AssignLayers(3, {{0, 1}, {1, 2}, {2, 0}});
			Result.Report(TEXT("A cycle is layered, not spun"),
				Layers == TArray<int32>({0, 1, 2}),
				FString::JoinBy(Layers, TEXT(","), [](int32 L) { return FString::FromInt(L); }));
		}
		{
			// The case the UI reaches: a cycle with something hanging off it. Nothing may be pushed
			// past the node count -- that is the signature of a relaxation loop running away.
			TArray<TPair<int32, int32>> Edges;
			const int32 RingSize = 16;
			for (int32 i = 0; i < RingSize; ++i)
			{
				Edges.Emplace(i, (i + 1) % RingSize);
			}
			Edges.Emplace(RingSize - 1, RingSize);
			const TArray<int32> Layers = AssignLayers(RingSize + 1, Edges);
			int32 MaxLayer = 0;
			for (int32 L : Layers)
			{
				MaxLayer = FMath::Max(MaxLayer, L);
			}
			Result.Report(TEXT("An expanded ring stays within one layer per node"),
				MaxLayer == RingSize, FString::Printf(TEXT("max layer %d"), MaxLayer));
		}
		{
			const TArray<int32> Layers = AssignLayers(2, {{0, 0}, {1, 1}});
			Result.Report(TEXT("Self-edges place nothing"),
				Layers == TArray<int32>({0, 0}),
				FString::JoinBy(Layers, TEXT(","), [](int32 L) { return FString::FromInt(L); }));
		}
		{
			// Out-of-range indices are ignored rather than indexing off the end.
			const TArray<int32> Layers = AssignLayers(2, {{0, 1}, {5, 0}, {0, -1}});
			Result.Report(TEXT("Out-of-range edges are ignored"),
				Layers == TArray<int32>({0, 1}),
				FString::JoinBy(Layers, TEXT(","), [](int32 L) { return FString::FromInt(L); }));
		}
		{
			const TArray<int32> Layers = AssignLayers(3, {});
			Result.Report(TEXT("Isolated nodes all sit at layer 0"),
				Layers == TArray<int32>({0, 0, 0}),
				FString::JoinBy(Layers, TEXT(","), [](int32 L) { return FString::FromInt(L); }));
		}
		{
			Result.Report(TEXT("An empty graph yields no layers"),
				AssignLayers(0, {{0, 1}}).Num() == 0, TEXT("expected empty"));
		}
	}

	void RunContainerJustificationTests(FTestResult& Result)
	{
		UE_LOGF(LogContainerGraphTest, Display, "Container justifications");

		auto CountWhere = [](const TArray<FContainerJustification>& Rows, bool bOutgoing)
		{
			int32 Count = 0;
			for (const FContainerJustification& Row : Rows)
			{
				Count += Row.bOutgoing == bOutgoing ? 1 : 0;
			}
			return Count;
		};

		// pak1 is depended on by pak0 and depends on pak2, so it has a row in each direction.
		{
			FFakeGraph G;
			TSharedPtr<FIoStoreAssetInfo> Outside = G.Add(TEXT("/A/outside"), 1, TEXT("pakchunk0-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> Inside = G.Add(TEXT("/B/inside"), 2, TEXT("pakchunk1-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> Downstream = G.Add(TEXT("/C/downstream"), 3, TEXT("pakchunk2-Windows.utoc"));
			FFakeGraph::DependsOn(Outside, Inside);
			FFakeGraph::DependsOn(Inside, Downstream);

			const TArray<FContainerJustification> Rows =
				CollectContainerJustifications(G, TEXT("pakchunk1-Windows.utoc"));

			Result.Report(TEXT("Both directions are collected in one pass"),
				Rows.Num() == 2, FString::Printf(TEXT("got %d"), Rows.Num()));
			Result.Report(TEXT("One row each way"),
				CountWhere(Rows, true) == 1 && CountWhere(Rows, false) == 1,
				FString::Printf(TEXT("got %d out, %d in"),
					CountWhere(Rows, true), CountWhere(Rows, false)));

			const FContainerJustification* Out = Rows.FindByPredicate(
				[](const FContainerJustification& Row) { return Row.bOutgoing; });
			Result.Report(TEXT("The outgoing row names the depended-on container, pair in order"),
				Out != nullptr && Out->OtherContainer == TEXT("pakchunk2-Windows")
					&& Out->ReferencingAsset.Contains(TEXT("inside"))
					&& Out->ReferencedAsset.Contains(TEXT("downstream")),
				Out != nullptr ? Out->OtherContainer : TEXT("no outgoing row"));

			const FContainerJustification* In = Rows.FindByPredicate(
				[](const FContainerJustification& Row) { return !Row.bOutgoing; });
			Result.Report(TEXT("The incoming row names the referencing container, not the subject"),
				In != nullptr && In->OtherContainer == TEXT("pakchunk0-Windows")
					&& In->ReferencingAsset.Contains(TEXT("outside"))
					&& In->ReferencedAsset.Contains(TEXT("inside")),
				In != nullptr ? In->OtherContainer : TEXT("no incoming row"));
		}

		// Choosing a direction is the size control, so it has to actually filter.
		{
			FFakeGraph G;
			TSharedPtr<FIoStoreAssetInfo> Outside = G.Add(TEXT("/A/outside"), 1, TEXT("pakchunk0-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> Inside = G.Add(TEXT("/B/inside"), 2, TEXT("pakchunk1-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> Downstream = G.Add(TEXT("/C/downstream"), 3, TEXT("pakchunk2-Windows.utoc"));
			FFakeGraph::DependsOn(Outside, Inside);
			FFakeGraph::DependsOn(Inside, Downstream);

			const TArray<FContainerJustification> Out = CollectContainerJustifications(
				G, TEXT("pakchunk1-Windows.utoc"), EContainerJustificationDirection::Outgoing);
			Result.Report(TEXT("Outgoing returns only outgoing rows"),
				Out.Num() == 1 && Out[0].bOutgoing && Out[0].OtherContainer == TEXT("pakchunk2-Windows"),
				FString::Printf(TEXT("got %d rows"), Out.Num()));

			const TArray<FContainerJustification> In = CollectContainerJustifications(
				G, TEXT("pakchunk1-Windows.utoc"), EContainerJustificationDirection::Incoming);
			Result.Report(TEXT("Incoming returns only incoming rows"),
				In.Num() == 1 && !In[0].bOutgoing && In[0].OtherContainer == TEXT("pakchunk0-Windows"),
				FString::Printf(TEXT("got %d rows"), In.Num()));

			Result.Report(TEXT("Both still returns the union"),
				CollectContainerJustifications(G, TEXT("pakchunk1-Windows.utoc"),
					EContainerJustificationDirection::Both).Num() == Out.Num() + In.Num(),
				TEXT("expected out + in"));
		}

		// A direction with nothing in it is empty rather than falling back to the other one.
		{
			FFakeGraph G;
			TSharedPtr<FIoStoreAssetInfo> A = G.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> B = G.Add(TEXT("/B/two"), 2, TEXT("pakchunk1-Windows.utoc"));
			FFakeGraph::DependsOn(A, B);

			Result.Report(TEXT("A leaf container has no outgoing rows"),
				CollectContainerJustifications(G, TEXT("pakchunk1-Windows.utoc"),
					EContainerJustificationDirection::Outgoing).Num() == 0,
				TEXT("expected empty"));
		}

		// Soft references justify an edge too, so they have to appear.
		{
			FFakeGraph G;
			TSharedPtr<FIoStoreAssetInfo> A = G.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> B = G.Add(TEXT("/B/two"), 2, TEXT("pakchunk1-Windows.utoc"));
			FFakeGraph::DependsOn(A, B, /*bSoft=*/true);

			const int32 Num = CollectContainerJustifications(G, TEXT("pakchunk1-Windows.utoc")).Num();
			Result.Report(TEXT("A soft reference is justified like a hard one"),
				Num == 1, FString::Printf(TEXT("got %d"), Num));
		}

		// The twin variants are one container, so the same reference must not be reported twice.
		{
			FFakeGraph Twin;
			TSharedPtr<FIoStoreAssetInfo> A = Twin.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> ATwin = Twin.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.uondemandtoc"));
			TSharedPtr<FIoStoreAssetInfo> B = Twin.Add(TEXT("/B/two"), 2, TEXT("pakchunk1-Windows.utoc"));
			FFakeGraph::DependsOn(A, B);
			FFakeGraph::DependsOn(ATwin, B);

			const int32 Num = CollectContainerJustifications(Twin, TEXT("pakchunk1-Windows.utoc")).Num();
			Result.Report(TEXT("A reference listed by both twins is justified once"),
				Num == 1, FString::Printf(TEXT("got %d"), Num));
		}

		// The counterpart to the twin case: two genuinely different paks are two referencers, and a
		// dedupe keyed globally rather than per container would drop one of them.
		{
			FFakeGraph Shared;
			TSharedPtr<FIoStoreAssetInfo> A = Shared.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> APatch = Shared.Add(TEXT("/A/one"), 1, TEXT("pakchunk9-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> B = Shared.Add(TEXT("/B/two"), 2, TEXT("pakchunk1-Windows.utoc"));
			FFakeGraph::DependsOn(A, B);
			FFakeGraph::DependsOn(APatch, B);

			const int32 Num = CollectContainerJustifications(Shared, TEXT("pakchunk1-Windows.utoc")).Num();
			Result.Report(TEXT("The same package in two different paks justifies from both"),
				Num == 2, FString::Printf(TEXT("got %d"), Num));
		}

		// Callers pass names that are already identities, so normalising twice must not keep
		// eating dotted segments.
		{
			Result.Report(TEXT("Container identity is idempotent"),
				ContainerIdentity(ContainerIdentity(TEXT("pakchunk0-Windows.utoc"))) == TEXT("pakchunk0-Windows")
					&& ContainerIdentity(ContainerIdentity(TEXT("pakchunk0-Windows.o.utoc"))) == TEXT("pakchunk0-Windows")
					&& ContainerIdentity(ContainerIdentity(TEXT("pakchunk0-Windows.uondemandtoc"))) == TEXT("pakchunk0-Windows"),
				ContainerIdentity(ContainerIdentity(TEXT("pakchunk0-Windows.o.utoc"))));
			Result.Report(TEXT("A dotted suffix that is not a container extension survives"),
				ContainerIdentity(TEXT("pakchunk1-Windows.v1")) == TEXT("pakchunk1-Windows.v1"),
				ContainerIdentity(TEXT("pakchunk1-Windows.v1")));
		}

		// A dependency-free twin sharing the container and chunk id must not claim the dedupe slot
		// and hide the entry that carries the references.
		{
			FFakeGraph Twin;
			TSharedPtr<FIoStoreAssetInfo> Bare = Twin.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> Real = Twin.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.uondemandtoc"));
			TSharedPtr<FIoStoreAssetInfo> Target = Twin.Add(TEXT("/B/two"), 2, TEXT("pakchunk1-Windows.utoc"));
			// Bare deliberately has no dependencies and is added first.
			FFakeGraph::DependsOn(Real, Target);

			const int32 Num = CollectContainerJustifications(Twin, TEXT("pakchunk1-Windows.utoc")).Num();
			Result.Report(TEXT("A dependency-free twin does not hide the entry carrying the references"),
				Num == 1, FString::Printf(TEXT("got %d"), Num));
		}

		// Self-contained and absent containers report nothing rather than failing.
		{
			FFakeGraph G;
			TSharedPtr<FIoStoreAssetInfo> A = G.Add(TEXT("/A/one"), 1, TEXT("pakchunk0-Windows.utoc"));
			TSharedPtr<FIoStoreAssetInfo> B = G.Add(TEXT("/A/two"), 2, TEXT("pakchunk0-Windows.utoc"));
			FFakeGraph::DependsOn(A, B);
			FFakeGraph::DependsOnMissing(A, 99);

			const int32 Inside = CollectContainerJustifications(G, TEXT("pakchunk0-Windows.utoc")).Num();
			Result.Report(TEXT("A container whose references stay inside it yields no rows"),
				Inside == 0, FString::Printf(TEXT("got %d"), Inside));
			Result.Report(TEXT("An unknown container yields no rows"),
				CollectContainerJustifications(G, TEXT("pakchunk404-Windows.utoc")).Num() == 0,
				TEXT("expected empty"));
		}
	}
}

bool RunTestContainerGraphUnit()
{
	UE_LOGF(LogContainerGraphTest, Display, "========================================");
	UE_LOGF(LogContainerGraphTest, Display, "Container graph unit tests");
	UE_LOGF(LogContainerGraphTest, Display, "========================================");

	ContainerGraphTest::FTestResult Result;
	ContainerGraphTest::RunEdgeTests(Result);
	ContainerGraphTest::RunTwinTests(Result);
	ContainerGraphTest::RunCycleTests(Result);
	ContainerGraphTest::RunSampleCapTests(Result);
	ContainerGraphTest::RunClusteringTests(Result);
	ContainerGraphTest::RunClusterToleranceTests(Result);
	ContainerGraphTest::RunLayeringTests(Result);
	ContainerGraphTest::RunContainerJustificationTests(Result);

	UE_LOGF(LogContainerGraphTest, Display, "========================================");
	UE_LOGF(LogContainerGraphTest, Display, "Summary: %d passed, %d failed", Result.NumPassed, Result.NumFailed);
	UE_LOGF(LogContainerGraphTest, Display, "========================================");
	return Result.NumFailed == 0;
}
