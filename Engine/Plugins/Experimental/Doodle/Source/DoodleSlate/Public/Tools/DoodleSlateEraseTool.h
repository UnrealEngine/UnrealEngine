// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "GenericPlatform/ICursor.h"
#include "HAL/Platform.h"
#include "Misc/Guid.h"
#include "Tools/DoodleSlateStrokeCapture.h"

#define UE_API DOODLESLATE_API

namespace UE::Doodle
{

struct FSlateToolContext;
struct FSlateToolPaintArgs;

struct FSlateEraseToolOptions
{
	/** Width of the eraser at full pressure, in view box space */
	float Size = 0.f;
};

/** Tool that erases the area it is dragged along from the primitives under it. The erased area moves with each primitive. */
struct FSlateEraseTool
{
	UE_API explicit FSlateEraseTool(FSlateEraseToolOptions InOptions);
	UE_API void OnStart(const FSlateToolContext& InContext);
	UE_API void OnUpdate(const FSlateToolContext& InContext);
	UE_API void OnCommit(const FSlateToolContext& InContext);
	UE_API void OnEnd(const FSlateToolContext& InContext);
	UE_API int32 OnPaint(const FSlateToolPaintArgs& InArgs) const;
	UE_API EMouseCursor::Type OnCursorQuery() const;

private:
	/** Appends the context's intermediate points and then its point to the path, and shows the path */
	void AddContextPoints(const FSlateToolContext& InContext);

	/** Shows the path at the eraser's width at each point */
	void UpdatePreview(const FSlateToolContext& InContext);

	/** Returns the ids of the primitives under each segment of the path. The segment at an index ends at the point at that index, so the first is the first point on its own. */
	TArray<TArray<FGuid>> HitTestSegments(const FSlateToolContext& InContext) const;

	/** Erases the path from the primitives it was over */
	void Erase(const FSlateToolContext& InContext);

	FSlateEraseToolOptions Options;

	/** Id of the eraser being dragged, or invalid when not erasing */
	FGuid EraserId;

	/** Path the eraser is dragged along and the pressure at each of its points */
	FSlateStrokeCapture Stroke;

	/** Width of the border of the shown path, in view box space */
	float PreviewBorderWidth = 0.f;

	/** Width of the eraser at the last point of the path, under the cursor */
	float TipWidth = 0.f;

	/** Index of the free line in the preview scene that shows the border of the path, under the one that fills it, or INDEX_NONE */
	int32 PreviewBorderIndex = INDEX_NONE;

	/** Index of the free line in the preview scene that fills the path, or INDEX_NONE */
	int32 PreviewFillIndex = INDEX_NONE;
};

} // UE::Doodle

#undef UE_API
