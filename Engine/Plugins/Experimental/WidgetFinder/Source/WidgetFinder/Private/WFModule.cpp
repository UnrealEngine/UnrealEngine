// Copyright Epic Games, Inc. All Rights Reserved.

#include "WFModule.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "WFLog.h"
#include "WFSubsystem.h"

DEFINE_LOG_CATEGORY(LogWidgetFinder);

namespace UE::WidgetFinder::Private
{
	void FWidgetFinderModule::StartupModule()
	{
		ToolsetRegistration.Emplace(UWidgetFinderSubsystem::StaticClass());

		// Lets the tools run in cooked builds, from the manifest the cook generates with ToolsetManifestSeed.uasset.
		UToolsetRegistry::EnableCookedRuntimeSupport("WidgetFinder");
	}

	void FWidgetFinderModule::ShutdownModule()
	{
		ToolsetRegistration.Reset();
	}
}

IMPLEMENT_MODULE(UE::WidgetFinder::Private::FWidgetFinderModule, WidgetFinder);
