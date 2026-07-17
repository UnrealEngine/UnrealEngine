// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class SDockTab;
class FSpawnTabArgs;

class FNavigationLoggerToolSetModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
private:
	void OnAllModuleLoadingPhasesComplete();
	void OnPreExit();
	TSharedRef<SDockTab> SpawnNavLoggerTab(const FSpawnTabArgs& Args);
	void RegisterTab();
	void UnregisterTab();
	// Idempotent: unregisters the toolset class from UToolsetRegistry iff it is still registered.
	// Called from both ShutdownModule (hot-reload/plugin-disable path) and OnPreExit (ordered
	// engine-exit path); the bToolsetRegistered guard prevents a double-unregister when both run.
	void UnregisterToolset();
	bool bToolsetRegistered = false;
};
