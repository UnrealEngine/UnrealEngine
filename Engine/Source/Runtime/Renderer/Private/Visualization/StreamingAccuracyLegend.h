// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DebugViewModeHelpers.h"
#include "ScreenPass.h"

/** Draws the legend of a streaming accuracy debug view mode over the output. */
void AddStreamingAccuracyLegendPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassRenderTarget& Output, EDebugViewShaderMode DebugViewShaderMode);
