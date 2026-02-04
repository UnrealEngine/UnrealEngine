// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoSurrogateComponent.h"
#include "FastGeoSurrogateActor.h"
#include "FastGeoContainer.h"
#include "FastGeoComponent.h"
#include "FastGeoPrimitiveComponent.h"
#include "FastGeoWorldSubsystem.h"
#include "FastGeoSurrogateBodyInstanceIndex.h"
#include "FastGeoSurrogateComponentDescriptor.h"
#include "WorldPartition/WorldPartitionRuntimeCellInterface.h"
#include "GameFramework/Actor.h"
#include "Engine/Level.h"

UFastGeoSurrogateComponent::UFastGeoSurrogateComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetHiddenInGame(true);
	SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	SetCollisionObjectType(ECC_WorldStatic);
	SetCollisionResponseToAllChannels(ECR_Block);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	bAffectDynamicIndirectLighting = false;
	bAffectDistanceFieldLighting = false;
	bNeverNeedsRenderUpdate = true;
	SetMobility(EComponentMobility::Static);
}

void UFastGeoSurrogateComponent::OnRegister()
{
	if (AFastGeoSurrogateActor* SurrogateActor = Cast<AFastGeoSurrogateActor>(GetOwner()); ensure(SurrogateActor))
	{
		if (const FFastGeoSurrogateComponentDescriptor* ComponentDesc = SurrogateActor->GetSurrogateComponentDescriptor(DescriptorIndex); ensure(ComponentDesc))
		{
			SetSurrogateComponentDescriptor(*ComponentDesc);
		}
	}

	Super::OnRegister();
}

void UFastGeoSurrogateComponent::SetSurrogateComponentDescriptor(const FFastGeoSurrogateComponentDescriptor& InComponentDesc)
{
	check(!IsPhysicsStateCreated());
	BodyInstance.SetCollisionEnabled(InComponentDesc.CollisionEnabled);
	BodyInstance.SetObjectType(InComponentDesc.ObjectType);
	BodyInstance.SetResponseToChannels(InComponentDesc.ResponseContainer);
	BodyInstance.SetWalkableSlopeOverride(InComponentDesc.WalkableSlopeOverride, true);
	CanCharacterStepUpOn = InComponentDesc.CanCharacterStepUpOn;
}

FBoxSphereBounds UFastGeoSurrogateComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	AActor* Owner = GetOwner();
	ULevel* Level = Owner ? Owner->GetLevel() : nullptr;
	if (const IWorldPartitionCell* Cell = Level ? Level->GetWorldPartitionRuntimeCell() : nullptr)
	{
		return Cell->GetContentBounds();
	}

	const FVector Origin = LocalToWorld.GetLocation();
	return FBoxSphereBounds(Origin, FVector(1.f), 1.f);
}

bool UFastGeoSurrogateComponent::ShouldCreatePhysicsState() const
{
	if (!UFastGeoWorldSubsystem::ShouldAllowSurrogateComponents())
	{
		return false;
	}
	return Super::ShouldCreatePhysicsState();
}

void UFastGeoSurrogateComponent::OnCreatePhysicsState()
{
	// Skip PrimitiveComponent implementation
	USceneComponent::OnCreatePhysicsState();

	if (!IsAsyncCreatePhysicsStateRunning())
	{
		OnComponentPhysicsStateChanged.Broadcast(this, EComponentPhysicsStateChange::Created);
	}
}

ECollisionEnabled::Type UFastGeoSurrogateComponent::GetCollisionEnabled() const
{
	if (AFastGeoSurrogateActor* SurrogateOwner = Cast<AFastGeoSurrogateActor>(GetOwner()))
	{
		if (!SurrogateOwner->IsActive())
		{
			return ECollisionEnabled::NoCollision;
		}
	}
	return Super::GetCollisionEnabled();
}

ECollisionResponse UFastGeoSurrogateComponent::GetCollisionResponseToChannel(ECollisionChannel Channel) const
{
	if (AFastGeoSurrogateActor* SurrogateOwner = Cast<AFastGeoSurrogateActor>(GetOwner()))
	{
		if (!SurrogateOwner->IsActive())
		{
			return ECollisionResponse::ECR_Ignore;
		}
	}
	return Super::GetCollisionResponseToChannel(Channel);
}

const FCollisionResponseContainer& UFastGeoSurrogateComponent::GetCollisionResponseToChannels() const
{
	if (AFastGeoSurrogateActor* SurrogateOwner = Cast<AFastGeoSurrogateActor>(GetOwner()))
	{
		if (!SurrogateOwner->IsActive())
		{
			static const FCollisionResponseContainer AllIgnoreContainer = []() 
			{
				FCollisionResponseContainer Container;
				Container.SetAllChannels(ECollisionResponse::ECR_Ignore);
				return Container;
			}();

			return AllIgnoreContainer;
		}
	}
	return Super::GetCollisionResponseToChannels();
}

void UFastGeoSurrogateComponent::RegisterBodyInstances(const TArray<FBodyInstance*>& InBodyInstances)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UFastGeoSurrogateComponent::RegisterBodyInstances);
	check(RegisteredBodyInstanceCount == 0);
	check(IndexToBodyInstance.IsEmpty());
	IndexToBodyInstance.SetNumZeroed(InBodyInstances.Num());
	for (FBodyInstance* BodyInst : InBodyInstances)
	{
		if (BodyInst)
		{
			check(FFastGeoSurrogateBodyInstanceIndex::IsEncoded(BodyInst->InstanceBodyIndex));
			const int32 ArrayIndex = FFastGeoSurrogateBodyInstanceIndex::Decode(BodyInst->InstanceBodyIndex);
			check(IndexToBodyInstance.IsValidIndex(ArrayIndex));
			check(!IndexToBodyInstance[ArrayIndex]);
			IndexToBodyInstance[ArrayIndex] = BodyInst;
		}
	}
}

void UFastGeoSurrogateComponent::UnregisterBodyInstances()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UFastGeoSurrogateComponent::UnregisterBodyInstances);
	RegisteredBodyInstanceCount = 0;
	IndexToBodyInstance.Reset();
}

FBodyInstance* UFastGeoSurrogateComponent::GetBodyInstance(FName BoneName, bool bGetWelded, int32 Index) const
{
	if (Index != INDEX_NONE && FFastGeoSurrogateBodyInstanceIndex::IsEncoded(Index))
	{
		const int32 LocalIndex = FFastGeoSurrogateBodyInstanceIndex::Decode(Index);
		if (IndexToBodyInstance.IsValidIndex(LocalIndex))
		{
			check(IndexToBodyInstance[LocalIndex]);
			return IndexToBodyInstance[LocalIndex];
		}
		return nullptr;
	}
	return Super::GetBodyInstance(BoneName, bGetWelded, Index);
}