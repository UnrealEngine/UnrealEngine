// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Quat.h"
#include "SpatialMath/Vector3.h"

struct FVRotation;

// Not exported: shared by VerseSpatialMath and its tests only
namespace VerseSpatialMath
{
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
