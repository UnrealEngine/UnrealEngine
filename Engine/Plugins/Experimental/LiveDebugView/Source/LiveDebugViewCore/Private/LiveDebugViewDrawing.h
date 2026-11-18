// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "LiveDebugViewResult.h"

class FDebugRenderSceneProxy;
class UCanvas;

namespace UE::LiveDebugView
{

/** Adds world shapes to a debug scene proxy, which also draws in Test builds. Skips text shapes (see DrawResultsOnCanvas). */
void AddShapesToSceneProxy(TConstArrayView<FShape> Shapes, FDebugRenderSceneProxy& SceneProxy);

/** Draws the results' text labels and tables on a debug canvas, stacking tables per screen anchor. Skips nulls. */
void DrawResultsOnCanvas(UCanvas& Canvas, TConstArrayView<const FViewResult*> Results);

} // namespace UE::LiveDebugView
