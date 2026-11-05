// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"

class FLoreCore : public IModuleInterface
{
public:
	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	/** Initialize Lore (if it hasn't been already) */
	static void StaticInitializeLore();

	/** Shutdown Lore (if it was initialized) */
	static void StaticShutdownLore();

private:
#if WITH_URC2
	/** The Lore DLL handle */
	static void* LoreDllHandle;
#endif // WITH_URC2
};
