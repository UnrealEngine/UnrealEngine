// Copyright Epic Games, Inc. All Rights Reserved.
#include "AudioModulationInsightsModule.h"

#include "IAudioInsightsModule.h"
#include "Views/ControlBusDashboardViewFactory.h"
#include "Views/ModulationMatrixDashboardViewFactory.h"

#if WITH_EDITOR
#include "IAudioInsightsEditorModule.h"
#endif // WITH_EDITOR

void FAudioModulationInsightsModule::StartupModule()
{
	// Don't run providers in any commandlet to avoid additional, unnecessary overhead as audio modulation insights is dormant.
	if (!IsRunningCommandlet())
	{
#if WITH_EDITOR
		IAudioInsightsEditorModule& AudioInsightsModule = IAudioInsightsEditorModule::GetChecked();
#else
		IAudioInsightsModule& AudioInsightsModule = IAudioInsightsModule::GetChecked();
#endif // WITH_EDITOR
		
		AudioInsightsModule.RegisterDashboardViewFactory(MakeShared<AudioModulationInsights::FControlBusDashboardViewFactory>());
		AudioInsightsModule.RegisterDashboardViewFactory(MakeShared<AudioModulationInsights::FModulationMatrixDashboardViewFactory>());

		AudioModulationDashboardViewFactory = MakeShared<AudioModulationInsights::FAudioModulationDashboardViewFactory>();
		AudioInsightsModule.RegisterDashboardViewFactory(AudioModulationDashboardViewFactory.ToSharedRef());
	}
}

void FAudioModulationInsightsModule::ShutdownModule()
{
	if (!IsRunningCommandlet())
	{	
	#if WITH_EDITOR
		if (!IAudioInsightsEditorModule::IsModuleLoaded())
		{
			return;
		}

		IAudioInsightsEditorModule& AudioInsightsModule = IAudioInsightsEditorModule::GetChecked();
	#else
		if (!IAudioInsightsModule::IsModuleLoaded())
		{
			return;
		}

		IAudioInsightsModule& AudioInsightsModule = IAudioInsightsModule::GetChecked();
	#endif // WITH_EDITOR
			
		AudioInsightsModule.UnregisterDashboardViewFactory("ControlBuses");
		AudioInsightsModule.UnregisterDashboardViewFactory("ModulationMatrix");

		if (AudioModulationDashboardViewFactory.IsValid())
		{
			AudioInsightsModule.UnregisterDashboardViewFactory(AudioModulationDashboardViewFactory->GetName());
		}
	}
}

IMPLEMENT_MODULE(FAudioModulationInsightsModule, AudioModulationInsights);
