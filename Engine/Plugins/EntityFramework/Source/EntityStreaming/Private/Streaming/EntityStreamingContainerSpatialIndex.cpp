// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Streaming/EntityStreamingContainerSpatialIndex.h"
#include "Streaming/EntityStreamingAssetUserData.h"
#include "Streaming/EntityStreamingFilters.h"
#include "EntityStreamingLog.h"
#include "Streaming/Entity/AssetUserDataEntity.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "Misc/PackageName.h"
#include "UObject/LinkerInstancingContext.h"

#if UE_ENABLE_DEBUG_DRAWING
#include "DrawDebugHelpers.h"
#endif // UE_ENABLE_DEBUG_DRAWING

FEntityStreamingContainerSpatialIndex::FEntityStreamingContainerSpatialIndex(UEntityStreamingAssetUserData* InEntityStreamingAssetUserData)
	: IEntityStreamingContainerInterface(InEntityStreamingAssetUserData)
{
#if !WITH_EDITOR
	InitStreaming(EStreamingGenerationType::Game);
#endif
}

void FEntityStreamingContainerSpatialIndex::InitStreaming(EStreamingGenerationType InType)
{
	check(EntityStreamingAssetUserData);

	UWorld* OuterWorld = Level->GetTypedOuter<UWorld>();
	const FName OuterWorldPackagePath = OuterWorld->GetPackage()->GetLoadedPath().GetPackageFName();

	check(!SpatialIndex.IsValid());

	StreamingCells.Reserve(EntityStreamingAssetUserData->StreamingCells.Num());

	if (OuterWorld->GetPackage()->IsInstanced())
	{
		if (!EntityStreamingAssetUserData->InstancingContext.IsValid())
		{
			EntityStreamingAssetUserData->InstancingContext = MakeUnique<FLinkerInstancingContext>();
		}

		EntityStreamingAssetUserData->InstancingContext->AddPackageMapping(OuterWorldPackagePath, OuterWorld->GetPackage()->GetFName());
#if WITH_EDITOR
		EntityStreamingAssetUserData->InstancingContext->AddTag(UE::EntityPackage::GetDontLoadExternalEntitiesTag());
#endif // WITH_EDITOR
	}

	for (const FEntityStreamingCell& StreamingCell : EntityStreamingAssetUserData->StreamingCells)
	{
		FStreamingCellInstance* StreamingCellInstance = new(StreamingCells) FStreamingCellInstance(StreamingCell);

		switch (InType)
		{
#if WITH_EDITOR
			case EStreamingGenerationType::PlayInEditor:
				[[fallthrough]];

			case EStreamingGenerationType::EditorGame:
				StreamingCellInstance->PackageName = *FString::Printf(TEXT("/Memory/%s"), *StreamingCell.Guid.ToString(EGuidFormats::Base36Encoded));
				break;

			case EStreamingGenerationType::Cooking:
				// InitStreaming should not be called during cooking, so we fallthrough to the default case here.
				[[fallthrough]];
#else
			case EStreamingGenerationType::Game:
				StreamingCellInstance->PackageName = *FString::Printf(TEXT("%s/%s/%s"), *OuterWorldPackagePath.ToString(), FPackageName::GetGeneratedPackageSubPath(), *StreamingCell.Guid.ToString(EGuidFormats::Base36Encoded));

				if (EntityStreamingAssetUserData->InstancingContext)
				{
					EntityStreamingAssetUserData->InstancingContext->AddPackageMapping(StreamingCellInstance->PackageName, *FString::Printf(TEXT("%s/%s/%s"), *OuterWorld->GetPackage()->GetName(), FPackageName::GetGeneratedPackageSubPath(), *StreamingCell.Guid.ToString(EGuidFormats::Base36Encoded)));
				}
				break;
#endif // WITH_EDITOR

			default:
				checkNoEntry();
		}

		StreamingCellInstance->AssetUserData = EntityStreamingAssetUserData;
		bHasFilters |= !StreamingCell.Filters.IsEmpty();

		if (StreamingCell.Prerequisites.IsEmpty())
		{
			StreamingCellInstance->State = FStreamingCellInstance::EState::Initialized;
		}
	}

	if (bHasFilters)
	{
		// The states are those of the world the level is streamed in, which is not its outer world for a streamed level.
		FilterStates = FEntityStreamingFilterStates::Get(Level->GetWorld());
		for (FStreamingCellInstance& StreamingCellInstance : StreamingCells)
		{
			// A cell without a prerequisite is initialized with its level, and has nothing to unload: it cannot be
			// filtered. The compiler gives no filter to the container cell.
			if (StreamingCellInstance.StreamingCell.Prerequisites.IsEmpty())
			{
				if (!StreamingCellInstance.StreamingCell.Filters.IsEmpty())
				{
					UE_LOGF(LogEntityStreaming, Warning, "Cell %ls of level '%ls' has streaming filters but is always loaded: its filters are ignored", *StreamingCellInstance.StreamingCell.Guid.ToString(), *Level->GetPackage()->GetName());
				}
				continue;
			}

			for (const FEntityStreamingFilterGroup& FilterGroup : StreamingCellInstance.StreamingCell.Filters)
			{
				for (const TObjectPtr<UClass>& Filter : FilterGroup.Filters)
				{
					if (Filter)
					{
						StreamingCellInstance.FilterIndices.Add(FilterStates->FindOrAddFilter(Filter));
					}
					else
					{
						// Nothing can set the state of a class that is gone: the group is left with its other filters.
						UE_LOGF(LogEntityStreaming, Warning, "A streaming filter class of cell %ls of level '%ls' is missing: it never allows the cell", *StreamingCellInstance.StreamingCell.Guid.ToString(), *Level->GetPackage()->GetName());
					}
				}
				StreamingCellInstance.FilterGroupEnds.Add(StreamingCellInstance.FilterIndices.Num());
			}
		}
		UpdateFilterStates();
	}

	check(!LocalBounds.IsValid);
	SpatialIndex = MakeUnique<FStaticSpatialIndexType>();
	{
		TArray<TPair<FBox, int32>> PartitionsElements;
		PartitionsElements.Reserve(EntityStreamingAssetUserData->StreamingCells.Num());

		for (int32 StreamingCellIndex = 0; StreamingCellIndex < EntityStreamingAssetUserData->StreamingCells.Num(); StreamingCellIndex++)
		{
			const FEntityStreamingCell& StreamingCell = EntityStreamingAssetUserData->StreamingCells[StreamingCellIndex];

			if (StreamingCell.bIsSpatial)
			{
				PartitionsElements.Add({ StreamingCell.Bounds, StreamingCellIndex });
			}
			else
			{
				NonSpatialIndex.Add(StreamingCellIndex);
			}

			LocalBounds += StreamingCell.Bounds;
		}

		SpatialIndex->Init(MoveTemp(PartitionsElements));
	}
}

