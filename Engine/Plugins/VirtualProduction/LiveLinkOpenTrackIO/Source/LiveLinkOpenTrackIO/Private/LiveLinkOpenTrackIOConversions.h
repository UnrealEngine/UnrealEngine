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
	inline void ToUnrealLens(
		FLiveLinkLensFrameData& OutUnrealLensData, 
		const FLiveLinkOpenTrackIOLens* InLensData,
		const FLiveLinkOpenTrackIOStaticCamera* InCamera
	)
	{
		// FIZ
		if (InLensData)
		{
			if (InLensData->FocusDistance.IsSet())
			{
				OutUnrealLensData.FocusDistance = InLensData->FocusDistance.GetValue() * MetersToCentimeters;
			}

			if (InLensData->FStop.IsSet())
			{
				OutUnrealLensData.Aperture = InLensData->FStop.GetValue();
			}

			if (InLensData->PinholeFocalLength.IsSet())
			{
				OutUnrealLensData.FocalLength = InLensData->PinholeFocalLength.GetValue();  // Both are in mm
			}
		}

		// Filmback
		if (InCamera)
		{
			if (InCamera->ActiveSensorPhysicalDimensions.Height.IsSet())
			{
				OutUnrealLensData.FilmBackHeight = InCamera->ActiveSensorPhysicalDimensions.Height.GetValue(); // Both are in mm
			}

			if (InCamera->ActiveSensorPhysicalDimensions.Width.IsSet())
			{
				OutUnrealLensData.FilmBackWidth = InCamera->ActiveSensorPhysicalDimensions.Width.GetValue();   // Both are in mm
			}
		}

		// Lens Distortion
		//
		// Only valid if the normalizing parameters are present (OpenTrackIO filmback and focal length, both in mm).
		if (InCamera && InLensData 
			&& InCamera->ActiveSensorPhysicalDimensions.Height.IsSet()
			&& InCamera->ActiveSensorPhysicalDimensions.Width.IsSet()
			&& InLensData->PinholeFocalLength.IsSet()
			)
		{
			const float Width_mm = InCamera->ActiveSensorPhysicalDimensions.Width.GetValue();
			const float Height_mm = InCamera->ActiveSensorPhysicalDimensions.Height.GetValue();
			const float F_mm = InLensData->PinholeFocalLength.GetValue();

			if ((Width_mm > KINDA_SMALL_NUMBER) && (Height_mm > KINDA_SMALL_NUMBER))  // Avoid division by zero.
			{
				// Cx Cy
				{
					// OpenTrackIO DistortionOffset is in mm, Unreal PrincipalPoint is normalized 0..1, centered at 0.5.
					// We normalize DistortionOffset in mm by the filmback dimensions that are also in mm.

					OutUnrealLensData.PrincipalPoint.X = 0.5 + InLensData->DistortionOffset.X / Width_mm;
					OutUnrealLensData.PrincipalPoint.Y = 0.5 + InLensData->DistortionOffset.Y / Height_mm;
				}

				// FxFy
				{
					// OpenTrackIO specifies a singular focal length F. We normalize by the filmback dimensions to get
					// focal length in UV units. That is, if they multiply by 3d coordinates normalized by depth,
					// we get normalized screen coordiantes in the range [0,1].
					OutUnrealLensData.FxFy.X = F_mm / Width_mm;
					OutUnrealLensData.FxFy.Y = F_mm / Height_mm;
				}

				// Distortion parameters
				{
					// Note: The model name was already captured in the Live Link Static Data.
					for (const FLiveLinkOpenTrackIOLens_DistortionCoeff& Distortion : InLensData->Distortion)
					{
						if (Distortion.Model == UE::OpenTrackIO::BrownConradyUD)
						{
							// OpenCV calibration outputs an Undistorted to Distorted equation, and Unreal does the same.
							// 
							// OpenTrackIO sends l1, l2, l3, l4, l5, l6, q1, q2.
							//
							// Unreal uses 5 OpenCV parameters (see SphericalLensModel.h)
							// k1, k2, k3, p1, p2
							//
							// The conversions are: (see https://www.opentrackio.org/res/OpenCV_to_OpenTrackIO.pdf)
							// 
							// k1 = l1 * F^2
							// k2 = l3 * F^4
							// k3 = l5 * F^6
							// 
							// p1 = q1 * F^2
							// p2 = q2 * F^2

							if (Distortion.Radial.Num() == 6 && Distortion.Tangential.Num() == 2)
							{
								const float F_mm2 = F_mm  * F_mm;
								const float F_mm4 = F_mm2 * F_mm2;
								const float F_mm6 = F_mm2 * F_mm4;

								OutUnrealLensData.DistortionParameters.SetNumUninitialized(5);

								OutUnrealLensData.DistortionParameters[0] = Distortion.Radial[0] * F_mm2;
								OutUnrealLensData.DistortionParameters[1] = Distortion.Radial[2] * F_mm4;
								OutUnrealLensData.DistortionParameters[2] = Distortion.Radial[4] * F_mm6;

								OutUnrealLensData.DistortionParameters[3] = Distortion.Tangential[0] * F_mm2;
								OutUnrealLensData.DistortionParameters[4] = Distortion.Tangential[1] * F_mm2;
							}
						}
						else
						{
							// Copy all parameters, we do not know what they are.
							OutUnrealLensData.DistortionParameters.Append(Distortion.Radial.GetData(), Distortion.Radial.Num());
							OutUnrealLensData.DistortionParameters.Append(Distortion.Tangential.GetData(), Distortion.Tangential.Num());
							OutUnrealLensData.DistortionParameters = Distortion.Custom;
						}

						// For now we will pick the first available model, allowing custom distortion shaders
						// to be used beyond spherical.
						break;
					}
				}
			}
		}
	}

	/** From OpenTrackIO to Unreal Translation: Swap X <-> Y and convert meters to cm */
	FVector ToUnrealTranslation(const FLiveLinkOpenTrackIO_XYZ& InXYZ)
	{
		return FVector(InXYZ.Y, InXYZ.X, InXYZ.Z) * MetersToCentimeters;
	}

	/** From OpenTrackIO to Unreal Scale: Swap X <-> Y (unitless) */
	FVector ToUnrealScale(const FLiveLinkOpenTrackIO_XYZ& InXYZ)
	{
		return FVector(InXYZ.Y, InXYZ.X, InXYZ.Z);
	}

	/** From OpenTrackIO to Unreal Translation: Invert sign of Yaw */
	FRotator ToUnrealRotation(const FLiveLinkOpenTrackIO_Rotator& InRotator)
	{
		return FRotator(InRotator.Tilt, -InRotator.Pan, InRotator.Roll);
	}

	/** From OpenTrackIO to Unreal FTransform */
	FTransform ToUnrealTransform(const FLiveLinkOpenTrackIOTransform& InTransform)
	{
		return FTransform(
			ToUnrealRotation(InTransform.Rotation),
			ToUnrealTranslation(InTransform.Translation),
			ToUnrealScale(InTransform.Scale)
		);
	}
}

