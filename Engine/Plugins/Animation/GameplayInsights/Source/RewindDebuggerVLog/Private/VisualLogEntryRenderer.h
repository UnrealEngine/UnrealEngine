// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Templates/FunctionFwd.h"
#include "HAL/Platform.h"

class FName;
class UCanvas;
class UFont;
class UWorld;
namespace ELogVerbosity
{
enum Type : uint8;
}

class FVisualLogEntryRenderer
{
public:
	/**
	 * Render every shape and log line carried by Entry to Canvas.
	 *
	 * @param MatchCategoryFilters    Per-category gate combining the render-on/off bit and the verbosity cap.
	 *                                When the predicate returns false the entry contribution is skipped entirely.
	 * @param ShouldRenderLabel       Per-category gate for the formatted-label (description) text drawn alongside each shape.
	 *                                False suppresses the description; the shape itself still renders.
	 */
	static void RenderLogEntry(UWorld* World, const struct FVisualLogEntry& Entry,
		TFunctionRef<bool(const FName&, ELogVerbosity::Type)> MatchCategoryFilters,
		TFunctionRef<bool(const FName&)> ShouldRenderLabel,
		UCanvas* Canvas, UFont* Font, UFont* MonospaceFont, int32& ScreenTextY);
};
