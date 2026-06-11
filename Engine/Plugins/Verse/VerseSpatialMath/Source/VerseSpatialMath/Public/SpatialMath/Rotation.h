// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "Math/Quat.h"
#include "Templates/TypeHash.h"

#include "Rotation.generated.h"

USTRUCT(BlueprintType, Verse = (Name = "rotation", Module = "SpatialMath", NoAlias, persona_constructible))
struct FVRotation
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Transform")
	FQuat Quaternion = FQuat::Identity;

	VERSESPATIALMATH_API bool operator==(const FVRotation& Other) const;
	friend VERSESPATIALMATH_API uint32 GetTypeHash(const FVRotation& R);

	/**
	 * Allow serialization from a legacy verse::rotation to FVRotation. */
	VERSESPATIALMATH_API bool SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot);
};

template<>
struct TStructOpsTypeTraits<FVRotation> : public TStructOpsTypeTraitsBase2<FVRotation>
{
	enum
	{
		WithIdenticalViaEquality = true,
		WithStructuredSerializeFromMismatchedTag = true,
	};
};

// Only used to do the custom SerializeFromMismatchedTag 
USTRUCT()
struct FVerseRotation_Deprecated_Copy
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Transform")
	FQuat Quaternion = FQuat::Identity;
};
