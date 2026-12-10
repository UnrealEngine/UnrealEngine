// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AIAwarenessInsightsTraceModule.h"
#include "Model/AIAwarenessSelection.h"
#include "Model/AIAwarenessViewFilter.h"
#include "Modules/ModuleInterface.h"
#include "Timing/AIAwarenessTimingViewExtender.h"
#include "ViewModels/AIAwarenessSpatialPlotViewExtender.h"

class FAIAwarenessInsightsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	FAIAwarenessInsightsTraceModule TraceModule;
	FAIAwarenessViewFilter ViewFilter;
	FAIAwarenessSelection Selection;
	FAIAwarenessSpatialPlotViewExtender SpatialPlotViewExtender;
	FAIAwarenessTimingViewExtender TimingViewExtender;
};
