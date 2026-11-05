// Copyright Epic Games, Inc. All Rights Reserved.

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
