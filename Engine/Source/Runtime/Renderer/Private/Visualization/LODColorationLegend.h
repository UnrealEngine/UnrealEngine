// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ScreenPass.h"

enum class EDebugViewLODSource : uint8;

/** Draws the legend of the LOD coloration debug view mode with this LOD source over the output. */
void AddLODColorationLegendPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassRenderTarget& Output, EDebugViewLODSource LODSource);
