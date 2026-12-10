// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/** CreateFromFTransform, keeping Previous's authored Euler while it still produces the new rotation. Same as CreateFromFTransform without editor-only data. */
	VERSESPATIALMATH_API FVTransform CreateFromFTransformKeepingAuthoredEuler(const FTransform& Transform, const FVTransform& Previous);

	/**
	 * CreateFromFTransformKeepingAuthoredEuler, but when Previous's Euler no longer produces the new rotation, stores the equivalent Euler closest to the one
	 * Previous displayed, so winding accumulates across edits from any writer. Leaves an unchanged rotation without authored Euler as it was.
	 * Runs a closest-equivalent search on every rotation change, so use it for editor authoring data only.
	 */
	VERSESPATIALMATH_API FVTransform CreateFromFTransformAligningAuthoredEuler(const FTransform& Transform, const FVTransform& Previous);
}
