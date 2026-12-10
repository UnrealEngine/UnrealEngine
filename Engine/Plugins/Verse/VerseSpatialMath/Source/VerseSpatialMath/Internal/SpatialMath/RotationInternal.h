// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Quat.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Vector3.h"

// Not exported: shared by VerseSpatialMath and its tests only
namespace VerseSpatialMath
{
	FORCEINLINE FVRotation MakeRotationRadians(const FVVector3& Axis, double AngleRadians)
	{
		const FVector3d UnNormalizedAxis = ToDVector(Axis);
		const double SquareSum = UnNormalizedAxis.SquaredLength();
		const double Scale = FMath::InvSqrt(SquareSum);
		const FVector3d NormalizedAxis(UnNormalizedAxis.X * Scale, UnNormalizedAxis.Y * Scale, UnNormalizedAxis.Z * Scale);

		// FQuat is left-handed, so negate AngleRadians to convert from Verse's right-handed convention.
		return FVRotation{ FQuat4d(NormalizedAxis, -AngleRadians) };
	}

	FORCEINLINE FVRotation MakeRotationFromYawPitchRollDegrees(double YawAngle, double PitchAngle, double RollAngle)
	{
		return FVRotation{ FQuat4d(FRotator(PitchAngle, YawAngle, RollAngle)) };
	}

	FORCEINLINE FVRotation MakeRotationFromEulerRadians(double LeftAxisAngle, double UpAxisAngle, double ForwardAxisAngle)
	{
		return FVRotation{ FQuat4d::MakeFromLUFEuler({ LeftAxisAngle, UpAxisAngle, ForwardAxisAngle }) };
	}

	FORCEINLINE FVRotation IdentityRotation()
	{
		return FVRotation{ FQuat4d::Identity };
	}

	FORCEINLINE double RotationDistance(const FVRotation& Rotation1, const FVRotation& Rotation2)
	{
		return 1.0 - FMath::Abs(Rotation1.Quaternion | Rotation2.Quaternion);
	}

	FORCEINLINE FVRotation MakeShortestRotationBetween(const FVRotation& InitialRotation, const FVRotation& FinalRotation)
	{
		FQuat4d ModifiedFinalRotation = FinalRotation.Quaternion;
		ModifiedFinalRotation.EnforceShortestArcWith(InitialRotation.Quaternion);

		FQuat4d Shortest = InitialRotation.Quaternion.Inverse() * ModifiedFinalRotation;
		Shortest.Normalize();
		return FVRotation{ Shortest };
	}

	FORCEINLINE double AngularDistanceRadians(const FVRotation& Rotation1, const FVRotation& Rotation2)
	{
		return MakeShortestRotationBetween(Rotation1, Rotation2).Quaternion.GetAngle();
	}

	FORCEINLINE FVRotation MultiplyRotation(const FVRotation& PreRotation, const FVRotation& PostRotation)
	{
		// FQuat multiplication A * B applies B then A; Verse applies PreRotation then PostRotation on row vectors.
		FQuat4d Product = PostRotation.Quaternion * PreRotation.Quaternion;
		Product.Normalize();
		return FVRotation{ Product };
	}

	FORCEINLINE FVVector3 GetRotationAxis(const FVRotation& Rotation)
	{
		// Flip the axis to convert from left-handed FQuat to right-handed Verse with a non-negative angle.
		return FromDVector(Rotation.Quaternion.GetRotationAxis() * (Rotation.Quaternion.GetAngle() >= 0.0 ? -1.0 : 1.0));
	}

	FORCEINLINE double GetRotationAngleRadians(const FVRotation& Rotation)
	{
		return FMath::Abs(Rotation.Quaternion.GetAngle());
	}

	FORCEINLINE FVRotation MakeShortestRotationBetween(const FVVector3& InitialVector, const FVVector3& FinalVector)
	{
		FQuat4d Shortest = FQuat4d::FindBetween(ToDVector(InitialVector), ToDVector(FinalVector));
		Shortest.Normalize();
		return FVRotation{ Shortest };
	}

	FORCEINLINE FVRotation SlerpRotation(const FVRotation& InitialRotation, const FVRotation& FinalRotation, double Ratio)
	{
		return FVRotation{ FQuat4d::Slerp(InitialRotation.Quaternion, FinalRotation.Quaternion, Ratio) };
	}

	FORCEINLINE FVVector3 RotateVector(const FVVector3& Vector, const FVRotation& Rotation)
	{
		return FromDVector(Rotation.Quaternion.RotateVector(ToDVector(Vector)));
	}

	FORCEINLINE FVRotation InvertRotation(const FVRotation& Rotation)
	{
		return FVRotation{ Rotation.Quaternion.Inverse() };
	}

	FQuat MakeQuatFromLUFEulerDegrees(const FVVector3& EulerDegrees);

	/**
	 * The LUF Euler triple that produces Quat and is closest to ReferenceDegrees.
	 * Considers both (L, U, F) and (L + 180, 180 - U, F + 180) and every 360 degree winding of each axis. At gimbal lock it holds the reference's Forward
	 * and puts the change in Left, rather than the closest Left/Forward split, so a typed Forward never drifts.
	 * Only candidates that reproduce Quat compete. Returns ToStableLUFEulerDegrees(Quat) when none do, such as for a huge reference, and that fallback can miss Quat near Up = +/-90.
	 */
	FVVector3 FindClosestEquivalentLUFEulerDegrees(const FQuat& Quat, const FVVector3& ReferenceDegrees);

	/** True when EulerDegrees produce Quat or its negation, within 1e-9 per component. False for non-finite input or a degenerate Quat. */
	bool DoesLUFEulerMatchQuat(const FVVector3& EulerDegrees, const FQuat& Quat);

#if WITH_EDITORONLY_DATA
	/** True when AuthoredEulerDegrees is set and produces Quaternion. */
	bool HasValidAuthoredEuler(const FVRotation& Rotation);

	/** Resets AuthoredEulerDegrees unless it produces Quaternion. */
	void ClearAuthoredEulerIfStale(FVRotation& Rotation);
#endif // WITH_EDITORONLY_DATA
}
