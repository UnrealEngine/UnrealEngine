// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WidgetBlueprintAnalysisExtensions.h"

namespace UE::WidgetAnalysis::MVVM
{
	/** Registers what MVVM views add to the analysis: binding writes, bound properties, connections and the ViewModel reverse search. */
	[[nodiscard]] FAnalysisExtensionHandle RegisterExtension();
}