void FEntityStreamingContainerSpatialIndex::GatherIntersectingCells(uint32 InUpdateStreamingTaskFrame, TSet<FStreamingCellInstance*>& InOutUnloadedIntersectingSet, TSet<FStreamingCellInstance*>& InOutInitializedNonIntersectingSet)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(GatherIntersectingCells);

	GatherFrame = InUpdateStreamingTaskFrame;
	UpdateFilterStates();
	GatheredFilterStatesGeneration = FilterStatesGeneration;

	for (int32 CellIndex : NonSpatialIndex)
	{
		FStreamingCellInstance& StreamingCell = StreamingCells[CellIndex];

		// A cell its filters exclude is not wanted: it is not loaded, and it is unloaded if it was.
		const EEntityStreamingFilterState FilterState = static_cast<EEntityStreamingFilterState>(StreamingCell.FilterState.load());
		if (FilterState == EEntityStreamingFilterState::Excluded)
		{
			continue;
		}

		// A cell with prerequisites waits for them, as a spatial cell does: filters can split the non-spatial cell in several.
		if (StreamingCell.State == FStreamingCellInstance::EState::Unloaded && CanLoadCellInstance(StreamingCell))
		{
			bool bWasAlreadyInSet;
			InOutUnloadedIntersectingSet.Add(&StreamingCell, &bWasAlreadyInSet);
			check(!bWasAlreadyInSet);
		}

		StreamingCell.LoadFrame = InUpdateStreamingTaskFrame;
		if (FilterState == EEntityStreamingFilterState::Included)
		{
			StreamingCell.InitFrame = InUpdateStreamingTaskFrame;
		}
		StreamingCell.MinSortingPriority = MIN_dbl;
	}

	for (const FStreamContext& StreamContext : LocalStreamContexts)
	{
		const FStaticSpatialIndex::FSphere LoadingSphere(StreamContext.Location, StreamContext.Radius);

		SpatialIndex->ForEachIntersectingElement(LoadingSphere, [this, &LoadingSphere, &StreamContext, &InUpdateStreamingTaskFrame, &InOutUnloadedIntersectingSet](int32 CellIndex)
		{
			FStreamingCellInstance& StreamingCell = StreamingCells[CellIndex];

			auto FastSphereAABBIntersection = [](const FVector& InCenter, const double InRadiusSquared, const FBox& InBox) -> bool
			{
				const FVector ClosestPoint = FVector::Max(InBox.Min, FVector::Min(InCenter, InBox.Max));
				return (ClosestPoint - InCenter).SizeSquared() <= InRadiusSquared;
			};

			if (LoadingSphere.Radius != MAX_dbl && !FastSphereAABBIntersection(LoadingSphere.Center, FMath::Square(FMath::Min(LoadingSphere.Radius, StreamingCell.StreamingCell.StreamingDistance)), StreamingCell.StreamingCell.Bounds))
			{
				return;
			}
			
			// A cell its filters exclude is not wanted, whatever the distance.
			const EEntityStreamingFilterState FilterState = static_cast<EEntityStreamingFilterState>(StreamingCell.FilterState.load());
			if (FilterState == EEntityStreamingFilterState::Excluded)
			{
				return;
			}

			StreamingCell.LoadFrame = InUpdateStreamingTaskFrame;
			
			if (StreamContext.bInit && FilterState == EEntityStreamingFilterState::Included)
			{
				StreamingCell.InitFrame = InUpdateStreamingTaskFrame;
			}

			if (StreamingCell.State == FStreamingCellInstance::EState::Unloaded)
			{
				if (CanLoadCellInstance(StreamingCell))
				{
					bool bWasAlreadyInSet;
					InOutUnloadedIntersectingSet.Add(&StreamingCell, &bWasAlreadyInSet);

					// Compute cosine angle from cell to context direction ratio
					const FVector CellToContext = StreamContext.Location - StreamingCell.StreamingCell.Bounds.GetClosestPointTo(StreamContext.Location);
					const double CellToContextDistSqr = CellToContext.SizeSquared();
					const FVector CellToContextNormal = FMath::IsNearlyZero(CellToContextDistSqr) ? FVector::ZeroVector : (CellToContext * FMath::InvSqrt(CellToContextDistSqr));
					const FVector ContextAxis = FVector(StreamContext.Rotation.Vector() + StreamContext.Velocity).GetSafeNormal();
					const float ContextCosAngle = StreamingCell.StreamingCell.Bounds.IsInsideOrOn(StreamContext.Location) ? -1.0f : (ContextAxis | CellToContextNormal);
					const float ContextCosAngleRatio = ContextCosAngle * 0.5f + 0.5f;

					// Compute square distance from cell to context ratio
					const double ContextDistanceRatio = FMath::Clamp(FMath::SafeDivide(StreamingCell.StreamingCell.Bounds.ComputeSquaredDistanceToPoint(StreamContext.Location), FMath::Square(StreamContext.Radius)), 0.0f, 1.0f);

					// Compute final cell priority for this context
					const double SortingPriority = ContextDistanceRatio * ContextCosAngleRatio;

					if (!bWasAlreadyInSet)
					{
						StreamingCell.MinSortingPriority = SortingPriority;
					}
					else
					{
						StreamingCell.MinSortingPriority = FMath::Min(StreamingCell.MinSortingPriority, SortingPriority);
					}
				}
			}
		});
	}

	// What a cell is wanted for also depends on the cells around it (see the rules in EntityStreamingStateMachine.h).
	// The state machine only reads LoadFrame and InitFrame, so both rules below are applied to them.
	for (FStreamingCellInstance& StreamingCell : StreamingCells)
	{
		// Initializing waits for the prerequisites: a cell that is not in the scene yet is not wanted there before every
		// prerequisite is. The cell stays loaded meanwhile.
		const FStreamingCellInstance::EState CellState = StreamingCell.State;
		const bool bIsBeforeInit = CellState == FStreamingCellInstance::EState::Unloaded || CellState == FStreamingCellInstance::EState::Loading || CellState == FStreamingCellInstance::EState::Loaded;
		if (bIsBeforeInit && StreamingCell.InitFrame == InUpdateStreamingTaskFrame && !CanInitCellInstance(StreamingCell))
		{
			StreamingCell.InitFrame = InUpdateStreamingTaskFrame - 1;
		}

		// Unloading waits for the dependents: a cell stays loaded while one of them is, or is about to be.
		for (int32 DependentCellIndex : StreamingCell.StreamingCell.Dependents)
		{
			FStreamingCellInstance& DependentCell = StreamingCells[DependentCellIndex];
			if (DependentCell.State != FStreamingCellInstance::EState::Unloaded || (!DependentCell.bLoadFailed && InOutUnloadedIntersectingSet.Contains(&DependentCell)))
			{
				StreamingCell.LoadFrame = InUpdateStreamingTaskFrame;
				break;
			}
		}
	}

	// Cached for HasStreamedCells(), so it needs no scan and no read of the cell states of its own.
	bool bFoundStreamedCells = false;

	for (FStreamingCellInstance& StreamingCell : StreamingCells)
	{
		const FStreamingCellInstance::EState CellState = StreamingCell.State;
		// A filtered non-spatial cell counts too: it has to unload when its filters exclude it, wherever the sources are.
		const bool bCanUnload = StreamingCell.StreamingCell.bIsSpatial || !StreamingCell.FilterGroupEnds.IsEmpty();
		bFoundStreamedCells |= bCanUnload && CellState != FStreamingCellInstance::EState::Unloaded;

		if (CellState == FStreamingCellInstance::EState::Initialized)
		{
			if (StreamingCell.InitFrame != InUpdateStreamingTaskFrame)
			{
				if (CanUninitCellInstance(StreamingCell))
				{
					InOutInitializedNonIntersectingSet.Add(&StreamingCell);
				}
			}
		}
	}

	bHasStreamedCells = bFoundStreamedCells;
}

