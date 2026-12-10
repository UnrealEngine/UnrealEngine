// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/Algo/GraphLoadBalance.h"

#include "Algo/Heapify.h"
#include "Algo/HeapPop.h"
#include "Algo/HeapPush.h"
#include "Algo/MinElement.h"
#include "Algo/Sort.h"
#include "Algo/Transform.h"
#include "Cooker/Algo/GraphReachability.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeExit.h"
#include "Packing.h"
#include "SortSpecialCases.h"

DEFINE_LOG_CATEGORY_STATIC(LogLoadBalance, Log, All);

namespace Algo::Graph
{
/** Implements ConstructLoadBalance. */
class FLoadBalanceBuilder
{
public:
	FLoadBalanceBuilder(TConstArrayView<TConstArrayView<FVertex>> InGraph, int32 InNumBuckets,
		TConstArrayView<TConstArrayView<FVertex>> InTransposeGraph,
		TConstArrayView<TConstArrayView<FVertex>> InReachabilityGraph,
		TArray<TArray<FVertex>>& OutAssignments, TArray<TArray<FVertex>>& OutRootAssignments,
		bool bInAllowLogging);

	void LoadBalance();

private:
	struct FMergeCluster;

	/**
	 * Roots and vertices in a cluster of vertices, which is a transitively-closed set of vertices that should be
	 * assigned to a bucket as a group.
	 *
	 * Initially every cluster is one of the disjoint subgraphs of the ingraph, but we might need to split some of
	 * those clusters to balance the buckets.
	 *
	 * Also holds intermediate data used by PackClusters.
	 */
	struct FCluster
	{
		TArray<Algo::Graph::FVertex> Roots;
		TArray<Algo::Graph::FVertex> Vertices;
		int32 SplitGroup = INDEX_NONE;
	};

	/** An output bucket of vertices, represented as a collection of clusters. */
	struct FBucket
	{
		TArray<int32> ClusterIndices;
		int32 Size = 0;

		void CalculateSize(TConstArrayView<FCluster> Clusters);
	};

	/**
	 * Helper struct for SplitCluster. Records metrics about the results of a merge between a root's reachable vertices
	 * and a cluster's accumulated vertices.
	 */
	struct FRootAndClusterMergeData
	{
		/** The root being merged. Note the cluster being merged is implicit - the owner of this mergedata. */
		FVertex Root = Algo::Graph::InvalidVertex;
		/**
		 * Count of how many vertices will reduce when merging this cluster, last calculated when ClusterSize
		 * was equal to ClusterSizeWhenCalculated.
		 * The definition of a vertex reducing is that it exists in both the cluster and the root and will therefore
		 * not cause an increase in cluster size when the two are merged.
		 */
		int32 ReductionValueWhenCalculated = 0;
		/** Number of vertices in the root being merged. Copied here for locality of the data when comparing. */
		int32 RootSize = 0;
		/** The size the cluster had the last time we calculated ReductionValueWhenCalculated. */
		int32 ClusterSizeWhenCalculated = 0;

		/**
		 * Return whether the MergeData knows its exact reduction value for its cluster. The alternative is it has
		 * to use an estimate from a previous calculation.
		 */
		bool IsExact(const FMergeCluster& Cluster) const;

		/**
		 * Return whether A is a better merge (e.g. higher reduction value) than B.
		 * It compares a synthetic variable: The number of cluster vertices that the merge of each root DOES NOT
		 * reduce; lower values are better. The more direct value to compare would be the number of cluster vertices
		 * that each merge DOES reduce, higher values are better, but we use the synthetic DOES NOT reduce value
		 * because it allows us to use a cheap algorithm.
		 *
		 * The cheap algorithm:
		 * If we exactly measure the reduce count of A when the cluster has N vertices, and then we add dN other
		 * vertices to the cluster due to merging other roots, we calculate an upper bound for the reduction value of
		 * A, without the need to compare the lists of vertices, by assuming A's list of vertices includes every added
		 * vertex, so the new value of A's reduction is A's old value + dN. If we have calculated B's current
		 * reduction value exactly, and it is already a better reducer (higher reduction value) than A, then we can
		 * reject A as the best merge and skip calculating its exact value.
		 *
		 * The usefulness of the DOES NOT reduce synthetic metric:
		 * The exact count:
		 *     OldExactNotReduction == SizeCluster - OldExactReduction.
		 * The estimated count of NotReduction, after dN is added to SizeCluster and we assume ExactReduction up by
		 * the same amount, is
		 *     NewEstimateNotReduction == SizeCluster + dN - (OldExactReduction + dN)
		 *                             == SizeCluster - OldExactReduction
		 *                             == OldExactNotReduction
		 * So the estimate does not change as the cluster size increases.
		 *
		 * This lets us use a heap-based sorting algorithm, and calculate exact values at the top of the heap while
		 * never updating most values lower in the heap; only the few that bubble up to the top of the heap need to be
		 * updated.
		 */
		static bool IsBetter(const FRootAndClusterMergeData& A, const FRootAndClusterMergeData& B);
	};

	/** Helper struct for SplitCluster. Data about one of the clusters we are building up by merging root vertices. */
	struct FMergeCluster
	{
		/** Roots that have been merged into the cluster. */
		TArray<Algo::Graph::FVertex> Roots;
		/** NumVertices-length bitarray specifying which vertices are in the cluster. */
		TBitArray<> VertexInCluster;
		/**
		 * NumVertices-length integer array specifying for each root vertex how many vertices reachable from that root
		 * have been added onto VertexInCluster since the last time RootReductions were consumed. This allows us to
		 * recalculate the number of reductions that will occur when merging the root into the cluster.
		 */
		TArray<int32> RootReductions;
		/**
		 * A heap (see FRootAndClusterMergeData::IsBetter) of the mergedatas for merging every remaining root into
		 * the cluster, with the best estimated merge at the top. After each new root is committed, the next call to
		 * UpdateClusterMergeDatas pops that committed root off of the heap and resolves the new top candidate to an
		 * exact value, calculating as few as possible of the new exact values of the other roots in the heap.
		 */
		TArray<FRootAndClusterMergeData> MergeDatas;

