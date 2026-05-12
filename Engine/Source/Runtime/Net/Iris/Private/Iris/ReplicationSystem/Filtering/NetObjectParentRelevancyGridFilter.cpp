// Copyright Epic Games, Inc. All Rights Reserved.

#include "Iris/ReplicationSystem/Filtering/NetObjectParentRelevancyGridFilter.h"

#include "Algo/Sort.h"

#include "Iris/Core/IrisLog.h"
#include "Iris/Core/IrisProfiler.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"

#include "Net/Core/NetBitArray.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NetObjectParentRelevancyGridFilter)

void UNetObjectParentRelevancyGridFilter::OnInit(const FNetObjectFilterInitParams& Params)
{
	Super::OnInit(Params);

	if (const UNetObjectParentRelevancyGridFilterConfig* FilterConfig = Cast<UNetObjectParentRelevancyGridFilterConfig>(Params.Config))
	{
		MaxParentChainDepth = (int32)FilterConfig->MaxParentChainDepth;
	}

	NeedParentChainRebuild.Init(Params.CurrentMaxInternalIndex);
	VisitedParents.Init(Params.CurrentMaxInternalIndex);
}

void UNetObjectParentRelevancyGridFilter::OnDeinit()
{
	ParentChains.Empty();
	NeedParentChainRebuild.Empty();
	VisitedParents.Empty();
	Super::OnDeinit();
}

void UNetObjectParentRelevancyGridFilter::OnMaxInternalNetRefIndexIncreased(UE::Net::FInternalNetRefIndex NewMaxInternalIndex)
{
	Super::OnMaxInternalNetRefIndexIncreased(NewMaxInternalIndex);
	NeedParentChainRebuild.SetNumBits(NewMaxInternalIndex);
	VisitedParents.SetNumBits(NewMaxInternalIndex);
}

bool UNetObjectParentRelevancyGridFilter::AddObject(UE::Net::FInternalNetRefIndex ObjectNetIndex, FNetObjectFilterAddObjectParams& Params)
{
	if (!Super::AddObject(ObjectNetIndex, Params))
	{
		return false;
	}

	// Reuse the base class info index for our own ParentChain storage index
	const FObjectLocationInfo& ObjectLocationInfo = static_cast<const FObjectLocationInfo&>(Params.OutInfo);
	const uint32 InfoIndex = ObjectLocationInfo.GetInfoIndex();

	// Allocate new chunks if required
	if (InfoIndex >= uint32(ParentChains.Num()))
	{
		constexpr int32 NumElementsPerChunk = ParentChainsChunkSize / sizeof(FParentChain);
		ParentChains.Add(NumElementsPerChunk);
	}

	FParentChain& ParentChain = ParentChains[InfoIndex];
	ParentChain.ParentNetIndexes.Reset();
	ParentChain.NumImmediateParents = 0;

	// The creation dependencies can only be set after the object was added to Iris.
	// This is why we need to delay building the parent list to PreFilter
	// TODO: Should Iris only allow creation dependencies at replication start.

	// TODO BUG: If a creation dependency is added or removed after the first PreFilter of the object, it will never be picked up and the parent chain won't be rebuilt.
	// Need to add callbacks or flags for this somewhere.

	NeedParentChainRebuild.SetBit(ObjectNetIndex);

	return true;
}

void UNetObjectParentRelevancyGridFilter::RemoveObject(UE::Net::FInternalNetRefIndex ObjectNetIndex, const FNetObjectFilteringInfo& Info)
{
	// Read the info index before the Super clears it
	const FObjectLocationInfo& ObjectLocationInfo = static_cast<const FObjectLocationInfo&>(Info);
	const uint32 InfoIndex = ObjectLocationInfo.GetInfoIndex();

	if (ensure(ParentChains.IsValidIndex((int32)InfoIndex)))
	{
		FParentChain& ParentChain = ParentChains[InfoIndex];
		ParentChain.ParentNetIndexes.Empty();
		ParentChain.NumImmediateParents = 0;
	}

	NeedParentChainRebuild.ClearBit(ObjectNetIndex);

	Super::RemoveObject(ObjectNetIndex, Info);
}

