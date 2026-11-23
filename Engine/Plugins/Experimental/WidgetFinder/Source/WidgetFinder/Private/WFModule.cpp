// Copyright Epic Games, Inc. All Rights Reserved.

#include "WFModule.h"
#include "Modules/ModuleManager.h"
#include "WFLog.h"
#include "WFSubsystem.h"

DEFINE_LOG_CATEGORY(LogWidgetFinder);

namespace UE::WidgetFinder::Private
{
	void FWidgetFinderModule::StartupModule()
	{
		ToolsetRegistration.Emplace(UWidgetFinderSubsystem::StaticClass());
	}

	void FWidgetFinderModule::ShutdownModule()
	{
		ToolsetRegistration.Reset();
	}
}

IMPLEMENT_MODULE(UE::WidgetFinder::Private::FWidgetFinderModule, WidgetFinder);
