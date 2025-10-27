// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsEngine/CollisionQueryFilterCallback.h"
#include "PhysicsEngine/ScopedSQHitchRepeater.h"
#include "Physics/PhysicsFiltering.h"
#include "Components/PrimitiveComponent.h"

#include "Physics/Experimental/ChaosInterfaceWrapper.h"
#include "Chaos/GeometryParticles.h"

ECollisionQueryHitType FCollisionQueryFilterCallback::CalcQueryHitType(const FQueryFilterData& InQueryFilter, const FShapeFilterData& InShapeFilter, bool bPreFilter)
{
	const FCollisionFilterData QueryFilter = Chaos::Filter::FQueryFilterBuilder::GetLegacyQueryFilter(InQueryFilter);
	Chaos::Filter::FCombinedShapeFilterData CombinedFilter(InShapeFilter, Chaos::Filter::FInstanceData());
	const FCollisionFilterData ShapeFilter = Chaos::Filter::FShapeFilterBuilder::GetLegacyShapeQueryFilter(CombinedFilter);

	ECollisionQuery QueryType = (ECollisionQuery)QueryFilter.Word0;
	FMaskFilter QuerierMaskFilter;
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const ECollisionChannel QuerierChannel = GetCollisionChannelAndExtraFilter(QueryFilter.Word3, QuerierMaskFilter);

	FMaskFilter ShapeMaskFilter;
	const ECollisionChannel ShapeChannel = GetCollisionChannelAndExtraFilter(ShapeFilter.Word3, ShapeMaskFilter);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	if ((QuerierMaskFilter & ShapeMaskFilter) != 0)	//If ignore mask hit something, ignore it
	{
		return ECollisionQueryHitType::None;
	}

	const uint32 ShapeBit = ECC_TO_BITFIELD(ShapeChannel);
	if (QueryType == ECollisionQuery::ObjectQuery)
	{
		const int32 MultiTrace = (int32)QuerierChannel;
		// do I belong to one of objects of interest?
		if (ShapeBit & QueryFilter.Word1)
		{
			if (bPreFilter)	//In the case of an object query we actually want to return all object types (or first in single case). So in PreFilter we have to trick physx by not blocking in the multi case, and blocking in the single case.
			{

				return MultiTrace ? ECollisionQueryHitType::Touch: ECollisionQueryHitType::Block;
			}
			else
			{
				return ECollisionQueryHitType::Block;	//In the case where an object query is being resolved for the user we just return a block because object query doesn't have the concept of overlap at all and block seems more natural
			}
		}
	}
	else
	{
		// if query channel is Touch All, then just return touch
		if (QuerierChannel == ECC_OverlapAll_Deprecated)
		{
			return ECollisionQueryHitType::Touch;
		}
		// @todo delete once we fix up object/trace APIs to work separate

		uint32 const QuerierBit = ECC_TO_BITFIELD(QuerierChannel);
		ECollisionQueryHitType QuerierHitType = ECollisionQueryHitType::None;
		ECollisionQueryHitType ShapeHitType = ECollisionQueryHitType::None;

		// check if Querier wants a hit
		if ((QuerierBit & ShapeFilter.Word1) != 0)
		{
			QuerierHitType = ECollisionQueryHitType::Block;
		}
		else if ((QuerierBit & ShapeFilter.Word2) != 0)
		{
			QuerierHitType = ECollisionQueryHitType::Touch;
		}

		if ((ShapeBit & QueryFilter.Word1) != 0)
		{
			ShapeHitType = ECollisionQueryHitType::Block;
		}
		else if ((ShapeBit & QueryFilter.Word2) != 0)
		{
			ShapeHitType = ECollisionQueryHitType::Touch;
		}

		// return minimum agreed-upon interaction
		return FMath::Min(QuerierHitType, ShapeHitType);
	}

	return ECollisionQueryHitType::None;
}

ECollisionQueryHitType FCollisionQueryFilterCallback::PostFilter(const FQueryFilterData& FilterData, const ChaosInterface::FQueryHit& Hit)
{
	return PostFilterImp(FilterData, Hit);
}

ECollisionQueryHitType FCollisionQueryFilterCallback::PreFilter(const FQueryFilterData& FilterData, const Chaos::FPerShapeData& Shape, const Chaos::FGeometryParticle& Actor)
{
	return PreFilterImp(FilterData, Shape, Actor);
}