		/** Number of true bits in VertexInCluster, aka the number of vertices in the cluster. */
		int32 VertexInClusterCount = 0;
	};

	/**
	 * Helper struct for SplitCluster. Metrics about the best merge for each cluster. We sort a list of these structs
	 * to find the best merge across all clusters.
	 */
	struct FClusterMergeSelectionData
	{
		/** The root being merged */
		FVertex Root;
		/* The cluster being merged */
		FMergeCluster* Cluster;
		/** The exact reduction value - @see FRootAndClusterMergeData for definition of reduction. */
		int32 Reduction;
		/** The post-merge size of the cluster. */
		int32 NewSize;
		/** Size of max-sized cluster minus size of min-sized cluster if this merge is selected. */
		int32 SizeSpread;
		/** True iff the SizeSpread is over the maximum desired and the importance of the overage is not suppressed. */
		bool bOverDesiredSizeSpread;

		/** Return whether A is a better merge to select than B */
		static bool IsBetter(const FClusterMergeSelectionData& A, const FClusterMergeSelectionData& B);
	};

	void FindDisjointSubgraphs(TArray<FCluster>& OutDisjointSubgraphs);
	void FindRoots(TArrayView<FCluster> InOutDisjointSubgraphs);
	void PackClusters(TArray<FCluster>&& Clusters, TArray<FCluster>& OutBuckets);
	/** Merge the clusters listed in each bucket into a single merged cluster for the bucket. */
	void CreateBucketClusters(TConstArrayView<FBucket> Buckets, TConstArrayView<FCluster> Clusters,
		TArray<FCluster>& OutBuckets);
	TArray<FLoadBalanceBuilder::FCluster> SplitCluster(FCluster&& InCluster, int32 SplitSize, int32 DesiredSizeSpread);
	/**
	 * After growing the cluster, resolve the heap's top candidate to an exact value, refining and re-heapifying
	 * as needed until the top of the heap is confirmed exact and confirmed better than the rest of the heap.
	 */
	void UpdateClusterMergeDatas(FMergeCluster& Cluster, TBitArray<>& RootAssigned);
	/**
	 * Merges the vertices of the given cluster and root, optionally stores the merged results in cluster, and returns the
	 * number of vertices from root that reduced (were already present in cluster).
	 */
	int32 CalculateMergeResults(FMergeCluster& Cluster, FVertex Root, bool bWriteResultsToCluster);
	/**
	 * Update the reduction value for the given mergedata in the given cluster, if its value is stale because the
	 * cluster has grown.
	 */
	void UpdateMergeDataReductionValue(FMergeCluster& Cluster, FRootAndClusterMergeData& MergeData);

