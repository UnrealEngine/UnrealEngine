// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectTrackingInsightsModule.h"

#include "Features/IModularFeatures.h"
#include "Insights/SpatialProfiler/ISpatialPlotViewExtender.h"
#include "Modules/ModuleManager.h"
#include "ObjectTrackingInsightsLog.h"
#include "TraceServices/ModuleService.h"

DEFINE_LOG_CATEGORY(LogObjectTrackingInsights);

void FObjectTrackingInsightsModule::StartupModule()
{
	IModularFeatures::Get().RegisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);
	IModularFeatures::Get().RegisterModularFeature(UE::Insights::SpatialProfiler::SpatialPlotViewExtenderFeatureName, &SpatialPlotViewExtender);
}

void FObjectTrackingInsightsModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(UE::Insights::SpatialProfiler::SpatialPlotViewExtenderFeatureName, &SpatialPlotViewExtender);
	IModularFeatures::Get().UnregisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);
}

IMPLEMENT_MODULE(FObjectTrackingInsightsModule, ObjectTrackingInsights);
