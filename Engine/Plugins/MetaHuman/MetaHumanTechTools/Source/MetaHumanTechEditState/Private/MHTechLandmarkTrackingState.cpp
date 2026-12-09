// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MHTechLandmarkTrackingState.h"

#include "Serialization/CustomVersion.h"

namespace
{
	const FGuid LandmarkTrackingVersion(0x51AFB6C2, 0x8C654861, 0xB752E741, 0x5346D931);
	constexpr int32 CompressedCaptureImages = 1;
	FCustomVersionRegistration RegisterLandmarkTrackingVersion(LandmarkTrackingVersion, CompressedCaptureImages, TEXT("MHTechLandmarkTracking"));
}

bool FMHTechTrackingObservation::IsValid() const
{
	// All contours may be hidden while the captured image and editable controller remain valid.
	if (ImageSize.X <= 0 || ImageSize.Y <= 0 || ImageSize.X > 4096 || ImageSize.Y > 4096 || int64(ImageSize.X) * ImageSize.Y != ImagePixels.Num()
		|| ControllerData.IsEmpty() || Camera.Location.ContainsNaN() || Camera.Rotation.ContainsNaN() || CaptureTransform.ContainsNaN()
		|| !FMath::IsFinite(Camera.FOV) || Camera.FOV <= 0 || Camera.FOV >= 180 || !FMath::IsFinite(Camera.AspectRatio) || Camera.AspectRatio <= 0
		|| Camera.OffCenterProjectionOffset.ContainsNaN() || !FMath::IsFinite(Camera.PerspectiveNearClipPlane)
		|| (Camera.ProjectionMode == ECameraProjectionMode::Orthographic
			&& (!FMath::IsFinite(Camera.OrthoWidth) || Camera.OrthoWidth <= 0 || !FMath::IsFinite(Camera.OrthoNearClipPlane)
				|| !FMath::IsFinite(Camera.OrthoFarClipPlane) || Camera.OrthoFarClipPlane <= Camera.OrthoNearClipPlane)))
	{
		return false;
	}
	for (const TMap<FString, FMHTechCurvePoints>* Map : { &Curves, &ControlVertices })
	{
		for (const TPair<FString, FMHTechCurvePoints>& Pair : *Map)
		{
			for (const FVector2D& Point : Pair.Value.Points)
			{
				if (Point.ContainsNaN())
				{
					return false;
				}
			}
		}
	}
	return true;
}

bool FMHTechTrackingObservation::operator==(const FMHTechTrackingObservation& Other) const
{
	return Camera.Location == Other.Camera.Location && Camera.Rotation == Other.Camera.Rotation && Camera.FOV == Other.Camera.FOV
		&& Camera.AspectRatio == Other.Camera.AspectRatio && Camera.ProjectionMode == Other.Camera.ProjectionMode
		&& Camera.OrthoWidth == Other.Camera.OrthoWidth && Camera.OrthoNearClipPlane == Other.Camera.OrthoNearClipPlane
		&& Camera.OrthoFarClipPlane == Other.Camera.OrthoFarClipPlane && Camera.PerspectiveNearClipPlane == Other.Camera.PerspectiveNearClipPlane
		&& Camera.OffCenterProjectionOffset == Other.Camera.OffCenterProjectionOffset && CaptureTransform.Equals(Other.CaptureTransform, 0)
		&& ImageSize == Other.ImageSize && ImagePixels == Other.ImagePixels && Curves.OrderIndependentCompareEqual(Other.Curves)
		&& ControlVertices.OrderIndependentCompareEqual(Other.ControlVertices) && ControllerData == Other.ControllerData;
}

FArchive& operator<<(FArchive& Ar, FMHTechTrackingObservation& Value)
{
	Ar.UsingCustomVersion(LandmarkTrackingVersion);
	// Persist only the camera fields consumed by CalculateProjectionMatrix and the capture view transform.
	// Post process settings and scene resource references do not belong in a tracking observation.
	Ar << Value.Camera.Location << Value.Camera.Rotation << Value.Camera.FOV << Value.Camera.AspectRatio << Value.Camera.ProjectionMode;
	Ar << Value.Camera.OrthoWidth << Value.Camera.OrthoNearClipPlane << Value.Camera.OrthoFarClipPlane << Value.Camera.PerspectiveNearClipPlane;
	Ar << Value.Camera.OffCenterProjectionOffset;
	Ar << Value.CaptureTransform << Value.ImageSize;
	// Keep transaction copies fast and retain support for captures saved before image compression.
	if (Ar.IsPersistent() && !Ar.IsTransacting() && Ar.CustomVer(LandmarkTrackingVersion) >= CompressedCaptureImages)
	{
		int32 PixelCount = Value.ImagePixels.Num();
		Ar << PixelCount;
		if (Ar.IsError() || PixelCount < 0 || PixelCount > 4096 * 4096)
		{
			Ar.SetError();
			return Ar;
		}
		if (Ar.IsLoading())
		{
			Value.ImagePixels.SetNumUninitialized(PixelCount);
		}
		if (PixelCount > 0)
		{
			Ar.SerializeCompressed(Value.ImagePixels.GetData(), int64(PixelCount) * sizeof(FColor), NAME_Zlib);
		}
	}
	else
	{
		Ar << Value.ImagePixels;
	}
	Ar << Value.Curves << Value.ControlVertices << Value.ControllerData;
	return Ar;
}