	TConstArrayView<TConstArrayView<FVertex>> Graph;
	TConstArrayView<TConstArrayView<FVertex>> TransposeGraph;
	TConstArrayView<TConstArrayView<FVertex>> ReachabilityGraph;
	/**
	 * Only valid during SplitCluster. List for each vertex of the cluster's roots that have the vertex in their
	 * reachability graph.
	 */
	TArray<TConstArrayView<FVertex>> ReachableByRootGraph;
	TArray64<FVertex> ReachableByRootGraphBuffer;
	/**
	 * Only valid during SplitCluster. Due to memory constraints not all roots can be reported in ReachableByRootGraph.
	 * This NumVertices-length array records whether the given vertex is a root and is in that graph.
	 */
	TBitArray<> RootInReachableByRootSet;
	TBitArray<> VisitedScratch;
	TArray<FVertex> StackScratch;
	TArray<TArray<FVertex>>& Assignments;
	TArray<TArray<FVertex>>& RootAssignments;
	int32 NumBuckets;
	int32 NumVertices;
	bool bAllowLogging;
};

void ConstructLoadBalance(TConstArrayView<TConstArrayView<FVertex>> Graph, int32 NumBuckets,
	TArray<TArray<FVertex>>& OutAssignments)
{
	FLoadBalanceContext Context;
	Context.Graph = Graph;
	Context.NumBuckets = NumBuckets;
	Context.OutAssignments = &OutAssignments;
	ConstructLoadBalance(Context);
}

void ConstructLoadBalance(FLoadBalanceContext& Context)
{
	check(Context.OutAssignments != nullptr);
	check(Context.NumBuckets > 0);

	TArray64<FVertex> ReachabilityGraphEdgesBuffer;
	TArray<TConstArrayView<FVertex>> ReachabilityGraphBuffer;
	TConstArrayView<TConstArrayView<FVertex>> ReachabilityGraph = Context.ReachabilityGraph;
	TArray64<FVertex> TransposeGraphEdgesBuffer;
	TArray<TConstArrayView<FVertex>> TransposeGraphBuffer;
	TConstArrayView<TConstArrayView<FVertex>> TransposeGraph = Context.TransposeGraph;
	TArray<TArray<FVertex>> RootAssignmentsBuffer;
	TArray<TArray<FVertex>>* RootAssignments = Context.OutRootAssignments;
	int32 NumVertices = Context.Graph.Num();

	if (ReachabilityGraph.Num() != NumVertices)
	{
		ConstructReachabilityGraph(Context.Graph, ReachabilityGraphEdgesBuffer, ReachabilityGraphBuffer);
		ReachabilityGraph = ReachabilityGraphBuffer;
	}
	if (TransposeGraph.Num() != NumVertices)
	{
		ConstructTransposeGraph(Context.Graph, TransposeGraphEdgesBuffer, TransposeGraphBuffer);
		TransposeGraph = TransposeGraphBuffer;
	}
	if (RootAssignments == nullptr)
	{
		RootAssignments = &RootAssignmentsBuffer;
	}

	FLoadBalanceBuilder Builder(Context.Graph, Context.NumBuckets, TransposeGraph, ReachabilityGraph,
		*Context.OutAssignments, *RootAssignments, Context.bAllowLogging);
	Builder.LoadBalance();
}

FLoadBalanceBuilder::FLoadBalanceBuilder(TConstArrayView<TConstArrayView<FVertex>> InGraph, int32 InNumBuckets,
	TConstArrayView<TConstArrayView<FVertex>> InTransposeGraph,
	TConstArrayView<TConstArrayView<FVertex>> InReachabilityGraph,
	TArray<TArray<FVertex>>& OutAssignments, TArray<TArray<FVertex>>& OutRootAssignments, bool bInAllowLogging)
	: Graph(InGraph)
	, TransposeGraph(InTransposeGraph)
	, ReachabilityGraph(InReachabilityGraph)
	, Assignments(OutAssignments)
	, RootAssignments(OutRootAssignments)
	, NumBuckets(InNumBuckets)
	, NumVertices(InGraph.Num())
	, bAllowLogging(bInAllowLogging)
{
}

void FLoadBalanceBuilder::LoadBalance()
{
	TArray<FCluster> DisjointSubgraphs;
	FindDisjointSubgraphs(DisjointSubgraphs);

	FindRoots(DisjointSubgraphs);

	TArray<FCluster> Buckets;
	PackClusters(MoveTemp(DisjointSubgraphs), Buckets);

	Assignments.SetNum(NumBuckets, EAllowShrinking::No);
	RootAssignments.SetNum(NumBuckets, EAllowShrinking::No);
	for (int32 BucketIndex = 0; BucketIndex < NumBuckets; ++BucketIndex)
	{
		Assignments[BucketIndex] = MoveTemp(Buckets[BucketIndex].Vertices);
		RootAssignments[BucketIndex] = MoveTemp(Buckets[BucketIndex].Roots);
	}
}

void FLoadBalanceBuilder::FindDisjointSubgraphs(TArray<FCluster>& OutDisjointSubgraphs)
{
	TArray<FCluster>& Subgraphs = OutDisjointSubgraphs;
	Subgraphs.Reset();
	TBitArray<>& Visited = VisitedScratch;
	TArray<FVertex>& Stack = StackScratch;

	Visited.Init(false, NumVertices);
	Stack.Reset(NumVertices);

	// While there are unvisted vertices, graphsearch from an arbitrary vertex on the union graph of Edges+References.
	// All vertices found in that search are a maximal subgraph and one of our disjoint subgraphs.
	for (FVertex RootVertex = 0; RootVertex < NumVertices; ++RootVertex)
	{
		if (Visited[RootVertex])
		{
			continue;
		}

		check(Stack.IsEmpty());
		FCluster& Subgraph = Subgraphs.Emplace_GetRef();
		Visited[RootVertex] = true;
		Subgraph.Vertices.Add(RootVertex);
		Stack.Add(RootVertex);

		while (!Stack.IsEmpty())
		{
			FVertex Vertex = Stack.Pop(EAllowShrinking::No);
			for (TConstArrayView<FVertex> Edges : { Graph[Vertex], TransposeGraph[Vertex] })
			{
				for (FVertex Edge : Edges)
				{
					if (!Visited[Edge])
					{
						Visited[Edge] = true;
						Subgraph.Vertices.Add(Edge);
						Stack.Add(Edge);
					}
				}
			}
		}
	}

	// Sort the vertices in each Subgraph back into Root to Leaf order
	for (FCluster& Subgraph : Subgraphs)
	{
		Algo::Sort(Subgraph.Vertices);
	}
}

void FLoadBalanceBuilder::FindRoots(TArrayView<FCluster> InOutDisjointSubgraphs)
{
	TBitArray<>& Visited = VisitedScratch;

	// Since the subgraphs are disjoint, we can use the same Visited set for all of them without clearing it
	// between subgraphs, and we can read reachability from the reachabilitygraph for the entire graph.
	Visited.Init(false, NumVertices);
	int32 NumMarkedVertices = 0;

	for (FCluster& Subgraph : InOutDisjointSubgraphs)
	{
		// Roots include all the vertices of the subgraph that do not have any referencers, but they can also include
		// vertices in a cycle, so to find them we we have to iteratively subtract reachable vertices from remaining.
		int32 NumSubgraphVertices = Subgraph.Vertices.Num();
		Subgraph.Roots.Reset(NumSubgraphVertices);

		// The vertices are sorted in RootToLeaf order. Iterating from 0 to N-1 and ignoring any reachables from
		// previous roots will mean that each new vertex is a root.
		for (FVertex Root : Subgraph.Vertices)
		{
			if (Visited[Root])
			{
				continue;
			}
			Subgraph.Roots.Add(Root);
			for (FVertex Reachable : ReachabilityGraph[Root])
			{
				if (!Visited[Reachable])
				{
					Visited[Reachable] = true;
					++NumMarkedVertices;
				}
			}
		}
	}
	check(NumMarkedVertices == NumVertices); // The subgraphs should span the graph
}

void FLoadBalanceBuilder::FBucket::CalculateSize(TConstArrayView<FCluster> Clusters)
{
	Size = 0;
	for (int32 ClusterIndex : ClusterIndices)
	{
		Size += Clusters[ClusterIndex].Vertices.Num();
	}
};

void FLoadBalanceBuilder::PackClusters(TArray<FCluster>&& InDisjointSubgraphs, TArray<FCluster>& OutBuckets)
{
	// Our clusters initially are the disjoint subgraphs, but we might split some of the subgraphs into
	// strongly-related but not disjoint Clusters. So for the rest of the algorithm we assume they are generalized
	// clusters and might overlap.
	TArray<FCluster>& Clusters = InDisjointSubgraphs;
	TArray<FBucket> Buckets; // Buckets that we populate by calling ScheduleValues
	Buckets.SetNum(NumBuckets);

	if (NumBuckets < 2)
	{
		Buckets[0].ClusterIndices = Algo::RangeArray<TArray<int32>>(0, Clusters.Num());
		Buckets[0].CalculateSize(Clusters);
		CreateBucketClusters(Buckets, Clusters, OutBuckets);
		return;
	}

	// MaxSpreadToNumVerticesRatio is a tuning variable used to specify how hard we want to look for an optimal
	// solution. When the SizeSpread is less than this fraction of NumVertices, we stop looking.
	constexpr double MaxSpreadToNumVerticesRatio = .1;
	int32 MaxSizeSpread = MaxSpreadToNumVerticesRatio * NumVertices;
	TArray<TArray<int32>> BucketsClusterIndices; // Output from Algo::ScheduleValues
	TArray<TArray<int32>> PackExclusionGroups; // Input to Algo::ScheduleValues
	TArray<int32> ClusterCosts; // Input to Algo::ScheduleValues
	Algo::Transform(Clusters, ClusterCosts, [](const FCluster& Cluster) { return Cluster.Vertices.Num(); });
	int32 SplitAttempts = 0;
	double TotalSplitSeconds = 0.0;
	const TCHAR* CompletionReason = TEXT("");

	// In each run of the loop, evaluate whether our list of cluster sizes can be "evenly" assigned to our
	// number of output buckets, where "evenly" means SizeSpread < our desired MaxSizeSpread.
	// If so, make that assignment and return. If not, split the biggest cluster and continue the loop.
	for (;;)
	{
		// ScheduleValues is a term from job scheduling, where packing problems are common. Here it means
		// find the most evenly spread assignment of ClusterCosts into NumBuckets.
		Algo::ScheduleValues(ClusterCosts, NumBuckets, PackExclusionGroups, BucketsClusterIndices);
		for (int32 BucketIndex = 0; BucketIndex < NumBuckets; ++BucketIndex)
		{
			FBucket& Bucket = Buckets[BucketIndex];
			Bucket.ClusterIndices = MoveTemp(BucketsClusterIndices[BucketIndex]);
			Bucket.CalculateSize(Clusters);
		}
		Algo::Sort(Buckets, [](const FBucket& A, const FBucket& B) { return A.Size > B.Size; });
		FBucket& BiggestBucket = Buckets[0];
		int32 SizeSpread = BiggestBucket.Size - Buckets.Last().Size;
		if (SizeSpread <= MaxSizeSpread)
		{
			CompletionReason = SplitAttempts > 0 ? TEXT("SizeSpread within target")
				: TEXT("SizeSpread within target from the initial packing (no split needed)");
			break;
		}
		if (SplitAttempts >= NumBuckets)
		{
			// Tried too many times; we should only need to split at most one cluster per bucket
			CompletionReason = TEXT("exhausted split attempts (== NumBuckets)");
			break;
		}

		int32 SplitSize = NumBuckets;
		// We can only split clusters up into roots. Splitting within a root does not help minimize the results because
		// adding the vertex that is not the root to a bucket makes that bucket overlap the bucket containing the root
		// of the vertex without adding any new vertices to the vertices spanned by the pair of buckets.
		// From the clusters assigned to the biggest bucket, pick the smallest one that has >= SplitSize roots.
		// If none have >= SplitSize roots, pick the smallest one with the largest number of roots and clamp the
		// SplitSize to number of roots.
		int32 IndexToSplit = *Algo::MinElement(BiggestBucket.ClusterIndices,
			[&Clusters, SplitSize](int32 A, int32 B)
			{
				FCluster& ClusterA = Clusters[A];
				FCluster& ClusterB = Clusters[B];
				if ((ClusterA.SplitGroup == INDEX_NONE) != (ClusterB.SplitGroup == INDEX_NONE))
				{
					// Clusters resulting from a split are not allowed to split a second time, because their fragments
					// would reduce when merged into a single cluster in a bucket and the bucket size would not match
					// the size we expected when packing. Push all clusters with a SplitGroup to the back of the sort.
					return ClusterA.SplitGroup == INDEX_NONE;
				}
				bool bAHasEnoughRoots = ClusterA.Roots.Num() >= SplitSize;
				if (bAHasEnoughRoots != (ClusterB.Roots.Num() >= SplitSize))
				{
					return bAHasEnoughRoots;
				}
				if (!bAHasEnoughRoots && ClusterA.Roots.Num() != ClusterB.Roots.Num())
				{
					return ClusterA.Roots.Num() < ClusterB.Roots.Num();
				}
				return ClusterA.Vertices.Num() < ClusterB.Vertices.Num();
			});
		FCluster& ClusterToSplit = Clusters[IndexToSplit];
		if (ClusterToSplit.SplitGroup != INDEX_NONE)
		{
			// All elements were invalid; there is nothing we can split in the biggest bucket, which means there is
			// nothing further we can split to reduce the SizeSpread
			CompletionReason = TEXT("nothing left to split (every candidate in the biggest bucket was already a split fragment)");
			break;
		}
		SplitSize = FMath::Min(SplitSize, ClusterToSplit.Roots.Num());
		if (SplitSize < 2)
		{
			// All elements in the biggest bucket had only a single root and are unsplittable; there is nothing further
			// we can split to reduce the SizeSpread
			CompletionReason = TEXT("nothing left to split (every candidate in the biggest bucket has only one root)");
			break;
		}

		int32 NewBiggestBucketSize = BiggestBucket.Size - ClusterToSplit.Vertices.Num();
		int32 NewMaximum = FMath::Max(NewBiggestBucketSize, Buckets[1].Size);
		int32 NewMinimum = FMath::Min(NewBiggestBucketSize, Buckets.Last().Size);
		int32 DesiredSizeSpread = NewMaximum - NewMinimum + MaxSizeSpread;

		UE_CLOGF(bAllowLogging, LogLoadBalance, Log,
			"Packing: Best current packing has SizeSpread %d > target %d. Splitting cluster of %d vertices / %d roots into %d subclusters.",
			SizeSpread, MaxSizeSpread, ClusterToSplit.Vertices.Num(), ClusterToSplit.Roots.Num(), SplitSize);

		const double SplitCallStartSeconds = FPlatformTime::Seconds();
		TArray<FCluster> NewClusters = SplitCluster(MoveTemp(ClusterToSplit), SplitSize, DesiredSizeSpread);
		TotalSplitSeconds += FPlatformTime::Seconds() - SplitCallStartSeconds;

		// Remove the SplitCluster from wherever it is in the middle of Clusters, and shift down by one all of our
		// indices in data that persists between loops that were pointing to clusters at a higher index.
		Clusters.RemoveAt(IndexToSplit);
		ClusterCosts.RemoveAt(IndexToSplit);
		for (TArray<int32>& ExclusionGroup : PackExclusionGroups)
		{
			for (int32& ClusterIndex : ExclusionGroup)
			{
				// We should not have tried to split any cluster in an exclusiongroup
				check(ClusterIndex != IndexToSplit);
				if (ClusterIndex > IndexToSplit)
				{
					--ClusterIndex;
				}
			}
		}

		// SplitClusters from the same original Cluster are not allowed to be assigned to the same
		// bucket, because they would merge and reduce the total size of that bucket and make our
		// packing not balanced, so we create an exclusiongroup for each split.
		TArray<int32>& ExclusionGroup = PackExclusionGroups.Emplace_GetRef();
		check(NewClusters.Num() == SplitSize);
		for (FCluster& Cluster : NewClusters)
		{
			ClusterCosts.Add(Cluster.Vertices.Num());
			int32 ClusterIndex = Clusters.Num();
			Cluster.SplitGroup = SplitAttempts;
			ExclusionGroup.Add(ClusterIndex);
			Clusters.Add(MoveTemp(Cluster));
		}
		++SplitAttempts;
	}

	if (bAllowLogging)
	{
		FString BucketSizesString = FString::JoinBy(Buckets, TEXT(", "), [](const FBucket& Bucket)
			{
				return FString::Printf(TEXT("%d"), Bucket.Size);
			});
		UE_LOGF(LogLoadBalance, Log,
			"Packing: Assignment distribution: [ %ls ], max %d min %d SizeSpread %d (target %d). "
			"%d split(s) totaling %.1fs; stopped because: %ls.",
			*BucketSizesString, Buckets[0].Size, Buckets.Last().Size,
			Buckets[0].Size - Buckets.Last().Size, MaxSizeSpread, SplitAttempts, TotalSplitSeconds, CompletionReason);
	}

	CreateBucketClusters(Buckets, Clusters, OutBuckets);
}

void FLoadBalanceBuilder::CreateBucketClusters(TConstArrayView<FBucket> Buckets, TConstArrayView<FCluster> Clusters,
	TArray<FCluster>& OutBuckets)
{
	OutBuckets.SetNum(NumBuckets, EAllowShrinking::No);
	for (int32 BucketIndex = 0; BucketIndex < NumBuckets; ++BucketIndex)
	{
		const FBucket& Bucket = Buckets[BucketIndex];
		FCluster& OutBucket = OutBuckets[BucketIndex];
		int32 NumRoots = 0;
		for (int32 ClusterIndex : Bucket.ClusterIndices)
		{
			NumRoots += Clusters[ClusterIndex].Roots.Num();
		}
		OutBucket.Vertices.Reset(Bucket.Size);
		OutBucket.Roots.Reset(NumRoots);
		for (int32 ClusterIndex : Bucket.ClusterIndices)
		{
			const FCluster& Cluster = Clusters[ClusterIndex];
			OutBucket.Vertices.Append(Cluster.Vertices);
			OutBucket.Roots.Append(Cluster.Roots);
		}
		Algo::Sort(OutBucket.Vertices);
		OutBucket.Vertices.SetNum(Algo::Unique(OutBucket.Vertices), EAllowShrinking::No);
		Algo::Sort(OutBucket.Roots);
		OutBucket.Roots.SetNum(Algo::Unique(OutBucket.Roots), EAllowShrinking::No);
	}
}

template <typename RangeType, typename MinimumsRangeType, typename ProjectedElementType, typename ProjectionType>
void GetMaxAndMins(RangeType&& Range, ProjectedElementType& OutMaximum, MinimumsRangeType&& InOutMinimums,
	ProjectionType Proj)
{
	int32 NumMinimums = GetNum(InOutMinimums);
	int32 NumRange = GetNum(Range);
	check(NumRange >= NumMinimums && NumMinimums > 0);
	OutMaximum = Proj(Range[0]);
	InOutMinimums[0] = OutMaximum;
	int32 Index;

	// Trivially establish the invariant in the initial condition: at Index == NumMinimums, InOutMinimums contains
	// the sorted minimum values up to Index, and OutMaximum contains the maximum value.
	for (Index = 1; Index < NumMinimums; ++Index)
	{
		ProjectedElementType Element = Proj(Range[Index]);
		InOutMinimums[Index] = Element;
		OutMaximum = FMath::Max(OutMaximum, Element);
	}
	Algo::Sort(InOutMinimums);

	// For each new element, compare it to the previous maximum/minimums and add it if it is bigger/smaller.
	for (; Index < NumRange; ++Index)
	{
		ProjectedElementType Element = Proj(Range[Index]);
		if (Element < InOutMinimums.Last())
		{
			InOutMinimums.Last() = Element;
			Algo::RestoreSort(InOutMinimums, NumMinimums - 1, TLess<ProjectedElementType>());
		}
		OutMaximum = FMath::Max(OutMaximum, Element);
	}
}

TArray<FLoadBalanceBuilder::FCluster> FLoadBalanceBuilder::SplitCluster(FCluster&& InCluster, int32 SplitSize,
	int32 DesiredSizeSpread)
{
	check(SplitSize >= 2);
	const double SplitClusterStartSeconds = FPlatformTime::Seconds();

	// Create the ReachedByRoot graph edges for all vertices, so we know which other roots to update when the
	// vertices of a root are merged into one of the output clusters. There might be a large number of roots
	// and so the ReachedByRoot graph might be too large to fit in memory; restrict it in size to 1000*NumVertices.
	constexpr int32 ReachableByRootEdgesPerVertexLimit = 1000;
	ReachableByRootGraph.Reset();
	ReachableByRootGraphBuffer.Reset();
	TArray<FVertex> RootsInGraph;
	ConstructPartialTransposeGraph(ReachabilityGraph, InCluster.Roots,
		ReachableByRootEdgesPerVertexLimit * NumVertices, ReachableByRootGraphBuffer,
		ReachableByRootGraph, RootsInGraph);
	RootInReachableByRootSet.Init(false, NumVertices);
	for (FVertex Root : RootsInGraph)
	{
		RootInReachableByRootSet[Root] = true;
	}
	ON_SCOPE_EXIT
	{
		ReachableByRootGraph.Empty();
		ReachableByRootGraphBuffer.Empty();
		RootInReachableByRootSet.Empty();
	};

	// Create RootAssigned arraymap to specify whether each root is assigned
	TBitArray<> RootAssigned;
	RootAssigned.SetNumUninitialized(NumVertices);
	RootAssigned.SetRange(0, NumVertices, false);
	int32 NumRemainingRoots = InCluster.Roots.Num();

	// Create one MergeCluster per splitsize
	int32 NumClusters = SplitSize;
	TArray<FMergeCluster> Clusters;
	Clusters.Reserve(NumClusters);
	for (int32 ClusterIndex = 0; ClusterIndex < NumClusters; ++ClusterIndex)
	{
		FMergeCluster& Cluster = Clusters.Emplace_GetRef();
		Cluster.VertexInCluster.Init(false, NumVertices);
		Cluster.RootReductions.SetNumZeroed(NumVertices);
	}

	// Assign the biggest root to output cluster 0. Its better for the algorithm to know where it's headed so it can
	// prefer to merge in roots that reduce well with that biggest root. We cannot seed the other buckets however,
	// because we don't know which other roots will end up NOT being assigned to the bucket with the biggest root.
	{
		FVertex BestRoot = *Algo::MinElement(InCluster.Roots, [this](FVertex A, FVertex B)
			{ return ReachabilityGraph[A].Num() > ReachabilityGraph[B].Num(); });

		check(!RootAssigned[BestRoot]);
		RootAssigned[BestRoot] = true;
		--NumRemainingRoots;
		Clusters[0].Roots.Add(BestRoot);

		CalculateMergeResults(Clusters[0], BestRoot, true /* bWriteResultsToCluster */);
	}

	// Initialize the MergeDatas in each cluster; for better performance do this after assigning the intial seed.
	for (FMergeCluster& Cluster : Clusters)
	{
		TArray<FRootAndClusterMergeData>& MergeDatas = Cluster.MergeDatas;
		MergeDatas.Reserve(NumRemainingRoots);
		for (FVertex Root : InCluster.Roots)
		{
			if (!RootAssigned[Root])
			{
				FRootAndClusterMergeData& MergeData = MergeDatas.Emplace_GetRef();
				MergeData.Root = Root;
				MergeData.RootSize = ReachabilityGraph[Root].Num();
				MergeData.ClusterSizeWhenCalculated = 0;
				MergeData.ReductionValueWhenCalculated = 0;
				// This will only change the value for the first cluster; other clusters remain at
				// ClusterSizeWhenCalculated==0 and ReductionValueWhenCalculated==0.
				UpdateMergeDataReductionValue(Cluster, MergeData);
			}
		}
		Algo::Heapify(MergeDatas, FRootAndClusterMergeData::IsBetter);
	}

	// The main loop: on each iteration of the loop find and execute the best move of a root into a cluster,
	// where best is defined by maximizing reduction of the root's merge into the cluster and minimizing
	// SizeSpread (aka the size of the largest cluster minus the size of the smallest cluster).
	int32 BalancedAmountPerCluster = InCluster.Vertices.Num() / NumClusters;
	TArray<FClusterMergeSelectionData> SelectionDatas;
	const int32 NumRootsToAssign = InCluster.Roots.Num();
	double LastProgressLogSeconds = FPlatformTime::Seconds();
	while (NumRemainingRoots > 0)
	{
		for (FMergeCluster& Cluster : Clusters)
		{
			// We need to update every Cluster's MergeDatas on every loop, rather than just the one that won the last
			// loop, in case the best root in a non-winning cluster was the same as the winner's.
			UpdateClusterMergeDatas(Cluster, RootAssigned);
		}

		// We need to calculate the SizeSpread after taking the best mergeroot for each cluster; prepare for that by
		// finding the current maximum and minimum sized clusters. After completing a speculative merge, the merged cluster
		// might move in place from the smallest cluster to the largest cluster, so calculate the two smallest
		// pre-move clusters so we can use the second-smallest cluster to compute the SizeSpread for that case.
		int32 MaxClusterSize;
		int32 MinClusterSizes[2];
		GetMaxAndMins(Clusters, MaxClusterSize, TArrayView<int32>(MinClusterSizes),
			[&Clusters](const FMergeCluster& Cluster) { return Cluster.VertexInClusterCount; });

		// This loop can run for many minutes; log periodically so it doesn't look like a deadlock.
		const double CurrentSeconds = FPlatformTime::Seconds();
		if (CurrentSeconds - LastProgressLogSeconds >= 30.0)
		{
			UE_CLOGF(bAllowLogging, LogLoadBalance, Log,
				"Split Progress: %d/%d roots assigned into %d clusters (max %d, min %d, target %d).",
				NumRootsToAssign - NumRemainingRoots, NumRootsToAssign, NumClusters, MaxClusterSize,
				MinClusterSizes[0], BalancedAmountPerCluster);
			LastProgressLogSeconds = CurrentSeconds;
		}

		SelectionDatas.Reset();
		for (FMergeCluster& Cluster : Clusters)
		{
			// The root that gives the best reduction (shares the highest number of vertices with the cluster's
			// existing vertices) has been placed into Cluster.MergeDatas[0]. Add a selection data that records
			// the values relevant to our selection metric (Reduction and SizeSpread) if we take it.
			FRootAndClusterMergeData& MergeData = Cluster.MergeDatas[0];
			FClusterMergeSelectionData& SelectionData = SelectionDatas.Emplace_GetRef();
			SelectionData.Root = MergeData.Root;
			SelectionData.Cluster = &Cluster;

			int32 OldSize = Cluster.VertexInClusterCount;
			check(MergeData.IsExact(Cluster));
			SelectionData.Reduction = MergeData.ReductionValueWhenCalculated;
			SelectionData.NewSize = OldSize + MergeData.RootSize - SelectionData.Reduction;

			int32 NewMaximum = FMath::Max(MaxClusterSize, SelectionData.NewSize);
			int32 NewMinimum;
			if (OldSize == MinClusterSizes[0])
			{
				NewMinimum = FMath::Min(SelectionData.NewSize, MinClusterSizes[1]);
			}
			else
			{
				NewMinimum = MinClusterSizes[0];
			}
			SelectionData.SizeSpread = NewMaximum - NewMinimum;
			bool bCausedSizeSpread = NewMaximum > MaxClusterSize;
			bool bSizeSpreadIsAProblem = NewMaximum > BalancedAmountPerCluster;
			bool bSizeSpreadIsOver = SelectionData.SizeSpread > DesiredSizeSpread;
			SelectionData.bOverDesiredSizeSpread = bCausedSizeSpread && bSizeSpreadIsAProblem && bSizeSpreadIsOver;
		}

		// Pick the cluster that had the best value of its best root; merge that root into the cluster.
		FClusterMergeSelectionData* BestData = Algo::MinElement(SelectionDatas, FClusterMergeSelectionData::IsBetter);
		FMergeCluster& BestCluster = *BestData->Cluster;
		int32 Reduction = CalculateMergeResults(BestCluster, BestData->Root, true /* bWriteResultsToCluster */);
		check(Reduction == BestData->Reduction);
		BestCluster.Roots.Add(BestData->Root);
		check(!RootAssigned[BestData->Root]);
		RootAssigned[BestData->Root] = true;
		--NumRemainingRoots;
	}

	TArray<FCluster> OutClusters;
	OutClusters.Reserve(Clusters.Num());
	for (FMergeCluster& Cluster : Clusters)
	{
		FCluster& OutCluster = OutClusters.Emplace_GetRef();
		OutCluster.Vertices.Empty(Cluster.VertexInClusterCount);
		for (FVertex Vertex = 0; Vertex < NumVertices; ++Vertex)
		{
			if (Cluster.VertexInCluster[Vertex])
			{
				OutCluster.Vertices.Add(Vertex);
			}
		}
		OutCluster.Roots = MoveTemp(Cluster.Roots);
	}

	if (bAllowLogging)
	{
		int32 MinClusterVertices = MAX_int32;
		int32 MaxClusterVertices = MIN_int32;
		FString SizesString = FString::JoinBy(OutClusters, TEXT(", "),
			[&MinClusterVertices, &MaxClusterVertices](const FCluster& OutCluster)
			{
				MinClusterVertices = FMath::Min(MinClusterVertices, OutCluster.Vertices.Num());
				MaxClusterVertices = FMath::Max(MaxClusterVertices, OutCluster.Vertices.Num());
				return FString::Printf(TEXT("%d/%d"), OutCluster.Vertices.Num(), OutCluster.Roots.Num());
			});
		UE_LOGF(LogLoadBalance, Log,
			"Split Result (%.1fs): %d output clusters, vertices/roots each: [ %ls ]; "
			"max %d min %d SizeSpread %d (desired %d).",
			FPlatformTime::Seconds() - SplitClusterStartSeconds, OutClusters.Num(), *SizesString,
			MaxClusterVertices, MinClusterVertices, MaxClusterVertices - MinClusterVertices, DesiredSizeSpread);
	}

	return OutClusters;
}

void FLoadBalanceBuilder::UpdateClusterMergeDatas(FMergeCluster& Cluster, TBitArray<>& RootAssigned)
{
	TArray<FRootAndClusterMergeData>& MergeDatas = Cluster.MergeDatas;
	check(!MergeDatas.IsEmpty());

	// MergeDatas is a heap ordered by IsBetter. The stored key used for the IsBetter calculation is the reverse of
	// (ClusterSizeWhenCalculated - ReductionValueWhenCalculated): smaller values of that key are better. That key
	// value may be stale; if so (@see FRootAndClusterMergeData::IsBetter), it is a lower bound on the true current
	// value of that key, and therefore an upper bound on the IsBetter calculation. A stale entry can only look better
	// than its true current value, never worse. This stale key does not change as we grow the cluster. Since the key
	// is possibly stale and the true value might not be as promising as the key looks, we never use it for comparison
	// against values in other clusters without first calling UpdateMergeDataReductionValue.
	for (;;)
	{
		// Pop mergedatas for completed roots off the top as we encounter them.
		while (RootAssigned[MergeDatas[0].Root])
		{
			Algo::HeapPop(MergeDatas, FRootAndClusterMergeData::IsBetter);
			MergeDatas.Pop(EAllowShrinking::No);
			check(!MergeDatas.IsEmpty()); // We only update when there are remaining roots, so it should never be empty
		}

		// We can stop when the value at the top of the heap is exact; we know it is as good or better than the rest
		// of the heap's exact or upperbound values due to the heap's comparison, and since all upperbounds are as good
		// or better than their exact value, it is therefore as good or better than all the exact values as well. We
		// thus have an exact value for the best root.
		{
			const FRootAndClusterMergeData& Top = MergeDatas[0];
			if (Top.IsExact(Cluster))
			{
				return;
			}
		}

		// Pop the old top
		Algo::HeapPop(MergeDatas, FRootAndClusterMergeData::IsBetter);
		FRootAndClusterMergeData Candidate = MergeDatas.Pop(EAllowShrinking::No);

		// Find the exact value of the old top, if not already exact.
		UpdateMergeDataReductionValue(Cluster, Candidate);

		// Push it back onto the heap with its new value. It might stay at the top if it's still the best, or it might
		// go multiple levels down if its exact value is less than the upperbound of multiple values in the heap. That
		// push down into the heap may be temporary, because it might turn out that the new top has a smaller exact
		// value than its upper bound as well, and so once we calculate its new exact value it might go back down
		// beneath the old top.
		MergeDatas.Add(MoveTemp(Candidate));
		Algo::HeapPush(MergeDatas, FRootAndClusterMergeData::IsBetter);
	}
}

int32 FLoadBalanceBuilder::CalculateMergeResults(FMergeCluster& Cluster, FVertex Root, bool bWriteResultsToCluster)
{
	int32 Reduction = 0;
	if (bWriteResultsToCluster)
	{
		TArray<int32>& RootReductions = Cluster.RootReductions;
		for (FVertex Reachable : ReachabilityGraph[Root])
		{
			if (!Cluster.VertexInCluster[Reachable])
			{
				Cluster.VertexInCluster[Reachable] = true;
				// When we add a vertex to the cluster, we need to inform every remainingroot in the cluster that has
				// that vertex in its reachability set that the number of reductions it will have when merged into the
				// cluster has increased by one.
				for (FVertex ReachedByRoot : ReachableByRootGraph[Reachable])
				{
					++RootReductions[ReachedByRoot];
				}
			}
			else
			{
				++Reduction;
			}
		}
		Cluster.VertexInClusterCount += ReachabilityGraph[Root].Num() - Reduction;
	}
	else
	{
		for (FVertex Reachable : ReachabilityGraph[Root])
		{
			Reduction += Cluster.VertexInCluster[Reachable] ? 1 : 0;
		}
	}
	return Reduction;
}

void FLoadBalanceBuilder::UpdateMergeDataReductionValue(FMergeCluster& Cluster, FRootAndClusterMergeData& MergeData)
{
	if (MergeData.IsExact(Cluster))
	{
		return;
	}

	if (RootInReachableByRootSet[MergeData.Root])
	{
		// This root vertex has cached data that lets us do a cheap update. Because this root is in the reachable by
		// root set, we have the bit available for every other vertex about whether that other vertex is reachable
		// from this root. We have therefore been keeping RootReductions up to date for it as we have added other
		// vertices to the cluster since this root was last estimated. The new exact value is the previous exact value
		// plus the current number of RootReductions for it. Add that value into the stored value and clear it.
		TArray<int32>& RootReductions = Cluster.RootReductions;
		MergeData.ReductionValueWhenCalculated += RootReductions[MergeData.Root];
		RootReductions[MergeData.Root] = 0;
	}
	else
	{
		// We don't have the reachedby data for this root, so we have to do the slow calculation of the
		// merge results
		MergeData.ReductionValueWhenCalculated = CalculateMergeResults(Cluster, MergeData.Root,
			false /* bWriteResultsToCluster */);
	}
	MergeData.ClusterSizeWhenCalculated = Cluster.VertexInClusterCount;
}

bool FLoadBalanceBuilder::FRootAndClusterMergeData::IsBetter(const FRootAndClusterMergeData& A,
	const FRootAndClusterMergeData& B)
{
	int32 NumNotReducedA = A.ClusterSizeWhenCalculated - A.ReductionValueWhenCalculated;
	int32 NumNotReducedB = B.ClusterSizeWhenCalculated - B.ReductionValueWhenCalculated;
	if (NumNotReducedA != NumNotReducedB)
	{
		// First maximize reduction, aka maximize sharing, aka minimize NumNotReduced
		return NumNotReducedA < NumNotReducedB;
	}
	if (A.RootSize != B.RootSize)
	{
		// If the reduction is the same, prefer to merge the smaller root; if we can reduce
		// a smaller root by the same amount as a larger root, we should take the smaller root because it
		// adds fewer unreduced vertices
		return A.RootSize < B.RootSize;
	}
	// Prefer earlier root values if all else is equal.
	// TODO: This improves the splitting, I'm not sure why.
	return A.Root < B.Root;
}

bool FLoadBalanceBuilder::FRootAndClusterMergeData::IsExact(const FMergeCluster& Cluster) const
{
	return Cluster.VertexInClusterCount == ClusterSizeWhenCalculated;
}

bool FLoadBalanceBuilder::FClusterMergeSelectionData::IsBetter(const FClusterMergeSelectionData& A,
	const FClusterMergeSelectionData& B)
{
	if (A.bOverDesiredSizeSpread != B.bOverDesiredSizeSpread)
	{
		// If a merge goes over the SizeSpread, don't use it unless all merges go over the SizeSpread
		return !A.bOverDesiredSizeSpread;
	}
	if (A.bOverDesiredSizeSpread && A.SizeSpread != B.SizeSpread)
	{
		// If all merges go over the SizeSpread, pick the one that minimizes the resultant SizeSpread
		return A.SizeSpread < B.SizeSpread;
	}
	if (A.Reduction != B.Reduction)
	{
		// When SizeSpread is not a factor, we want to maximize reduction, aka maximize sharing
		return A.Reduction > B.Reduction;
	}
	// If the reduction is the same, prefer the merge with the smaller final size; if we can reduce
	// a smaller root by the same amount as a larger root, we should take the smaller root because it
	// adds fewer unreduced vertices
	return A.NewSize < B.NewSize;
}

}
