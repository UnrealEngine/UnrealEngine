// Copyright Epic Games, Inc. All Rights Reserved.

#include "LearningAgentsDepthMapComponent.h"
#include "LearningLog.h"
#include "GameFramework/Actor.h"
#include "CollisionQueryParams.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"

ULearningAgentsDepthMapComponent::ULearningAgentsDepthMapComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
}

const TArray<float>& ULearningAgentsDepthMapComponent::GetDepthMapFlatArray() const
{
	return DepthMapFlatArray;
}

void ULearningAgentsDepthMapComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	BatchUpdateDepthMap();
}

void ULearningAgentsDepthMapComponent::BeginPlay()
{
	Super::BeginPlay();

	const int32 Size = DepthMapConfig.Height * DepthMapConfig.Width;
	DepthMapFlatArray.SetNumUninitialized(Size);
	DepthMapDirections.SetNumUninitialized(Size);
	GenerateDepthMapDirections();
}

void ULearningAgentsDepthMapComponent::GenerateDepthMapDirections()
{
	const float HalfHFOV = FMath::DegreesToRadians(DepthMapConfig.HorizontalFOV / 2);
	const float HalfVFOV = HalfHFOV / DepthMapConfig.AspectRatio;

	for (int32 H = 0; H < DepthMapConfig.Height; H++)
	{
		for (int32 W = 0; W < DepthMapConfig.Width; W++)
		{
			const float U = -1 * (((W + 0.5f) / DepthMapConfig.Width) * 2.0f - 1.0f);
			const float V = -1 * (((H + 0.5f) / DepthMapConfig.Height) * 2.0f - 1.0f);

			FVector LocalDirection(U * FMath::Tan(HalfHFOV), 1.0f, V * FMath::Tan(HalfVFOV));
			LocalDirection.Normalize();

			DepthMapDirections[H * DepthMapConfig.Width + W] = LocalDirection;
		}
	}
}

float ULearningAgentsDepthMapComponent::CastDepthRay(const FVector RayDirection)
{
	TObjectPtr<AActor> OwnerActor = GetOwner();
	TObjectPtr<UWorld> World = GetWorld();

	if (!OwnerActor)
	{
		UE_LOG(LogLearning, Error, TEXT("Cannot Cast Depth Ray due to invalid owner actor."));

		return EncodeDepthValue(0.0f);
	}

	if (!World)
	{
		UE_LOG(LogLearning, Error, TEXT("Cannot Cast Depth Ray due to invalid world object."));

		return EncodeDepthValue(0.0f);
	}

	const FTransform RayTransform = OwnerActor->GetActorTransform();
	const FVector RayStartWorld = RayTransform.TransformPosition(FVector::ZeroVector);
	const FVector RayEndWorld = RayTransform.TransformPosition(RayDirection * DepthMapConfig.MaxDistance);

	FCollisionObjectQueryParams ObjectQueryParams;
	ObjectQueryParams.AddObjectTypesToQuery(CollisionChannel);

	FCollisionQueryParams TraceParams;
	TraceParams.AddIgnoredActor(GetOwner());

	FHitResult TraceHit;
	const bool bHit = World->LineTraceSingleByObjectType(TraceHit, RayStartWorld, RayEndWorld, ObjectQueryParams, TraceParams);

	return EncodeDepthValue(bHit ? 1.0f - TraceHit.Distance / DepthMapConfig.MaxDistance : 0.0f);
}

void ULearningAgentsDepthMapComponent::BatchUpdateDepthMap()
{ 
	const int32 Size = DepthMapDirections.Num();

	int32 Start = BatchCastingCounter;
	int32 End = (DepthRaysBatchSize > 0) ? FMath::Min(Start + DepthRaysBatchSize, Size): Size;
	BatchCastingCounter = (End == Size) ? 0 : End;

	for (int32 i = Start; i < End; i++)
	{
		DepthMapFlatArray[i] = CastDepthRay(DepthMapDirections[i]);
	}
}

float ULearningAgentsDepthMapComponent::EncodeDepthValue(const float DepthValue)
{
	return DepthMapConfig.bInvertEncoding ? 1.0f - DepthValue : DepthValue;
}
