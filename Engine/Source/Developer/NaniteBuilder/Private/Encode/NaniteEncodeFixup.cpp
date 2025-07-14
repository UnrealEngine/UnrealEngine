// Copyright Epic Games, Inc. All Rights Reserved.

#include "NaniteEncodeFixup.h"

#include "Math/UnrealMath.h"
#include "Cluster.h"
#include "ClusterDAG.h"
#include "NaniteDefinitions.h"
#include "NaniteEncodeShared.h"


namespace Nanite
{

void CalculatePageDependenciesAndFixups(
	FResources& Resources,
	TArray<FPageFixups>& PageFixups,
	const TArray<FPage>& Pages,
	const FClusterDAG& ClusterDAG,
	const TArray<FClusterGroupPart>& Parts
)
{
	const TArray<FCluster>& Clusters = ClusterDAG.Clusters;
	const TArray<FClusterGroup>& Groups = ClusterDAG.Groups;
	const uint32 NumPages = Pages.Num();

	Resources.PageStreamingStates.SetNum(NumPages);
	PageFixups.SetNum(NumPages);

	for (const FClusterGroupPart& Part : Parts)
	{
		check(Part.PageIndex < NumPages);

		const FClusterGroup& Group = Groups[Part.GroupIndex];
		check(!Group.bTrimmed);
		for (uint32 ClusterPositionInPart = 0; ClusterPositionInPart < (uint32)Part.Clusters.Num(); ClusterPositionInPart++)
		{
			const FCluster& Cluster = Clusters[Part.Clusters[ClusterPositionInPart]];
			if (Cluster.GeneratingGroupIndex != MAX_uint32)
			{
				const FClusterGroup& GeneratingGroup = Groups[Cluster.GeneratingGroupIndex];
				check(!GeneratingGroup.bTrimmed);

				// First iteration: determine if there are any streaming pages of the generating group this part doesn't belong to
				const bool bDependenciesAlwaysResident = Resources.TrueForAllPages(
					GeneratingGroup.PageRangeKey,
					[PartPageIndex = Part.PageIndex](uint32 PageIndex)
					{
						return PageIndex == PartPageIndex; // Don't count this part's page as a dependency
					},
					true // bStreamingPagesOnly
				);
				if( bDependenciesAlwaysResident )
					continue;	// Dependencies already met by current page and/or root pages

				// Second iteration: add cluster fixup to all page dependencies
				const FClusterFixup ClusterFixup = FClusterFixup(Part.PageIndex, Part.PageClusterOffset + ClusterPositionInPart, GeneratingGroup.PageRangeKey);
				Resources.ForEachPage(
					GeneratingGroup.PageRangeKey,
					[&PageFixups, &ClusterFixup](uint32 PageIndex)
					{
						PageFixups[ PageIndex ].ClusterFixups.Add(ClusterFixup);
					}
				);
			}
		}
	}

	// Generate page dependencies
	Resources.NumClusters = 0;
	for (uint32 PageIndex = 0; PageIndex < NumPages; PageIndex++)
	{
		const FPage& Page = Pages[PageIndex];
		Resources.NumClusters += Page.NumClusters;

		FPageStreamingState& PageStreamingState = Resources.PageStreamingStates[PageIndex];
		PageStreamingState.DependenciesStart = Resources.PageDependencies.Num();
		
		for(const FClusterFixup& ClusterFixup : PageFixups[PageIndex].ClusterFixups)
		{
			uint32 FixupPageIndex = ClusterFixup.GetPageIndex();
			check(FixupPageIndex < NumPages);
			if (FixupPageIndex == PageIndex)	// Never emit dependencies to ourselves
				continue;

			// Only add if not already in the set.
			// O(n^2), but number of dependencies should be tiny in practice.
			bool bFound = false;
			for (uint32 j = PageStreamingState.DependenciesStart; j < (uint32)Resources.PageDependencies.Num(); j++)
			{
				if (Resources.PageDependencies[j] == FixupPageIndex)
				{
					bFound = true;
					break;
				}
			}

			if (bFound)
				continue;

			Resources.PageDependencies.Add(FixupPageIndex);
		}
		PageStreamingState.DependenciesNum = uint16(Resources.PageDependencies.Num() - PageStreamingState.DependenciesStart);
	}

	check(Resources.NumClusters <= (uint32)Clusters.Num());	// There can be unused clusters when trim is used

	// Add hierarchy fixups
	for (uint32 PageIndex = 0; PageIndex < NumPages; PageIndex++)
	{
		const FPage& Page = Pages[PageIndex];
		for (uint32 i = 0; i < Page.PartsNum; i++)
		{
			const FClusterGroupPart& Part = Parts[Page.PartsStartIndex + i];
			const FClusterGroup& Group = Groups[Part.GroupIndex];
			const uint32 HierarchyRootOffset = Resources.HierarchyRootOffsets[Group.MeshIndex];

			// Add fixups to all dependencies of the group, for now, but with one small optimization: Don't add fixups to root
			// pages if there is a streaming page dependency, as we know that one of the streaming pages will have to do the install,
			// so we can omit it from the root pages altogether
			const bool bStreamingPagesOnly = Group.PageRangeKey.HasStreamingPages();
			Resources.ForEachPage(
				Group.PageRangeKey,
				[&Group, &Part, &PageFixups, HierarchyRootOffset](uint32 Page2Index)
				{
					// TODO: For assemblies, this is potentially a whole bunch of data we add to every dependency.
					//		 Could we just store it in one of them and have the other ones find it there?
					for (const FHierarchyNodeRef& NodeRef : Part.HierarchyNodeRefs)
					{
						const uint32 GlobalHierarchyNodeIndex = HierarchyRootOffset + NodeRef.NodeIndex;
						PageFixups[Page2Index].HierarchyFixups.Add(FHierarchyFixup(Part.PageIndex, GlobalHierarchyNodeIndex, NodeRef.ChildIndex, Part.PageClusterOffset, Group.PageRangeKey));
					}
				},
				bStreamingPagesOnly
			);
		}
	}
}

void PerformPageInternalFixup(
	const FResources& Resources,
	const TArray<FPage>& Pages,
	const FClusterDAG& ClusterDAG,
	const TArray<FClusterGroupPart>& Parts,
	uint32 PageIndex,
	TArray<FPackedCluster>& PackedClusters)
{
	const FPage& Page = Pages[PageIndex];

	// Perform page-internal fix up directly on PackedClusters
	for (uint32 LocalPartIndex = 0; LocalPartIndex < Page.PartsNum; LocalPartIndex++)
	{
		const FClusterGroupPart& Part = Parts[Page.PartsStartIndex + LocalPartIndex];
		const FClusterGroup& Group = ClusterDAG.Groups[Part.GroupIndex];
		const bool bRootGroup = !Group.PageRangeKey.HasStreamingPages();

		for (uint32 ClusterPositionInPart = 0; ClusterPositionInPart < (uint32)Part.Clusters.Num(); ClusterPositionInPart++)
		{
			const FCluster& Cluster = ClusterDAG.Clusters[Part.Clusters[ClusterPositionInPart]];
			FPackedCluster& PackedCluster = PackedClusters[Part.PageClusterOffset + ClusterPositionInPart];
			uint32 ClusterFlags = PackedCluster.GetFlags();

			if (bRootGroup)
			{
				ClusterFlags |= NANITE_CLUSTER_FLAG_ROOT_GROUP;
			}

			if (Cluster.GeneratingGroupIndex != MAX_uint32)
			{
				const FClusterGroup& GeneratingGroup = ClusterDAG.Groups[Cluster.GeneratingGroupIndex];

				bool bContainsCurrentPage = false;
				bool bAllDependenciesResident = Resources.TrueForAllPages(
					GeneratingGroup.PageRangeKey,
					[&](uint32 PageIndex)
					{
						if (PageIndex == Cluster.PageIndex)
						{
							bContainsCurrentPage = true;
							return true;
						}
						return false; // contains a streaming page that isn't the current
					},
					true // bStreamingPagesOnly
				);

				if (bAllDependenciesResident)
				{
					// Dependencies met by current page and/or root pages
					ClusterFlags &= ~NANITE_CLUSTER_FLAG_STREAMING_LEAF;
					
					if (!bContainsCurrentPage)
					{
						// Dependencies met by root pages
						ClusterFlags &= ~NANITE_CLUSTER_FLAG_ROOT_LEAF;
					}
				}
			}
			else
			{
				ClusterFlags |= NANITE_CLUSTER_FLAG_FULL_LEAF;
			}
			PackedCluster.SetFlags(ClusterFlags);
		}
	}
}

void BuildFixupChunkData(TArray<uint8>& OutData, const FPageFixups& PageFixups, uint32 NumClusters)
{
	const uint32 FixupChunkSize = FFixupChunk::GetSize(PageFixups.HierarchyFixups.Num(), PageFixups.ClusterFixups.Num());

	OutData.SetNumUninitialized(FixupChunkSize);

	FFixupChunk& FixupChunk					= *(FFixupChunk*)OutData.GetData();
	FixupChunk.Header.Magic					= NANITE_FIXUP_MAGIC;
	FixupChunk.Header.NumClusters			= uint16(NumClusters);
	FixupChunk.Header.NumHierarchyFixups	= PageFixups.HierarchyFixups.Num();
	FixupChunk.Header.NumClusterFixups		= PageFixups.ClusterFixups.Num();

	for (uint32 i = 0; i < (uint32)PageFixups.HierarchyFixups.Num(); i++)
	{
		FixupChunk.GetHierarchyFixup(i) = PageFixups.HierarchyFixups[i];
	}

	for (uint32 i = 0; i < (uint32)PageFixups.ClusterFixups.Num(); i++)
	{
		FixupChunk.GetClusterFixup(i) = PageFixups.ClusterFixups[i];
	}

	check(FixupChunk.GetSize() == FixupChunkSize);
}


} // namespace Nanite