ECollisionQueryHitType FCollisionQueryFilterCallback::PostFilter(const FQueryFilterData& FilterData, const ChaosInterface::FPTQueryHit& Hit)
{
	return PostFilterImp(FilterData, Hit);
}

ECollisionQueryHitType FCollisionQueryFilterCallback::PreFilter(const FQueryFilterData& FilterData, const Chaos::FPerShapeData& Shape, const Chaos::FGeometryParticleHandle& Actor)
{
	return PreFilterImp(FilterData, Shape, Actor);
}

template <typename TParticle>
ECollisionQueryHitType FCollisionQueryFilterCallback::PreFilterBaseImp(const FQueryFilterData& FilterData, const Chaos::FPerShapeData& Shape, const TParticle& Actor)
{
	//SCOPE_CYCLE_COUNTER(STAT_Collision_PreFilter);

	if (!Shape.GetQueryEnabled())
	{
		return ECollisionQueryHitType::None;
	}

	const FCombinedShapeFilterData CombinedShapeFilter = ChaosInterface::GetCombinedShapeFilterData(Shape);

	FBodyInstance* BodyInstance = nullptr;

	if constexpr (std::is_same<TParticle, Chaos::FGeometryParticle>::value)
	{
#if ENABLE_PREFILTER_LOGGING || DETECT_SQ_HITCHES
		BodyInstance = ChaosInterface::GetUserData(Actor);
#endif // ENABLE_PREFILTER_LOGGING || DETECT_SQ_HITCHES
	}

	return PreFilterImp(FilterData, CombinedShapeFilter, BodyInstance);
}

ECollisionQueryHitType FCollisionQueryFilterCallback::PreFilterImp(const FQueryFilterData& FilterData, const Chaos::FPerShapeData& Shape, const Chaos::FGeometryParticle& Actor)
{
	return PreFilterBaseImp(FilterData, Shape, Actor);
}

ECollisionQueryHitType FCollisionQueryFilterCallback::PreFilterImp(const FQueryFilterData& FilterData, const Chaos::FPerShapeData& Shape, const Chaos::FGeometryParticleHandle& Actor)
{
	return PreFilterBaseImp(FilterData, Shape, Actor);
}

