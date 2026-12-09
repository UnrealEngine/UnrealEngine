// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Vector.h"
#include "Math/Quat.h"

#include "RelativeBodyVolumeShape.generated.h"

/** Shape type for bone volumes used by relative-body spatial queries (effectors / tracking volumes). */
UENUM(BlueprintType)
enum class ERelativeBodyVolumeShapeType : uint8
{
	// Sphere using the largest of (X, Y, Z) as its radius.
	Sphere UMETA(DisplayName = "Sphere"),
	
	// Oriented bounding box defined by HalfExtents
	Box UMETA(DisplayName = "Box"),
	
	// Capsule aligned to the local Z axis.
	Capsule UMETA(DisplayName = "Capsule"),

	//Below is not supported by "RelativeBodyPhysicsHelpers"
	// Smooth ellipsoid with semi-axes equal to HalfExtents (X/Y/Z radii)
	Ellipsoid UMETA(DisplayName = "Ellipsoid"),

	// Half-ellipsoid cut by Z+ plane at Z=0 (top-kept)
	HalfEllipsoid UMETA(DisplayName = "Half-Ellipsoid"),
};

// Body volume representation for runtime spatial relationship computations
USTRUCT(BlueprintType)
struct FRelativeBodyVolumeShape
{
	GENERATED_BODY()

	// Shape type this volume represents.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shape")
	ERelativeBodyVolumeShapeType ShapeType = ERelativeBodyVolumeShapeType::Ellipsoid;

	// Offset from bone origin in bone-local space (cm).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shape")
	FVector Offset = FVector::ZeroVector;

	// Rotation of the volume in bone-local space.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shape")
	FQuat Rotation = FQuat::Identity;
	
	// Half-extents in bone-local space (cm). Interpretation depends on the shape type:
	//  - Box: X/Y/Z are half-edge distances from center.
	//  - Ellipsoid / Half Ellipsoid: X/Y/Z are semi-axis radii.
	//  - Capsule: X=Y cap radius, Z = half-length along local Z + X
	//  - Sphere: X=Y=Z (by default always use Z) radius
	// TODO: Could make this more like FKShapeElem (and store different settings per-subtype)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Shape", meta = (ClampMin = "0.1"))
	FVector ScaleSize = FVector::OneVector;
};
