// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"

#include "DNA3CoordinateSystem.generated.h"

// The direction a coordinate axis points in.
UENUM(BlueprintType)
enum class EDNA3AxisDirection : uint8
{
	Left,
	Right,
	Up,
	Down,
	Front,
	Back,
};

UENUM(BlueprintType)
enum class EDNA3RotationDirection : uint8
{
	Positive,
	Negative,
};

UENUM(BlueprintType)
enum class EDNA3FaceWinding : uint8
{
	CounterClockwise,
	Clockwise,
};

// tdm::rot_seq's values.
UENUM(BlueprintType)
enum class EDNA3RotationSequence : uint8
{
	XYZ,
	XZY,
	YXZ,
	YZX,
	ZXY,
	ZYX,
};

// A coordinate system an image is stored in. Default-constructed it is the engine's own, the one the RigLogic
// plugin's default FDNAConfig names.
USTRUCT(BlueprintType)
struct FDNA3CoordinateSystem
{
	GENERATED_BODY()

	// RotationSequence takes no part: it is no request.
	bool operator==(const FDNA3CoordinateSystem& Other) const
	{
		return XAxis == Other.XAxis && YAxis == Other.YAxis && ZAxis == Other.ZAxis &&
			XRotation == Other.XRotation && YRotation == Other.YRotation && ZRotation == Other.ZRotation && FaceWinding == Other.FaceWinding;
	}

	// The direction the X axis points in.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Coordinate System")
	EDNA3AxisDirection XAxis = EDNA3AxisDirection::Left;

	// The direction the Y axis points in.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Coordinate System")
	EDNA3AxisDirection YAxis = EDNA3AxisDirection::Front;

	// The direction the Z axis points in.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Coordinate System")
	EDNA3AxisDirection ZAxis = EDNA3AxisDirection::Up;

	// The direction a positive rotation about X turns in.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Coordinate System")
	EDNA3RotationDirection XRotation = EDNA3RotationDirection::Negative;

	// The direction a positive rotation about Y turns in.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Coordinate System")
	EDNA3RotationDirection YRotation = EDNA3RotationDirection::Negative;

	// The direction a positive rotation about Z turns in.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Coordinate System")
	EDNA3RotationDirection ZRotation = EDNA3RotationDirection::Positive;

	// Written by the import from the stored image's descriptor; never read as a request.
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Coordinate System")
	EDNA3RotationSequence RotationSequence = EDNA3RotationSequence::XYZ;

	// The winding of the mesh faces.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Coordinate System")
	EDNA3FaceWinding FaceWinding = EDNA3FaceWinding::Clockwise;
};
