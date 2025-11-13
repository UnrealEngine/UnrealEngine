// Copyright Epic Games, Inc. All Rights Reserved.

#include "FileSandboxCoreModule.h"

namespace UE::FileSandboxCore
{
void FFileSandboxCoreModule::StartupModule()
{
	SandboxManager = MakeUnique<FSandboxManager>();
}

void FFileSandboxCoreModule::ShutdownModule()
{
	SandboxManager.Reset();
}
}

IMPLEMENT_MODULE(UE::FileSandboxCore::FFileSandboxCoreModule, FileSandboxCore);

