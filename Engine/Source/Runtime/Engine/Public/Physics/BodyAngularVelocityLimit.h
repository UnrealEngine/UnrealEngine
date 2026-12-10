// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/MathFwd.h"

struct FKAggregateGeom;

namespace UE::Physics
{
	/**
	 * Estimates a maximum angular speed at which no point of a body moves more than a fraction of its thinnest
	 * shape in one physics step. Staying under the estimate reduces the chance that a fast spin carries the body
	 * through other geometry between two collision detection passes. The estimate assumes rotation about the
	 * center of the shape bounds; an offset center of mass (COMNudge), other objects and linear motion are not
	 * considered. The thinnest shape is measured in its own axes, so a rotated thin shape keeps its thickness;
	 * convex, level set and skinned shapes are measured by their bounds.
	 *
	 * @param AggGeom        The collision shapes. Only shapes with physics collision are used.
	 * @param Scale3D        The scale of the body that owns the shapes. It is applied to each axis of each shape.
	 * @param Dt             The anticipated physics step duration, in seconds.
	 * @param ExtentFraction The fraction of the thinnest shape size that a point on the geometry may move in one
	 *                       step. Reducing this reduces the estimate. Half is the most a point can move before it
	 *                       is past the far surface of its own shape; 0.4 keeps a margin under that.
	 * @return The maximum angular speed in radians per second. Returns 0 if no estimate can be made: no shapes with
	 *         physics collision, a body that is a single sphere, or a non-positive Dt or ExtentFraction.
	 */
	ENGINE_API float EstimateSafeMaxAngularVelocityInRadians(const FKAggregateGeom& AggGeom, const FVector& Scale3D, float Dt, float ExtentFraction);
}