void UNetObjectParentRelevancyGridFilter::PreFilter(FNetObjectPreFilteringParams& Params)
{
	Super::PreFilter(Params);

	IRIS_PROFILER_SCOPE(UNetObjectParentRelevancyGridFilter_ResolveChains);

	NeedParentChainRebuild.ForAllSetBits([this, &Params](UE::Net::FInternalNetRefIndex ObjectIndex)
	{
		const FObjectLocationInfo& ObjectLocationInfo = static_cast<const FObjectLocationInfo&>(Params.FilteringInfos[ObjectIndex]);
		const uint32 InfoIndex = ObjectLocationInfo.GetInfoIndex();
		checkSlow(ParentChains.IsValidIndex(InfoIndex));

		FParentChain& ParentChain = ParentChains[InfoIndex];
		BuildParentChain(ObjectIndex, ParentChain, Params.NetRefIndexManager);

		NeedParentChainRebuild.ClearBit(ObjectIndex);
	});
}

void UNetObjectParentRelevancyGridFilter::BuildParentChain(UE::Net::FInternalNetRefIndex ChildNetIndex, FParentChain& OutParentChain, const UE::Net::FInternalNetRefIndexManager& NetRefIndexManager) const
{
	using namespace UE::Net;

	TArray<FInternalNetRefIndex>& OutParentList = OutParentChain.ParentNetIndexes;

	const FNetBitArrayView FilterObjects = GetFilteredObjects();

	TArray<FInternalNetRefIndex, TInlineAllocator<16>> ParentsToVisit;

	// Immediate parents are stored at the beginning of ChainIndices so that Filter() can test them first and possibly skip the entire parent chain
	for (const FInternalNetRefIndex ParentNetIndex : NetRefIndexManager.GetCreationDependencies(ChildNetIndex))
	{
		// Look at the creation dependencies of this parent 
		ParentsToVisit.Emplace(ParentNetIndex);

		// We can only promote this parent if its part of this filter.
		if (FilterObjects.IsBitSet(ParentNetIndex))
		{
			OutParentList.Emplace(ParentNetIndex);
		}
	}

	const int32 NumImmediateParents = OutParentList.Num();
	ensureMsgf(NumImmediateParents <= UINT8_MAX, TEXT("Object %s has too many creation dependencies: (%d). Max allowed is: (255)"), *NetRefIndexManager.PrintObjectFromIndex(ChildNetIndex), NumImmediateParents);
	OutParentChain.NumImmediateParents = (uint8)(FMath::Min<int32>(NumImmediateParents, UINT8_MAX));

	// A chain is linear if every object only has a single creation dependency
	bool bIsLinearChain = (NumImmediateParents == 1);

	int32 LastIndex = 0;
	while (LastIndex < ParentsToVisit.Num())
	{
		// Stop if the parent chain gets too big
		if (MaxParentChainDepth > 0 && OutParentList.Num() >= MaxParentChainDepth)
		{
			ensureMsgf(false, TEXT("UNetObjectParentRelevancyGridFilter replicated object: %s has a parent dependency chain that exceeds MaxParentChainDepth=%u"), *NetRefIndexManager.PrintObjectFromIndex(ChildNetIndex), MaxParentChainDepth);
			OutParentList.SetNum(MaxParentChainDepth);
			return;
		}

		const int32 CurrentIndexMax = ParentsToVisit.Num();

		// Add the dependencies of the parents added in the last iteration
		for (int32 Index = LastIndex; Index < CurrentIndexMax; ++Index)
		{
			TConstArrayView<const FInternalNetRefIndex> CreationDependencies = NetRefIndexManager.GetCreationDependencies(ParentsToVisit[Index]);

			int32 NumAddedFromThisNode = 0;
			for (const FInternalNetRefIndex ParentNetIndex : CreationDependencies)
			{
				ParentsToVisit.Emplace(ParentNetIndex);

				// We can only promote this parent if its part of this filter.
				if (FilterObjects.IsBitSet(ParentNetIndex))
				{
					OutParentList.Emplace(ParentNetIndex);

					bIsLinearChain &= CreationDependencies.Num() <= 1;
				}
			}
		}

		// Now look at the parents added on this iteration
		LastIndex = CurrentIndexMax;
	}

	OutParentChain.bIsLinearChain = bIsLinearChain;
}

