// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once


#include "LiveLinkLensTypes.h"
#include "LiveLinkOpenTrackIOTypes.h"


/** Conversion helper functions from OpenTrackIO coordinates and units to Unreal */
namespace LiveLinkOpenTrackIOConversions
{
	/** OpenTrackIO coordinate system
	 *
	 * OpenTrackIO is:
	 * o Z-up
	 * o Y-forward
	 * o Right-handed
	 *
	 * Unreal is:
	 * o Z-up
	 * o X-forward
	 * o Left-handed
	 *
	 * To convert translation and scale, swap X and Y, which both updates the forward vector and toggles the handedness.
	 * Translation also needs a factor of 100 because OpenTrackIO units are meters, while Unreal uses centimeters.
	 * To convert rotations, invert the sign of Pan/Yaw. The others can stay the same.
	 * Rotation units are degrees in both OpenTrackIO and Unreal.
	 */

	/** Factor to convert from OpenTrackIO's meters to Unreal's centimeters */
	inline constexpr float MetersToCentimeters = 100.f;


	/** Populate Live Link Lens Frame Data from relevant OpenTrackIO structures */
	inline void ConvertLens(
		FLiveLinkLensFrameData& OutUnrealLensData, 
		const FLiveLinkOpenTrackIOLens* InLensData,
		const FLiveLinkOpenTrackIOStaticCamera* InCamera
	)
	{
		if (InLensData)
		{
			OutUnrealLensData.FocusDistance = InLensData->FocusDistance * MetersToCentimeters;
			OutUnrealLensData.Aperture = InLensData->FStop;
			OutUnrealLensData.FocalLength = InLensData->PinholeFocalLength;  // Both are in mm
		}

		if (InCamera)
		{
			OutUnrealLensData.FilmBackHeight = InCamera->ActiveSensorPhysicalDimensions.Height; // Both are in mm
			OutUnrealLensData.FilmBackWidth = InCamera->ActiveSensorPhysicalDimensions.Width;   // Both are in mm

			if (InLensData)
			{
				// OpenTrackIO DistortionOffset is in mm, Unreal PrincipalPoint is normalized 0..1, centered at 0.5.
				// We scale the input offset in mm by the filmback dimensions that are also in mm.

				OutUnrealLensData.PrincipalPoint.X = 0.5 + InLensData->DistortionOffset.X * OutUnrealLensData.FilmBackWidth;
				OutUnrealLensData.PrincipalPoint.Y = 0.5 + InLensData->DistortionOffset.Y * OutUnrealLensData.FilmBackHeight;
			}
		}
	}

	/** From OpenTrackIO to Unreal Translation: Swap X <-> Y and convert meters to cm */
	FVector ConvertTranslation(const FLiveLinkOpenTrackIO_XYZ& InXYZ)
	{
		return FVector(InXYZ.Y, InXYZ.X, InXYZ.Z) * MetersToCentimeters;
	}

	/** From OpenTrackIO to Unreal Scale: Swap X <-> Y (unitless) */
	FVector ConvertScale(const FLiveLinkOpenTrackIO_XYZ& InXYZ)
	{
		return FVector(InXYZ.Y, InXYZ.X, InXYZ.Z);
	}

	/** From OpenTrackIO to Unreal Translation: Invert sign of Yaw */
	FRotator ConvertRotation(const FLiveLinkOpenTrackIO_Rotator& InRotator)
	{
		return FRotator(InRotator.Tilt, -InRotator.Pan, InRotator.Roll);
	}

	/** From OpenTrackIO to Unreal FTransform */
	FTransform ConvertTransform(const FLiveLinkOpenTrackIOTransform& InTransform)
	{
		return FTransform(
			ConvertRotation(InTransform.Rotation),
			ConvertTranslation(InTransform.Translation),
			ConvertScale(InTransform.Scale)
		);
	}
}