void FEntityStreamingContainerSpatialIndex::UpdateFilterStates()
{
	if (!FilterStates.IsValid())
	{
		return;
	}

	const uint32 Generation = FilterStates->GetGeneration();
	if (Generation == FilterStatesGeneration)
	{
		return;
	}
	FilterStatesGeneration = Generation;

	TArray<int32> AllFilterIndices;
	for (FStreamingCellInstance& StreamingCell : StreamingCells)
	{
		if (!StreamingCell.FilterGroupEnds.IsEmpty())
		{
			StreamingCell.FilterState = static_cast<uint8>(FilterStates->GetGroupsState(StreamingCell.FilterIndices, StreamingCell.FilterGroupEnds));
			AllFilterIndices.Append(StreamingCell.FilterIndices);
		}
	}

	// A filter nobody sets never allows its cells: say so once, as soon as some client has set a filter state.
	if (!bReportedUnsetFilters && Generation != 0)
	{
		bReportedUnsetFilters = true;
		for (FName UnsetFilter : FilterStates->GetUnsetFilters(AllFilterIndices))
		{
			UE_LOGF(LogEntityStreaming, Warning, "Level '%ls' has streaming cells filtered by '%ls', and nothing has set the state of that filter: it never allows these cells", *Level->GetPackage()->GetName(), *UnsetFilter.ToString());
		}
	}
}

