// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TimePosing/TimePosingTypes.h"

class UTimePosingData;

namespace UE::AIE::TimePosing
{
	class FTimePosingTool;

	/**
	 * View-agnostic paint entry-point. Draws:
	 *  - A gradient between FarLeft and MiddleLeft (left falloff)
	 *  - A solid (brighter) band between MiddleLeft and MiddleRight (full weight)
	 *  - A gradient between MiddleRight and FarRight (right falloff)
	 *  - Four vertical anchor bars at the four anchor times
	 *
	 * @param InCtx        Filled paint context (Geometry, DrawElements, FrameToLocalPixelX, ...).
	 * @param InData       Data model whose four anchor times are read.
	 * @param InOptionalTool If non-null, the dragging anchor is highlighted.
	 *
	 * @return The next available layer id (caller should pass +1 if they need to paint above us).
	 */
	int32 PaintTool(const FTimePosingPaintContext& InCtx, const UTimePosingData& InData, const FTimePosingTool* InOptionalTool);
}
