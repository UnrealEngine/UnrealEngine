// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "AI/Navigation/NavigationTypes.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_Point.h"

#include "EnvQueryItemType_OrientedPoint.generated.h"

// property layout is important!
// make sure that both UEnvQueryItemType_OrientedPoint and UEnvQueryItemType_Point can safely read/write from the same memory
struct FEnvQueryItemOrientedPointData
{
	FNavLocation NavLocation;
	FRotator Rotation;

	FEnvQueryItemOrientedPointData() {}
	FEnvQueryItemOrientedPointData(const FNavLocation& InNavLocation)
		: NavLocation(InNavLocation), Rotation(FRotator::ZeroRotator) {}
	FEnvQueryItemOrientedPointData(const FTransform& Transform)
		: NavLocation(Transform.GetLocation()), Rotation(Transform.Rotator()) {}
	FEnvQueryItemOrientedPointData(const FVector& InLocation, const NavNodeRef InNodeRef, const FRotator& InRotation)
		: NavLocation(InLocation, InNodeRef), Rotation(InRotation) {}
};

UCLASS(MinimalAPI)
class UEnvQueryItemType_OrientedPoint : public UEnvQueryItemType_Point
{
	GENERATED_UCLASS_BODY()

	typedef FEnvQueryItemOrientedPointData FValueType;

	static AIMODULE_API void SetValue(uint8* RawData, const FTransform& Transform);
	static AIMODULE_API void SetValue(uint8* RawData, const FEnvQueryItemOrientedPointData& Value);
	static AIMODULE_API FEnvQueryItemOrientedPointData GetValue(const uint8* RawData);

	virtual FVector GetItemLocation(const uint8* RawData) const override;
	virtual FRotator GetItemRotation(const uint8* RawData) const override;
	virtual FString GetDescription(const uint8* RawData) const override;
};
