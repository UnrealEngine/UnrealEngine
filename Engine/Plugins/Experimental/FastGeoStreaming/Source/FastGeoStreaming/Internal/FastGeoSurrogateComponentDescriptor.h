// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/EngineTypes.h"
#include "Components/PrimitiveComponent.h"
#include "FastGeoSurrogateComponentDescriptor.generated.h"

USTRUCT()
struct FFastGeoSurrogateComponentDescriptor
{
	GENERATED_BODY()

	UPROPERTY()
	TEnumAsByte<ECollisionEnabled::Type> CollisionEnabled;

	UPROPERTY()
	TEnumAsByte<ECollisionChannel> ObjectType;

	UPROPERTY()
	FCollisionResponseContainer ResponseContainer;

	UPROPERTY()
	FWalkableSlopeOverride WalkableSlopeOverride;

	UPROPERTY()
	TEnumAsByte<ECanBeCharacterBase> CanCharacterStepUpOn;

	FFastGeoSurrogateComponentDescriptor()
		: CollisionEnabled(ECollisionEnabled::NoCollision)
		, ObjectType(ECollisionChannel::ECC_WorldStatic)
		, CanCharacterStepUpOn(ECanBeCharacterBase::ECB_No)
	{
	}

#if WITH_EDITOR
	FFastGeoSurrogateComponentDescriptor(const UPrimitiveComponent& InPrimitiveComponent)
		: CollisionEnabled(InPrimitiveComponent.BodyInstance.GetCollisionEnabled())
		, ObjectType(InPrimitiveComponent.BodyInstance.GetObjectType())
		, ResponseContainer(InPrimitiveComponent.BodyInstance.GetResponseToChannels())
		, WalkableSlopeOverride(InPrimitiveComponent.BodyInstance.GetWalkableSlopeOverride())
		, CanCharacterStepUpOn(InPrimitiveComponent.CanCharacterStepUpOn)
	{
	}
#endif

	FORCEINLINE bool operator==(const FFastGeoSurrogateComponentDescriptor& Other) const
	{
		return CollisionEnabled == Other.CollisionEnabled &&
			ObjectType == Other.ObjectType &&
			ResponseContainer == Other.ResponseContainer &&
			WalkableSlopeOverride.WalkableSlopeBehavior == Other.WalkableSlopeOverride.WalkableSlopeBehavior &&
			WalkableSlopeOverride.WalkableSlopeAngle == Other.WalkableSlopeOverride.WalkableSlopeAngle &&
			CanCharacterStepUpOn == Other.CanCharacterStepUpOn;
	}
};