ECollisionQueryHitType FCollisionQueryFilterCallback::PreFilterImp(const FQueryFilterData& FilterData, const FCombinedShapeFilterData& CombinedShapeFilter, const FBodyInstance* BodyInstance)
{
#if DETECT_SQ_HITCHES
	FPreFilterRecord* PreFilterRecord = nullptr;
	if (bRecordHitches && (IsInGameThread() || FSQHitchRepeaterCVars::SQHitchDetectionForceNames))
	{
		PreFilterHitchInfo.AddZeroed();
		PreFilterRecord = &PreFilterHitchInfo[PreFilterHitchInfo.Num() - 1];
		
		if(BodyInstance)
		{
			if(UPrimitiveComponent* OwnerComp = BodyInstance->OwnerComponent.Get())
			{
				PreFilterRecord->OwnerComponentReadableName = OwnerComp->GetReadableName();
			}
		}
	}
#endif

	const FInstanceData& ShapeInstanceData = CombinedShapeFilter.GetInstanceData();
	const FShapeFilterData& ShapeFilter = CombinedShapeFilter.GetShapeFilterData();

#if ENABLE_PREFILTER_LOGGING
	static bool bLoggingEnabled = false;
	if (bLoggingEnabled)
	{
		if(BodyInstance && BodyInstance->OwnerComponent.IsValid())
		{
			UE_LOG(LogCollision, Warning, TEXT("[PREFILTER] against %s[%s] : About to check "),
				(BodyInstance->OwnerComponent.Get()->GetOwner()) ? *BodyInstance->OwnerComponent.Get()->GetOwner()->GetName() : TEXT("NO OWNER"),
				*BodyInstance->OwnerComponent.Get()->GetName());
		}

		UE_LOG(LogCollision, Warning, TEXT("ShapeInstanceData : %s"), *ShapeInstanceData.ToString());
		UE_LOG(LogCollision, Warning, TEXT("ShapeFilter : %s"), *ShapeFilter.ToString());
		UE_LOG(LogCollision, Warning, TEXT("QueryFilter : %s"), *FilterData.ToString());
	}
#endif // ENABLE_PREFILTER_LOGGING

	// Shape : shape's Filter Data
	// Querier : filterData that owns the trace
	const Chaos::EFilterFlags ShapeFlags = ShapeFilter.GetFlags();
	const Chaos::EFilterFlags QuerierFlags = FilterData.GetFlags();
	const Chaos::EFilterFlags CommonFlags = ShapeFlags & QuerierFlags;

	// First check complexity, none of them matches
	if (!(CommonFlags & Chaos::EFilterFlags::SimpleCollision) && !(CommonFlags & Chaos::EFilterFlags::ComplexCollision))
	{
		return (PreFilterReturnValue = ECollisionQueryHitType::None);
	}
	
	ECollisionQueryHitType Result = FCollisionQueryFilterCallback::CalcQueryHitType(FilterData, ShapeFilter, true);

	if (Result == ECollisionQueryHitType::Touch && bIgnoreTouches)
	{
		Result = ECollisionQueryHitType::None;
	}

	if (Result == ECollisionQueryHitType::Block && bIgnoreBlocks)
	{
		Result = ECollisionQueryHitType::None;
	}

	// If not already rejected, check ignore actor and component list.
	if (Result != ECollisionQueryHitType::None)
	{
		// See if we are ignoring the actor this shape belongs to (word0 of shape filterdata is actorID)
		if (IgnoreActors.Contains(ShapeInstanceData.GetOwnerId()))
		{
			//UE_LOG(LogTemp, Log, TEXT("Ignoring Actor: %d"), ShapeFilter.word0);
			Result = ECollisionQueryHitType::None;
		}

		if (IgnoreComponents.Contains(ShapeInstanceData.GetComponentId()))
		{
			//UE_LOG(LogTemp, Log, TEXT("Ignoring Component: %d"), shape->getSimulationFilterData().word2);
			Result = ECollisionQueryHitType::None;
		}
	}

#if ENABLE_PREFILTER_LOGGING
	if (bLoggingEnabled)
	{
		uint32 QuerierChannel = FilterData.GetCollisionChannelIndex();
		UE_LOG(LogCollision, Log, TEXT("[PREFILTER] Result for Querier [CHANNEL: %d, FLAG: %x] [%d]"), QuerierChannel, QuerierFlags, (int32)Result);
	}
#endif // ENABLE_PREFILTER_LOGGING

	if (bIsOverlapQuery && Result == ECollisionQueryHitType::Block)
	{
		Result = ECollisionQueryHitType::Touch;	//In the case of overlaps, physx only understands touches. We do this at the end to ensure all filtering logic based on block vs overlap is correct
	}

#if DETECT_SQ_HITCHES
	if (PreFilterRecord)
	{
		PreFilterRecord->Result = Result;
	}
#endif

	return  (PreFilterReturnValue = Result);
}


ECollisionQueryHitType FCollisionQueryFilterCallback::PostFilterImp(const FQueryFilterData& FilterData, bool bIsOverlap)
{
	if (!bIsSweep)
	{
		return ECollisionQueryHitType::Block;
	}
	else if (bIsOverlap && bDiscardInitialOverlaps)
	{
		return ECollisionQueryHitType::None;
	}
	else
	{
		if (bIsOverlap && PreFilterReturnValue == ECollisionQueryHitType::Block)
		{
			// We want to keep initial blocking overlaps and continue the sweep until a non-overlapping blocking hit.
			// We will later report this hit as a blocking hit when we compute the hit type (using CalcQueryHitType).
			return ECollisionQueryHitType::Touch;
		}

		return PreFilterReturnValue;
	}
}

ECollisionQueryHitType FCollisionQueryFilterCallback::PostFilterImp(const FQueryFilterData& FilterData, const ChaosInterface::FQueryHit& Hit)
{
	// Unused in non-sweeps
	if (!bIsSweep)
	{
		return ECollisionQueryHitType::None;
	}

	const auto& SweepHit = static_cast<const ChaosInterface::FLocationHit&>(Hit);
	const bool bIsOverlap = ChaosInterface::HadInitialOverlap(SweepHit);

	return PostFilterImp(FilterData, bIsOverlap);
}

ECollisionQueryHitType FCollisionQueryFilterCallback::PostFilterImp(const FQueryFilterData& FilterData, const ChaosInterface::FPTQueryHit& Hit)
{
	// Unused in non-sweeps
	if (!bIsSweep)
	{
		return ECollisionQueryHitType::None;
	}

	const auto& SweepHit = static_cast<const ChaosInterface::FPTLocationHit&>(Hit);
	const bool bIsOverlap = ChaosInterface::HadInitialOverlap(SweepHit);

	return PostFilterImp(FilterData, bIsOverlap);
}
