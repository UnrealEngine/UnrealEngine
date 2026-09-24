// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Vector.h"
#include "Templates/TypeHash.h"

#include "Vector3.generated.h"

USTRUCT(BlueprintType, Verse = (Name = "vector3", Module = "SpatialMath", NoAlias, persona_constructible))
struct FVVector3
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = General, meta = (DisplayName = "Forward"))
	double Forward = 0.0;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = General, meta = (DisplayName = "Left"))
	double Left = 0.0;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = General, meta = (DisplayName = "Up"))
	double Up = 0.0;

	VERSESPATIALMATH_API bool operator==(const FVVector3& Other) const;
	friend VERSESPATIALMATH_API uint32 GetTypeHash(const FVVector3& V);

#if WITH_EDITOR
	/**
	* Post Serializer to do the flip of right to left handedness
	* @param Ar - A reference to the Archive to serialized to / from */
	VERSESPATIALMATH_API bool Serialize(FArchive& Ar);
	VERSESPATIALMATH_API void PostSerialize(const FArchive& Ar);
#endif // WITH_EDITOR
};

namespace VerseSpatialMath
{
	// Native only utility API
	VERSESPATIALMATH_API FVVector3 CreateVector3(double InForward, double InLeft, double InUp);

	// Convert a direction or location from UE's XYZ coordinates to Verse's LUF coordinates
	VERSESPATIALMATH_API FVVector3 FromFVector(const FVector& V);

	// Convert a FVector of scalars to an FVVector3 of scalars (no mangling necessary)
	VERSESPATIALMATH_API FVVector3 FromScalarFVector(const FVector& V);

	// Convert an "axis of rotation" vector from UE's XYZ, left-handed winding to Verse's LUF, right-handed winding
	VERSESPATIALMATH_API FVVector3 FromAxisFVector(const FVector& V);

	// Convert a direction or location from Verse's LUF to UE's XYZ coordinates
	VERSESPATIALMATH_API FVector ToFVector(const FVVector3& V);

	// Convert a FVVector3 of scalars to an FVector (no mangling necessary)
	VERSESPATIALMATH_API FVector ToScalarFVector(const FVVector3& V);

	// Convert an "axis of rotation" vector from verse's LUF, right-handed winding to UE's XYZ, left-handed winding
	VERSESPATIALMATH_API FVector ToAxisFVector(const FVVector3& V);

	// Convert a direction or location from UE's XYZ coordinates to Verse's LUF coordinates
	VERSESPATIALMATH_API FVVector3 FromDVector(const UE::Math::TVector<double>& V);

	// Convert a FVector of scalars to an FVVector3 of scalars (no mangling necessary)
	VERSESPATIALMATH_API FVVector3 FromScalarDVector(const UE::Math::TVector<double>& V);

	// Convert an "axis of rotation" vector from UE's XYZ, left-handed winding to Verse's LUF, right-handed winding
	VERSESPATIALMATH_API FVVector3 FromAxisDVector(const UE::Math::TVector<double>& V);

	// Convert a direction or location from Verse's LUF to UE's XYZ coordinates
	VERSESPATIALMATH_API UE::Math::TVector<double> ToDVector(const FVVector3& V);

	// Convert a FVVector3 of scalars to an FVector (no mangling necessary)
	VERSESPATIALMATH_API UE::Math::TVector<double> ToScalarDVector(const FVVector3& V);

	// Convert an "axis of rotation" vector from verse's LUF, right-handed winding to UE's XYZ, left-handed winding
	VERSESPATIALMATH_API UE::Math::TVector<double> ToAxisDVector(const FVVector3& V);
	VERSESPATIALMATH_API FString ToString(const FVVector3& V);
	VERSESPATIALMATH_API bool IsEqual(const FVVector3& A, const FVVector3& B, double Tolerance = DOUBLE_SMALL_NUMBER);
}

template<> struct TStructOpsTypeTraits<FVVector3> : public TStructOpsTypeTraitsBase2<FVVector3>
{
	enum
	{
		WithIdenticalViaEquality = true,
#if WITH_EDITOR
		WithSerializer = true,
		WithNessCompatibleSerializer = true,
		WithPostSerialize = true,
#endif
	};
#if WITH_EDITOR
	static constexpr EPropertyObjectReferenceType WithSerializerObjectReferences = EPropertyObjectReferenceType::None;
#endif
};
