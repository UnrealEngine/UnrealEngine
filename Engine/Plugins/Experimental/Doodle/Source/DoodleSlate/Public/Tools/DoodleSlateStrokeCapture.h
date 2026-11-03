// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Tools/DoodleSlatePressureCurve.h"

#define UE_API DOODLESLATE_API

namespace UE::Doodle
{

struct FSlateToolContext;

/** How a stroke starts. See FSlateStrokeCapture::Start. */
struct FSlateStrokeStartParams
{
	/** Brush size of the stroke, in view box space */
	float BrushSize = 0.f;

	/** Curve the stroke maps pressures through once it gets pressure */
	ESlatePressureCurve PressureCurve = ESlatePressureCurve::None;
};

/** Gathers the points and pressures of a stroke as a tool is dragged */
struct FSlateStrokeCapture
{
	/**
	 * Starts a stroke at the context's point with the given params.
	 * Returns false if the context has no point.
	 */
	UE_API bool Start(const FSlateToolContext& InContext, const FSlateStrokeStartParams& InParams);

	/** Appends the context's intermediate points and then its point. Returns the index of the first point that changed, or INDEX_NONE if none did. */
	UE_API int32 AddContextPoints(const FSlateToolContext& InContext);

	/** Empties the stroke */
	UE_API void Reset();

	/** Returns the stroke scale for the given pressure, or 1 for a stroke without pressure */
	UE_API float GetStrokeScale(float InPressure) const;

	/** Whether the width of the stroke follows its pressures */
	bool HasPressure() const
	{
		return StrokePressureCurve.Get(ESlatePressureCurve::None) != ESlatePressureCurve::None;
	}

	float GetBrushSize() const
	{
		return BrushSize;
	}

	TConstArrayView<FVector2f> GetPoints() const
	{
		return Points;
	}

	/** Pressure at each point, from 0 to 1 */
	TConstArrayView<float> GetPressures() const
	{
		return Pressures;
	}

private:
	/** Appends a point and its pressure. Returns the index of the point that changed, or INDEX_NONE if none did. */
	int32 AddPoint(const FVector2f& InPoint, float InPressure);

	/** Curve the stroke uses once it gets pressure */
	ESlatePressureCurve PressureCurve = ESlatePressureCurve::None;

	/** Curve of the stroke, unset until it gets pressure */
	TOptional<ESlatePressureCurve> StrokePressureCurve;

	/** Brush size of the stroke, in view box space */
	float BrushSize = 0.f;

	/** Points of the stroke, in view box space */
	TArray<FVector2f> Points;

	/** Pressure of each point */
	TArray<float> Pressures;
};

} // UE::Doodle

#undef UE_API