bool FEntityStreamingContainerSpatialIndex::CanLoadCellInstance(const FStreamingCellInstance& InStreamingCellInstance) const
{
	// A cell loads once every prerequisite is loaded: it does not have to be in the scene, which is what lets the cells
	// below a cell that is only kept loaded (a LoadOnly streaming filter, for one) be loaded too.
	// Only the states a prerequisite cannot leave for Unloaded outside the streaming task count: a prerequisite on its
	// way to, or out of, the scene could be unloaded by the game thread while this cell is requested.
	for (int32 PrerequisiteCellIndex : InStreamingCellInstance.StreamingCell.Prerequisites)
	{
		const FStreamingCellInstance::EState PrerequisiteState = StreamingCells[PrerequisiteCellIndex].State;
		if (PrerequisiteState != FStreamingCellInstance::EState::Loaded && PrerequisiteState != FStreamingCellInstance::EState::Initialize && PrerequisiteState != FStreamingCellInstance::EState::Initialized)
		{
			return false;
		}
	}

	return true;
}

bool FEntityStreamingContainerSpatialIndex::CanInitCellInstance(const FStreamingCellInstance& InStreamingCellInstance) const
{
	// The entities of a cell are added to entities of its prerequisites, which have to be in the scene first.
	for (int32 PrerequisiteCellIndex : InStreamingCellInstance.StreamingCell.Prerequisites)
	{
		if (StreamingCells[PrerequisiteCellIndex].State != FStreamingCellInstance::EState::Initialized)
		{
			return false;
		}
	}

	return true;
}

