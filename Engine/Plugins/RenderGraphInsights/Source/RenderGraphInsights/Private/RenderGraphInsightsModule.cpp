// Copyright Epic Games, Inc. All Rights Reserved.

#include "RenderGraphInsightsModule.h"
#include "RenderGraphTransientExport.h"
#include "Modules/ModuleManager.h"
#include "Features/IModularFeatures.h"


namespace UE
{
namespace RenderGraphInsights
{

FRenderGraphInsightsModule& FRenderGraphInsightsModule::Get()
{
	return FModuleManager::LoadModuleChecked<FRenderGraphInsightsModule>("RenderGraphInsights");
}

void FRenderGraphInsightsModule::StartupModule()
{
	IModularFeatures::Get().RegisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);
	IModularFeatures::Get().RegisterModularFeature(UE::Insights::Timing::TimingViewExtenderFeatureName, &TimingViewExtender);

	if (IUnrealInsightsModule* InsightsModule = FModuleManager::LoadModulePtr<IUnrealInsightsModule>("TraceInsights"))
	{
		TransientExport = MakeShared<FRenderGraphTransientExport>();
		InsightsModule->RegisterComponent(TransientExport);
	}
}

void FRenderGraphInsightsModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);
	IModularFeatures::Get().UnregisterModularFeature(UE::Insights::Timing::TimingViewExtenderFeatureName, &TimingViewExtender);

	IUnrealInsightsModule* InsightsModule = FModuleManager::GetModulePtr<IUnrealInsightsModule>("TraceInsights");

	if (TransientExport && InsightsModule)
	{
		InsightsModule->UnregisterComponent(TransientExport);
	}
}

} //namespace SlateInsights
} //namespace UE

IMPLEMENT_MODULE(UE::RenderGraphInsights::FRenderGraphInsightsModule, RenderGraphInsights);
