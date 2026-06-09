// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportPanelStyleModule.h"

#include "ViewportPanelStyle.h"
#include "Modules/ModuleManager.h"

void FViewportPanelStyleModule::StartupModule()
{
	FViewportPanelStyle::Initialize();
}

void FViewportPanelStyleModule::ShutdownModule()
{
	FViewportPanelStyle::Shutdown();
}

IMPLEMENT_MODULE(FViewportPanelStyleModule, ViewportPanelStyle)
