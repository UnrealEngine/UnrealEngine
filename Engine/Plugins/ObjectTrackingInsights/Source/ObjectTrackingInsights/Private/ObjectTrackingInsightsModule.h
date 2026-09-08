// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "ObjectTrackingInsightsTraceModule.h"
#include "ViewModels/ObjectTrackingSpatialPlotViewExtender.h"

class FObjectTrackingInsightsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	FObjectTrackingInsightsTraceModule TraceModule;
	FObjectTrackingSpatialPlotViewExtender SpatialPlotViewExtender;
};
