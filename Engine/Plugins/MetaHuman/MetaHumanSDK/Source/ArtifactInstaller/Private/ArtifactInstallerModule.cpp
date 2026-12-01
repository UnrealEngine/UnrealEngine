// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArtifactInstaller.h"
#include "Modules/ModuleManager.h"

class FArtifactInstallerModule : public IModuleInterface
{
public:
	// A retained DLL may keep the singleton alive across module reloads.
	virtual void StartupModule() override { check(IsInGameThread()); FArtifactInstaller::Get().bShutdown = false; }
	virtual void ShutdownModule() override { FArtifactInstaller::Get().Shutdown(); }
};

IMPLEMENT_MODULE(FArtifactInstallerModule, ArtifactInstaller)
