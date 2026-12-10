// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PreviewDeviceScreenGeometry.h"

#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_EDITOR
#include "IDeviceProfileSelectorModule.h"
#endif

bool ParsePreviewDeviceGeometryJson(const FString& JsonPath, FPreviewDeviceScreenGeometry& OutGeometry)
{
	FString FileContents;
	if (!FFileHelper::LoadFileToString(FileContents, *JsonPath))
	{
		return false;
	}

	TSharedPtr<FJsonObject> Root;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(FileContents);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		return false;
	}

	Root->TryGetNumberField(TEXT("resolutionX"), OutGeometry.ResolutionX);
	Root->TryGetNumberField(TEXT("resolutionY"), OutGeometry.ResolutionY);
	Root->TryGetNumberField(TEXT("insetsLeft"), OutGeometry.InsetsLeft);
	Root->TryGetNumberField(TEXT("insetsTop"), OutGeometry.InsetsTop);
	Root->TryGetNumberField(TEXT("insetsRight"), OutGeometry.InsetsRight);
	Root->TryGetNumberField(TEXT("insetsBottom"), OutGeometry.InsetsBottom);

	const TArray<TSharedPtr<FJsonValue>>* CornersArray = nullptr;
	if (Root->TryGetArrayField(TEXT("roundedCorners"), CornersArray))
	{
		for (const TSharedPtr<FJsonValue>& Value : *CornersArray)
		{
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (Value.IsValid() && Value->TryGetObject(Obj) && Obj != nullptr && (*Obj).IsValid())
			{
				FPreviewDeviceScreenGeometry::FRoundedCorner Corner;
				int32 Position = 0;
				(*Obj)->TryGetNumberField(TEXT("position"), Position);
				Corner.Position = static_cast<EPreviewDeviceCornerPosition>(Position);
				(*Obj)->TryGetNumberField(TEXT("radius"), Corner.Radius);
				(*Obj)->TryGetNumberField(TEXT("centerX"), Corner.CenterX);
				(*Obj)->TryGetNumberField(TEXT("centerY"), Corner.CenterY);
				OutGeometry.RoundedCorners.Add(Corner);
			}
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* CutoutsArray = nullptr;
	if (Root->TryGetArrayField(TEXT("cutouts"), CutoutsArray))
	{
		for (const TSharedPtr<FJsonValue>& Value : *CutoutsArray)
		{
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (Value.IsValid() && Value->TryGetObject(Obj) && Obj != nullptr && (*Obj).IsValid())
			{
				FPreviewDeviceScreenGeometry::FCutout Cutout;
				(*Obj)->TryGetNumberField(TEXT("left"), Cutout.Left);
				(*Obj)->TryGetNumberField(TEXT("top"), Cutout.Top);
				(*Obj)->TryGetNumberField(TEXT("right"), Cutout.Right);
				(*Obj)->TryGetNumberField(TEXT("bottom"), Cutout.Bottom);
				OutGeometry.Cutouts.Add(Cutout);
			}
		}
	}

	return true;
}

int32 ComputePreviewDeviceRotationSteps(const FPreviewDeviceScreenGeometry& Geometry, int32 TargetOrientation)
{
	const int32 RecordedOrientation = Geometry.ResolutionY >= Geometry.ResolutionX ? 1 : 0;
	return NormalizePreviewDeviceOrientation(TargetOrientation - RecordedOrientation);
}

FPreviewDeviceScreenPlacement ComputePreviewDeviceScreenPlacement(const FPreviewDeviceScreenGeometry& Geometry, int32 TargetOrientation, float ScreenAspect, FVector2f DeviceOverlayLocalSize)
{
	FPreviewDeviceScreenPlacement Placement;
	Placement.RotationSteps = ComputePreviewDeviceRotationSteps(Geometry, TargetOrientation);
	if (!Geometry.IsSet() || DeviceOverlayLocalSize.X <= 0.0f || DeviceOverlayLocalSize.Y <= 0.0f)
	{
		return Placement;
	}

	Placement.Size = DeviceOverlayLocalSize;
	if (ScreenAspect > 0.0f)
	{
		float RectW = DeviceOverlayLocalSize.X;
		float RectH = RectW / ScreenAspect;
		if (RectH > DeviceOverlayLocalSize.Y)
		{
			RectH = DeviceOverlayLocalSize.Y;
			RectW = RectH * ScreenAspect;
		}
		Placement.Size = FVector2f(RectW, RectH);
		Placement.Origin = (DeviceOverlayLocalSize - Placement.Size) * 0.5f;
	}

	// Odd rotations swap which device axis maps to each screen axis.
	const float GeomW = (float)Geometry.ResolutionX;
	const float GeomH = (float)Geometry.ResolutionY;
	const bool bOddRotation = (Placement.RotationSteps & 1) != 0;
	Placement.ScaleX = Placement.Size.X / (bOddRotation ? GeomH : GeomW);
	Placement.ScaleY = Placement.Size.Y / (bOddRotation ? GeomW : GeomH);
	return Placement;
}

FMargin ComputePreviewDeviceSafeZoneMargin(const FPreviewDeviceScreenGeometry& Geometry, int32 TargetOrientation)
{
	// Slate consumes the custom safe zone as inset = ratio * containerSize / 2, hence the 2x fractions.
	FMargin SafeZone(2.0f * Geometry.InsetsLeft, 2.0f * Geometry.InsetsTop, 2.0f * Geometry.InsetsRight, 2.0f * Geometry.InsetsBottom);

	const int32 RotationSteps = ComputePreviewDeviceRotationSteps(Geometry, TargetOrientation);
	for (int32 Step = 0; Step < RotationSteps; ++Step)
	{
		SafeZone = FMargin(SafeZone.Bottom, SafeZone.Left, SafeZone.Top, SafeZone.Right);
	}
	return SafeZone;
}

FMargin ComputePreviewDeviceOverlayContentMargin(const FPreviewDeviceScreenGeometry& Geometry, int32 TargetOrientation, float ScreenAspect, FVector2f DeviceOverlayLocalSize)
{
	if (!Geometry.IsSet() || DeviceOverlayLocalSize.X <= 0.0f || DeviceOverlayLocalSize.Y <= 0.0f)
	{
		return FMargin(0.0f);
	}

	const FPreviewDeviceScreenPlacement Placement = ComputePreviewDeviceScreenPlacement(Geometry, TargetOrientation, ScreenAspect, DeviceOverlayLocalSize);

	// Each quarter turn advances a corner one slot along the enum's clockwise order.
	float ScreenCornerRadius[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	for (const FPreviewDeviceScreenGeometry::FRoundedCorner& Corner : Geometry.RoundedCorners)
	{
		const int32 ScreenCorner = ((int32)Corner.Position + Placement.RotationSteps) % 4;
		ScreenCornerRadius[ScreenCorner] = FMath::Max(ScreenCornerRadius[ScreenCorner], Corner.Radius);
	}

	const float TopLeft = ScreenCornerRadius[(int32)EPreviewDeviceCornerPosition::TopLeft];
	const float TopRight = ScreenCornerRadius[(int32)EPreviewDeviceCornerPosition::TopRight];
	const float BottomRight = ScreenCornerRadius[(int32)EPreviewDeviceCornerPosition::BottomRight];
	const float BottomLeft = ScreenCornerRadius[(int32)EPreviewDeviceCornerPosition::BottomLeft];

	// A rect cornered on a quarter-circle clears the arc at this fraction of the radius.
	constexpr float ArcClearance = 1.0f - UE_INV_SQRT_2;
	return FMargin(
		Placement.Origin.X + ArcClearance * FMath::Max(TopLeft, BottomLeft) * Placement.ScaleX,
		Placement.Origin.Y + ArcClearance * FMath::Max(TopLeft, TopRight) * Placement.ScaleY,
		(DeviceOverlayLocalSize.X - (Placement.Origin.X + Placement.Size.X)) + ArcClearance * FMath::Max(TopRight, BottomRight) * Placement.ScaleX,
		(DeviceOverlayLocalSize.Y - (Placement.Origin.Y + Placement.Size.Y)) + ArcClearance * FMath::Max(BottomLeft, BottomRight) * Placement.ScaleY);
}

#if WITH_EDITOR
bool ResolvePreviewDeviceScreenGeometry(const FString& JsonPath, IDeviceProfileSelectorModule& DPSelector, const FString& DeviceProfileName, bool bLandscape, FPreviewDeviceScreenGeometry& OutGeometry)
{
	if (!ParsePreviewDeviceGeometryJson(JsonPath, OutGeometry) || !OutGeometry.IsSet())
	{
		return false;
	}
	DPSelector.ApplyPreviewDeviceSafeZoneOverrides(OutGeometry, DeviceProfileName, bLandscape);
	return true;
}
#endif // WITH_EDITOR
