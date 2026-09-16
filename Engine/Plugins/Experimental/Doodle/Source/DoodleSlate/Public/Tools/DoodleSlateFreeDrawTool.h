// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "GenericPlatform/ICursor.h"
#include "Math/Vector2D.h"

#define UE_API DOODLESLATE_API

namespace UE::Doodle
{

struct FSlateToolContext;
struct FSlateToolPaintArgs;

/** Lists the type of free draw available */
enum class ESlateFreeDrawToolType : uint8
{
	Freeform,
	Lasso,
};

struct FSlateFreeDrawToolOptions
{
	/** Stroke opacity for lasso and free line */
	float StrokeOpacity = 1.f;
	/** Fill opacity for lassos */
	float FillOpacity = 0.f;
};

/**
 * Tool that constantly gathers points 'freely' to form a primitive.
 * Free line and lasso are primitives that can be made from this tool.
 */
struct FSlateFreeDrawTool
{
	UE_API explicit FSlateFreeDrawTool(ESlateFreeDrawToolType InType, FSlateFreeDrawToolOptions InOptions);
	UE_API void OnStart(const FSlateToolContext& InContext);
	UE_API void OnUpdate(const FSlateToolContext& InContext);
	UE_API void OnCommit(const FSlateToolContext& InContext);
	UE_API void OnEnd(const FSlateToolContext& InContext);
	UE_API int32 OnPaint(const FSlateToolPaintArgs& InArgs) const;
	UE_API EMouseCursor::Type OnCursorQuery() const;

private:
	/** Number of Chaikin corner cutting passes applied to the raw points */
	static constexpr int32 SmoothIterations = 2;

	/** Gets the primitive count of the current free draw tool type */
	int32 GetPrimitiveCount(const FSlateToolContext& InContext) const;

	/** Appends the context's intermediate points and then its point. Returns true if at least one was captured. */
	bool AddContextPoints(const FSlateToolContext& InContext);

	/** Appends a point to the raw points unless it is too close to the previous one. Returns true if it was captured. */
	bool AddRawPoint(const FVector2f& InPoint);

	/** Rebuilds the smoothed points from the raw points. The first points [0, InOldRawPointCount) remain unchanged. */
	void RebuildSmoothedPoints(const FSlateToolContext& InContext, int32 InOldRawPointCount);

	/** Type of the free draw tool */
	ESlateFreeDrawToolType Type = ESlateFreeDrawToolType::Freeform;

	/** Additional draw options */
	FSlateFreeDrawToolOptions Options;

	/** Index to the added primitive */
	int32 Index = INDEX_NONE;

	/** Squared minimum distance (view box space) a new point must be from the last before it is captured. Set on start from the brush size. */
	float MinPointDistSquared = 0.f;

	/** Raw captured points before simplification/smoothing. */
	TArray<FVector2f> RawPoints;

	/**
	 * Points deriving from RawPoints that got smoothed out, one entry per smoothing pass with the last holding the result.
	 * Stored as a class member to avoid per-update allocations.
	 */
	TArray<FVector2f> SmoothedPoints[SmoothIterations];
};

} // UE::Doodle

#undef UE_API
