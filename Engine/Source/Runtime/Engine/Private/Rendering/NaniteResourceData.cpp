// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Rendering/NaniteResourceData.h"
#include "Algo/BinarySearch.h"
#include "ProfilingDebugging/ResourceSize.h"

namespace Nanite
{

bool FResources::HasStreamingData() const
{
	return (uint32)PageStreamingStates.Num() > NumRootPages;
}

int32 FResources::GetAssemblyPartIndex(uint32 PageIndex, uint32 ClusterIndex) const
{
	// Clusters are contiguous per part with the base mesh first, so the part is the last one starting at or before the cluster.
	// A part without clusters shares its start with the next part, and UpperBound skips past it.
	return int32(Algo::UpperBound(AssemblyPartFirstClusters, PackAssemblyPartClusterLocation(PageIndex, ClusterIndex))) - 1;
}

uint32 FResources::GetAssemblyPartIndexForTransform(uint32 AssemblyTransformIndex) const
{
	check(HasAssemblyPartLayout());
	const int32 AssemblyPartIndex = int32(Algo::UpperBound(AssemblyPartFirstTransforms, AssemblyTransformIndex)) - 1;
	check(AssemblyPartIndex >= 0);
	return uint32(AssemblyPartIndex);
}

void FResources::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) const
{
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(sizeof(*this));
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(RootData.GetAllocatedSize());
	if (StreamablePages.IsBulkDataLoaded())
	{
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(StreamablePages.GetBulkDataSize());
	}
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(HierarchyNodes.GetAllocatedSize());
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(HierarchyRootOffsets.GetAllocatedSize());
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(PageStreamingStates.GetAllocatedSize());
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(PageDependencies.GetAllocatedSize());
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(AssemblyTransforms.GetAllocatedSize());
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(AssemblyBoneAttachmentData.GetAllocatedSize());
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(AssemblyPartFirstClusters.GetAllocatedSize());
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(AssemblyPartFirstTransforms.GetAllocatedSize());
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(MaxRayTracingCutClustersPerAssemblyPart.GetAllocatedSize());
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(PageRangeLookup.GetAllocatedSize());
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(BoneIndices.GetAllocatedSize());
}

bool FResources::IsValidPageRangeKey(FPageRangeKey PageRangeKey) const
{
	if (PageRangeKey.IsEmpty())
	{
		// Empty keys are valid
		return true;
	}
	if (PageRangeKey.IsMultiRange())
	{
		// Key is valid if its range fits inside the lookup
		return PageRangeLookup.IsValidIndex(PageRangeKey.GetStartIndex()) &&
			int32(PageRangeKey.GetStartIndex() + PageRangeKey.GetNumPagesOrRanges()) <= PageRangeLookup.Num();
	}
	else
	{
		// Key is valid if its range fits within page count
		return PageStreamingStates.IsValidIndex(PageRangeKey.GetStartIndex()) &&
			int32(PageRangeKey.GetStartIndex() + PageRangeKey.GetNumPagesOrRanges()) <= PageStreamingStates.Num();
	}
}

} // namespace Nanite

void ClearNaniteResources(TPimplPtr<Nanite::FResources>& InResources)
{
	InitNaniteResources(InResources, false /* recreate */);
	*InResources = {};
}

void InitNaniteResources(TPimplPtr<Nanite::FResources>& InResources, bool bRecreate)
{
	if (!InResources.IsValid() || bRecreate)
	{
		InResources = MakePimpl<Nanite::FResources>();
	}
}

uint64 GetNaniteResourcesSize(const TPimplPtr<Nanite::FResources>& InResources)
{
	if (InResources.IsValid())
	{
		return GetNaniteResourcesSize(*InResources);
	}

	return 0;
}

uint64 GetNaniteResourcesSize(const Nanite::FResources& InResources)
{
	uint64 ResourcesSize = 0;
	ResourcesSize += InResources.RootData.GetAllocatedSize();
	ResourcesSize += InResources.HierarchyNodes.GetAllocatedSize();
	ResourcesSize += InResources.HierarchyRootOffsets.GetAllocatedSize();
	ResourcesSize += InResources.PageStreamingStates.GetAllocatedSize();
	ResourcesSize += InResources.PageDependencies.GetAllocatedSize();
	return ResourcesSize;
}

void GetNaniteResourcesSizeEx(const TPimplPtr<Nanite::FResources>& InResources, FResourceSizeEx& CumulativeResourceSize)
{
	if (InResources.IsValid())
	{
		GetNaniteResourcesSizeEx(*InResources.Get(), CumulativeResourceSize);
	}
}

void GetNaniteResourcesSizeEx(const Nanite::FResources& InResources, FResourceSizeEx& CumulativeResourceSize)
{
	InResources.GetResourceSizeEx(CumulativeResourceSize);
}
