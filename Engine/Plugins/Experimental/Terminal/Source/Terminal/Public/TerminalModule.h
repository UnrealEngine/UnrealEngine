// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Widgets/Docking/SDockTab.h"

class FTerminalModule : public IModuleInterface
{
public:

	virtual void StartupModule() override;

	virtual void ShutdownModule() override;

private:

	TSharedRef<SDockTab> SpawnTerminalTab(const FSpawnTabArgs& SpawnTabArgs);
};
