// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SpatialMath/Rotation.h"
#include "SpatialMath/Vector3.h"

#include "Transform.generated.h"

USTRUCT(BlueprintType, Verse = (Name = "transform", Module = "SpatialMath", NoAlias, persona_constructible))
struct FVTransform
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = General)
	FVVector3 Translation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = General)
	FVRotation Rotation;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = General, meta =(Units=x))
	FVVector3 Scale = {1.0, 1.0, 1.0};

	VERSESPATIALMATH_API bool operator==(const FVTransform& Other) const;
	friend VERSESPATIALMATH_API uint32 GetTypeHash(const FVTransform& T);
};

template<> struct TStructOpsTypeTraits<FVTransform> : public TStructOpsTypeTraitsBase2<FVTransform>
{
	enum
	{
		WithIdenticalViaEquality = true,
	};
};

namespace VerseSpatialMath
{
	// Native only API
	VERSESPATIALMATH_API FVTransform IdentityTransform();
	VERSESPATIALMATH_API FTransform GetFTransform(const FVTransform& InTransform);
	VERSESPATIALMATH_API FVTransform CreateFromFTransform(const FTransform& Transform);
}