bool FEntityStreamingContainerSpatialIndex::CanUninitCellInstance(const FStreamingCellInstance& InStreamingCellInstance) const
{
	// A cell leaves the scene once no dependent is in it, on its way to it or out of it, or wanted in it by the last
	// gather. A dependent that is only loaded does not hold it: that is the job of the unload rule.
	for (int32 DependentCellIndex : InStreamingCellInstance.StreamingCell.Dependents)
	{
		const FStreamingCellInstance& DependentCell = StreamingCells[DependentCellIndex];
		const FStreamingCellInstance::EState DependentState = DependentCell.State;
		if (DependentState != FStreamingCellInstance::EState::Unloaded && DependentState != FStreamingCellInstance::EState::Loading && DependentState != FStreamingCellInstance::EState::Loaded)
		{
			return false;
		}

		if (DependentCell.InitFrame == GatherFrame && !DependentCell.bLoadFailed)
		{
			return false;
		}
	}

	return true;
}

bool FEntityStreamingContainerSpatialIndex::HasStreamedCells() const
{
	return bHasStreamedCells;
}

bool FEntityStreamingContainerSpatialIndex::HasPendingFilterChange() const
{
	// Read by the streaming update task, as GatheredFilterStatesGeneration is written by it.
	return FilterStates.IsValid() && FilterStates->GetGeneration() != GatheredFilterStatesGeneration;
}

void FEntityStreamingContainerSpatialIndex::GetCellsInTransit(TArray<FStreamingCellInstance*>& OutCells)
{
	for (FStreamingCellInstance& StreamingCell : StreamingCells)
	{
		if (StreamingCell.State != FStreamingCellInstance::EState::Unloaded && StreamingCell.State != FStreamingCellInstance::EState::Initialized)
		{
			OutCells.Add(&StreamingCell);
		}
	}
}

#if UE_ENABLE_DEBUG_DRAWING
void FEntityStreamingContainerSpatialIndex::DebugDraw()
{
	{
		const FTransform LocalToWorld = WorldToLocal.Inverse();
		const FVector WorldCenter = LocalToWorld.TransformPosition(LocalBounds.GetCenter());
		const FQuat WorldRotation = LocalToWorld.GetRotation();

		DrawDebugBox(Level->GetWorld(), WorldCenter, LocalBounds.GetExtent(), WorldRotation, IsActive() ? FColor::Green : FColor::Orange, false);
	}

	if (IsActive())
	{
		for (FStreamingCellInstance& StreamingCell : StreamingCells)
		{
			if (StreamingCell.State != FStreamingCellInstance::EState::Initialized)
			{
				FColor Color;

				switch (StreamingCell.State)
				{
					case FStreamingCellInstance::EState::Unloaded:
						Color = FColor::Black;
						break;
					case FStreamingCellInstance::EState::Loading:
						Color = FColor::Blue;
						break;
					case FStreamingCellInstance::EState::Loaded:
						Color = FColor::Green;
						break;
					case FStreamingCellInstance::EState::PendingInit:
					case FStreamingCellInstance::EState::Initialize:
						Color = FColor::White;
						break;
					case FStreamingCellInstance::EState::PendingUninit:
					case FStreamingCellInstance::EState::Uninitialize:
						Color = FColor::Red;
						break;
				}

				const FVector WorldCenter = WorldToLocal.InverseTransformPosition(StreamingCell.StreamingCell.Bounds.GetCenter());
				const FQuat WorldRotation = WorldToLocal.GetRotation().Inverse();
				DrawDebugBox(Level->GetWorld(), WorldCenter, StreamingCell.StreamingCell.Bounds.GetExtent(), WorldRotation, Color, false);
			}
		}
	}
}
#endif // UE_ENABLE_DEBUG_DRAWING