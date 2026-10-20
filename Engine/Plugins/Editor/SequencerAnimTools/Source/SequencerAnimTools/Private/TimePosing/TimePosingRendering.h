// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TimePosing/TimePosingTypes.h"

class UTimePosingData;

namespace UE::AIE::TimePosing
{
	class FTimePosingTool;

	/** Paint context for a host: geometry, draw list, layer, draw effects, frame-to-pixel mapping and the settings colors. */
	FTimePosingPaintContext MakePaintContext(
		const FGeometry& InGeometry,
		FSlateWindowElementList& OutDrawElements,
		int32 InLayerId,
		ESlateDrawEffect InDrawEffects,
		TFunction<double(FFrameNumber)> InFrameToLocalPixelX);

	/**
	 * View-agnostic band paint, at InCtx.LayerId: the two falloff gradients (FarLeft-MiddleLeft and
	 * MiddleRight-FarRight), following the falloff curve exactly, and the solid full-weight band
	 * between the middles. Opacity comes from the TimePosing.BandOpacity CVar.
	 */
	void PaintBand(const FTimePosingPaintContext& InCtx, const UTimePosingData& InData);

	/** View-agnostic anchor paint, at InCtx.LayerId: four vertical bars; the dragged one is highlighted when InOptionalTool is set. */
	void PaintAnchors(const FTimePosingPaintContext& InCtx, const UTimePosingData& InData, const FTimePosingTool* InOptionalTool);
}