void UNetObjectParentRelevancyGridFilter::Filter(FNetObjectFilteringParams& Params)
{
	using namespace UE::Net;

	IRIS_PROFILER_SCOPE(UNetObjectParentRelevancyGridFilter_Filter);

	// Run the base grid filter first. Then we will look at the filtered in objects to also force their parents to be visible
	Super::Filter(Params);

	VisitedParents.ClearAllBits();

	// Note: We assume the base filter didn't set bits to objects not managed by this filter. If that ever changes we would need to AND with the list of objects owned by this filter.
	FNetBitArrayView FilteredInObjects = Params.OutAllowedObjects;

	FNetBitArrayView::ForAllSetBits(FilteredInObjects, Params.GroupFilteredOutObjects, FNetBitArrayView::AndNotOp, [&](FInternalNetRefIndex ObjectIndex)
	{
		const FObjectLocationInfo& ObjectLocationInfo = static_cast<const FObjectLocationInfo&>(Params.FilteringInfos[ObjectIndex]);
		const uint32 InfoIndex = ObjectLocationInfo.GetInfoIndex();
		checkSlow(ParentChains.IsValidIndex(InfoIndex));

		const FParentChain& ParentChain = ParentChains[InfoIndex];

		bool bAllImmediatesVisited = true;

		for (int32 i=0; i < ParentChain.ParentNetIndexes.Num(); ++i)
		{
			const FInternalNetRefIndex ParentNetIndex = ParentChain.ParentNetIndexes[i];
			const bool bWasVisitedAlready = VisitedParents.IsBitSet(ParentNetIndex);

			// When every parent has a single parent, we can stop the moment we hit a visited one
			if (ParentChain.bIsLinearChain && bWasVisitedAlready)
			{
				break;
			}

			// When we have multiple immediate parents, we can stop if all immediates were visited
			if (i < ParentChain.NumImmediateParents)
			{
				bAllImmediatesVisited &= bWasVisitedAlready;
				
				// If this is the last immediate, look if we can stop iterating
				if (bAllImmediatesVisited && (ParentChain.NumImmediateParents - i == 1))
				{
					break;
				}
			}

			// Flag this parent as visited
			VisitedParents.SetBit(ParentNetIndex);

			// This parent is filtered out by other APIs so we can't actually make it visible. Stop looking at the parent chain immediately otherwise we could make the higher order parents relevant for nothing
			if (Params.GroupFilteredOutObjects.IsBitSet(ParentNetIndex))
			{
				break;
			}
				
			// Force this parent to be relevant
			FilteredInObjects.SetBit(ParentNetIndex);
		}
	});
}

FString UNetObjectParentRelevancyGridFilter::PrintDebugInfoForObject(const FDebugInfoParams& Params, UE::Net::FInternalNetRefIndex ObjectNetIndex) const
{
	FString Result = Super::PrintDebugInfoForObject(Params, ObjectNetIndex);

	const FObjectLocationInfo& ObjectLocationInfo = static_cast<const FObjectLocationInfo&>(Params.FilteringInfos[ObjectNetIndex]);
	const uint32 InfoIndex = ObjectLocationInfo.GetInfoIndex();
	if (InfoIndex < uint32(ParentChains.Num()))
	{
		const FParentChain& Slot = ParentChains[InfoIndex];
		Result += FString::Printf(TEXT(", ParentChainDepth: %d (Immediate: %u)"), Slot.ParentNetIndexes.Num(), Slot.NumImmediateParents);
	}

	return Result;
}
