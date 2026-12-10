// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"

namespace UE::AIAwarenessInsights
{
	/** Closed polyline approximating a circle: the last point equals the first. */
	TArray<FVector2D> MakeCirclePoints(const FVector2D& Center, double Radius, int32 Segments = 48);

	/**
	 * Splits a polyline into DashCount evenly spaced dashes, each covering DashFraction of its share of the length. The
	 * count does not depend on the line's length, so a dashed line costs the same polylines at any size.
	 */
	void ForEachDash(TConstArrayView<FVector2D> Points, int32 DashCount, double DashFraction, TFunctionRef<void(TArray<FVector2D>&&)> Callback);
}
