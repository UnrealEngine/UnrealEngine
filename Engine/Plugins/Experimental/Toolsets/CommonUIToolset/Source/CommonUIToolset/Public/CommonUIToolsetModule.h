// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

class FSpawnTabArgs;
class SDockTab;

class FCommonUIToolsetModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
private:
	void OnAllModuleLoadingPhasesComplete();
	void OnPreExit();
	TSharedRef<SDockTab> SpawnEventLogTab(const FSpawnTabArgs& Args);
	void RegisterTab();
	void UnregisterTab();

	void RegisterToolset();
	void UnregisterToolset();
	bool bToolsetRegistered = false;
};
