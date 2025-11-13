// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IFileSandboxCoreModule.h"
#include "Sandbox/SandboxManager.h"

namespace UE::FileSandboxCore
{
class FFileSandboxCoreModule : public IFileSandboxCoreModule
{
public:

	//~ Begin IModuleInterface Interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface Interface

	//~ Begin IFileSandboxCoreModule Module
	virtual ISandboxManager& GetSandboxManager() override { return *SandboxManager; }
	//~ End IFileSandboxCoreModule Module

private:

	/** Public API for interacting with the sandbox instance. */
	TUniquePtr<FSandboxManager> SandboxManager;
};
}

