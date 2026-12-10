// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "WidgetBlueprintAnalysisExtensions.h"

namespace UE::WidgetAnalysis::MVVM
{
	/** Registers what MVVM views add to the analysis: binding writes, bound properties, connections and the ViewModel reverse search. */
	[[nodiscard]] FAnalysisExtensionHandle RegisterExtension();
}
