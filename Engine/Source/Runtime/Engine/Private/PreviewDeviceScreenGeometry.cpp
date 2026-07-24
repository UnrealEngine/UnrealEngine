// Copyright Epic Games, Inc. All Rights Reserved.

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

FMargin ComputePreviewDeviceSafeZoneMargin(const FPreviewDeviceScreenGeometry& Geometry, int32 TargetOrientation)
{
	// Slate consumes the custom safe zone as inset = ratio * containerSize / 2, hence the 2x fractions.
	FMargin SafeZone(2.0f * Geometry.InsetsLeft, 2.0f * Geometry.InsetsTop, 2.0f * Geometry.InsetsRight, 2.0f * Geometry.InsetsBottom);

	const int32 RecordedOrientation = Geometry.ResolutionY >= Geometry.ResolutionX ? 1 : 0;
	const int32 RotationSteps = ((TargetOrientation - RecordedOrientation) % 4 + 4) % 4;
	for (int32 Step = 0; Step < RotationSteps; ++Step)
	{
		SafeZone = FMargin(SafeZone.Bottom, SafeZone.Left, SafeZone.Top, SafeZone.Right);
	}
	return SafeZone;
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
