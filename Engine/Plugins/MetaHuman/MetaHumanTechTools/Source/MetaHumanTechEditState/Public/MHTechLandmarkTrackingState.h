// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "Camera/CameraTypes.h"
#include "MHTechTrackingTargetKey.h"
#include "MHTechLandmarkTrackingState.generated.h"

USTRUCT()
struct FMHTechCurvePoints
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FVector2D> Points;

	bool operator==(const FMHTechCurvePoints& Other) const
	{
		return Points == Other.Points;
	}

	friend FArchive& operator<<(FArchive& Ar, FMHTechCurvePoints& Value)
	{
		return Ar << Value.Points;
	}
};

/** Camera is in capture-world space. CaptureTransform records the target placement when the image was captured. */
USTRUCT()
struct FMHTechTrackingObservation
{
	GENERATED_BODY()

	UPROPERTY()
	FMinimalViewInfo Camera;

	UPROPERTY()
	FTransform CaptureTransform = FTransform::Identity;

	UPROPERTY()
	FIntPoint ImageSize = FIntPoint::ZeroValue;

	UPROPERTY()
	TArray<FColor> ImagePixels;

	UPROPERTY()
	TMap<FString, FMHTechCurvePoints> Curves;

	UPROPERTY()
	TMap<FString, FMHTechCurvePoints> ControlVertices;

	/** Exact contour controller data, including endpoints, visibility and reduced topology; editor-derived caches excluded. */
	UPROPERTY()
	TArray<uint8> ControllerData;

	METAHUMANTECHEDITSTATE_API bool IsValid() const;
	METAHUMANTECHEDITSTATE_API bool operator==(const FMHTechTrackingObservation& Other) const;
	friend METAHUMANTECHEDITSTATE_API FArchive& operator<<(FArchive& Ar, FMHTechTrackingObservation& Value);
};

USTRUCT()
struct FMHTechLandmarkTrackingState
{
	GENERATED_BODY()

	UPROPERTY()
	TMap<FMHTechTrackingTargetKey, FMHTechTrackingObservation> PerTarget;

	bool Serialize(FArchive& Ar)
	{
		Ar << PerTarget;
		return true;
	}

	bool Identical(const FMHTechLandmarkTrackingState* Other, uint32) const
	{
		return Other && *this == *Other;
	}

	bool operator==(const FMHTechLandmarkTrackingState& Other) const
	{
		return PerTarget.OrderIndependentCompareEqual(Other.PerTarget);
	}

	friend FArchive& operator<<(FArchive& Ar, FMHTechLandmarkTrackingState& Value)
	{
		return Ar << Value.PerTarget;
	}
};

template<>
struct TStructOpsTypeTraits<FMHTechLandmarkTrackingState> : TStructOpsTypeTraitsBase2<FMHTechLandmarkTrackingState>
{
	enum
	{
		WithSerializer = true,
		WithIdentical = true
	};
};

/** Solver input: pixel-space contours, the exact capture camera and target-local to capture-world transform. */
struct FMHTechLandmarkConstraints
{
	FMHTechTrackingTargetKey Target;
	FMinimalViewInfo Camera;
	FTransform CaptureTransform = FTransform::Identity;
	FIntPoint ImageSize = FIntPoint::ZeroValue;
	TMap<FString, FMHTechCurvePoints> Curves;
};
