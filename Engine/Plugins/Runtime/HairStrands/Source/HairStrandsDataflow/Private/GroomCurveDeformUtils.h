// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Vector.h"

namespace UE::Groom::Private
{
	/** The curve point offsets store one past the last point of each curve, so a curve starts where the previous one ended. */
	int32 GetCurveFirstPoint(TArrayView<const int32> CurvePointOffsets, const int32 CurveIndex);

	/** Normalized root to tip coordinate, 0 at the root and 1 at the tip. A single point curve is all root, so it stays at 0. */
	float GetPointCurveCoord(const int32 PointIndex, const int32 FirstPoint, const int32 PointEnd);

	/** Walk root to tip pulling each point back onto its rest distance from the previous one, which bends the curve without changing its length. */
	void RestoreCurveSegmentLengths(TArrayView<const FVector3f> RestPositions, const int32 FirstPoint, const int32 PointEnd, TArrayView<FVector3f> InOutPositions);
}
