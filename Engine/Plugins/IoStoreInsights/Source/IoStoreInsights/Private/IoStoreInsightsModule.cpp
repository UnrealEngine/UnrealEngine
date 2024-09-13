// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreInsightsModule.h"
#include "Modules/ModuleManager.h"
#include "Features/IModularFeatures.h"

namespace UE::IoStoreInsights
{
	void FIoStoreInsightsModule::StartupModule()
	{
		IModularFeatures::Get().RegisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);
		IModularFeatures::Get().RegisterModularFeature(Insights::Timing::TimingViewExtenderFeatureName, &TimingViewExtender);
	}

	void FIoStoreInsightsModule::ShutdownModule()
	{
		IModularFeatures::Get().UnregisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);
		IModularFeatures::Get().UnregisterModularFeature(Insights::Timing::TimingViewExtenderFeatureName, &TimingViewExtender);
	}


} //namespace UE::IoStoreInsights

IMPLEMENT_MODULE(UE::IoStoreInsights::FIoStoreInsightsModule, IoStoreInsights);
