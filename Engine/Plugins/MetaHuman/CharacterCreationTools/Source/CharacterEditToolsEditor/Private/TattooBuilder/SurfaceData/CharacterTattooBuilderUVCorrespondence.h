// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "Math/Vector2D.h"
#include "TattooBuilder/SurfaceData/CharacterTattooBuilderSurfaceDataBuilder.h"

/** UV transfer data for bodies whose triangulation differs from the reference mesh. */
namespace UE::CharacterEditToolsEditor::Tattoo
{
	/** What the correspondence found, for the build report and the parity tests. */
	struct FTransferLayoutReport
	{
		int32 TransferTriangles = 0;
		double MaxCoverageAreaError = 0.0;
		int32 ReferenceSourceOverlapCount = 0;
		int32 BodySourceOverlapCount = 0;
		/** rendered_corners. */
		double MaxRenderPositionError = 0.0;
		double MaxRenderUVError = 0.0;
	};

	/** uv_correspondence.rendered_corners: per source triangle, its render triangle's UV0 in source corner order (pos .002 cm, UV .001, one-to-one). */
	bool RenderedCorners(TConstArrayView<FCharacterTattooBuilderSurfaceDataBuilder::FTriangle> InSource, TConstArrayView<FCharacterTattooBuilderSurfaceDataBuilder::FTriangle> InRendered,
		TArray<FVector2d>& OutPacked, FTransferLayoutReport& InOutReport, FText& OutError);

	/**
	 * uv_correspondence.transfer_layout: overlays the reference DiffuseUV triangulation on the body's DiffuseUV triangulation
	 * (128-cell grid, ClipConvex), fans each intersection polygon (area >= 1e-14), and emits per corner
	 * SourceUV = MapBarycentric(p, refDiffuse, refTattoo) and TargetUV = MapBarycentric(p, bodyDiffuse, bodyRendered).
	 * Validates: equal counts, unit-atlas UVs, no degenerate triangle (< 1e-14), equal vertex sets (round 1e-6), coverage both ways
	 * within max(1e-11, area * 1e-6) including existing positive-area overlaps (_coverage). Doubles throughout.
	 */
	bool TransferLayout(TConstArrayView<FVector2d> InDiffuse, TConstArrayView<FVector2d> InTattoo, TConstArrayView<FVector2d> InBodyDiffuse,
		TConstArrayView<FVector2d> InBodyRendered, TArray<FVector2d>& OutSource, TArray<FVector2d>& OutTarget, FTransferLayoutReport& InOutReport, FText& OutError);
}
