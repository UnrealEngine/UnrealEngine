// Copyright Epic Games, Inc. All Rights Reserved.

#include "Streaming/EntityStreamingContainerSpatialIndex.h"
#include "Streaming/EntityStreamingAssetUserData.h"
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

		if (StreamingCell.Prerequisites.IsEmpty())
		{
			StreamingCellInstance->State = FStreamingCellInstance::EState::Initialized;
		}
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

	for (int32 CellIndex : NonSpatialIndex)
	{
		FStreamingCellInstance& StreamingCell = StreamingCells[CellIndex];

		if (StreamingCell.State == FStreamingCellInstance::EState::Unloaded)
		{
			bool bWasAlreadyInSet;
			InOutUnloadedIntersectingSet.Add(&StreamingCell, &bWasAlreadyInSet);
			check(!bWasAlreadyInSet);
		}

		StreamingCell.LoadFrame = InUpdateStreamingTaskFrame;
		StreamingCell.InitFrame = InUpdateStreamingTaskFrame;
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
			
			StreamingCell.LoadFrame = InUpdateStreamingTaskFrame;
			
			if (StreamContext.bInit)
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

	// Cached for HasStreamedCells(), so it needs no scan and no read of the cell states of its own.
	bool bFoundStreamedCells = false;

	for (FStreamingCellInstance& StreamingCell : StreamingCells)
	{
		const FStreamingCellInstance::EState CellState = StreamingCell.State;
		bFoundStreamedCells |= StreamingCell.StreamingCell.bIsSpatial && CellState != FStreamingCellInstance::EState::Unloaded;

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

bool FEntityStreamingContainerSpatialIndex::CanLoadCellInstance(const FStreamingCellInstance& InStreamingCellInstance) const
{
	for (int32 PrerequisiteIndex = 0; PrerequisiteIndex < InStreamingCellInstance.StreamingCell.Prerequisites.Num(); PrerequisiteIndex++)
	{
		const int32 PrerequisiteNodeCellIndex = InStreamingCellInstance.StreamingCell.Prerequisites[PrerequisiteIndex];
		if (StreamingCells[PrerequisiteNodeCellIndex].State != FStreamingCellInstance::EState::Initialized)
		{
			return false;
		}
	}

	return true;
}

bool FEntityStreamingContainerSpatialIndex::CanUninitCellInstance(const FStreamingCellInstance& InStreamingCellInstance) const
{
	for (int32 DependentIndex = 0; DependentIndex < InStreamingCellInstance.StreamingCell.Dependents.Num(); DependentIndex++)
	{
		const int32 DependentCellNodeIndex = InStreamingCellInstance.StreamingCell.Dependents[DependentIndex];
		if (StreamingCells[DependentCellNodeIndex].State != FStreamingCellInstance::EState::Unloaded)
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