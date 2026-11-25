// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAwarenessInsightsModule.h"

#include "AIAwarenessInsightsLog.h"
#include "Features/IModularFeatures.h"
#include "InsightsCore/Timing/ViewModels/ITimingViewExtender.h"
#include "Insights/SpatialProfiler/ISpatialPlotViewExtender.h"
#include "Modules/ModuleManager.h"
#include "TraceServices/ModuleService.h"

DEFINE_LOG_CATEGORY(LogAIAwarenessInsights);

void FAIAwarenessInsightsModule::StartupModule()
{
	SpatialPlotViewExtender.SetTimingViewExtender(&TimingViewExtender);
	SpatialPlotViewExtender.SetViewFilter(&ViewFilter);
	SpatialPlotViewExtender.SetSelection(&Selection);
	TimingViewExtender.SetViewFilter(&ViewFilter);
	IModularFeatures::Get().RegisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);
	IModularFeatures::Get().RegisterModularFeature(UE::Insights::SpatialProfiler::SpatialPlotViewExtenderFeatureName, &SpatialPlotViewExtender);
	IModularFeatures::Get().RegisterModularFeature(UE::Insights::Timing::TimingViewExtenderFeatureName, &TimingViewExtender);
}

void FAIAwarenessInsightsModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(UE::Insights::Timing::TimingViewExtenderFeatureName, &TimingViewExtender);
	IModularFeatures::Get().UnregisterModularFeature(UE::Insights::SpatialProfiler::SpatialPlotViewExtenderFeatureName, &SpatialPlotViewExtender);
	IModularFeatures::Get().UnregisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);
}

IMPLEMENT_MODULE(FAIAwarenessInsightsModule, AIAwarenessInsights);
