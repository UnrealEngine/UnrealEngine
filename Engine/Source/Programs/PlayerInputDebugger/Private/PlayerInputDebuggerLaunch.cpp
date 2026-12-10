// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayerInputDebuggerLaunch.h"

#include "RequiredProgramMainCPPInclude.h"
#include "UserInterfaceCommand.h"

IMPLEMENT_APPLICATION(PlayerInputDebuggerLaunch, "PlayerInputDebugger");

int32 PlayerInputDebuggerMain(const TCHAR* CommandLine)
{
	// Override the stack size for the thread pool.
	FQueuedThreadPool::OverrideStackSize = 256 * 1024;

	FString NewCommandLine = CommandLine;

	// The UDP messaging transport is how this tool reaches other processes;
	// force it on so users don't have to remember the flag.
	if (!FParse::Param(*NewCommandLine, TEXT("MESSAGING")))
	{
		NewCommandLine += TEXT(" -Messaging");
	}

	// initialize core
	GEngineLoop.PreInit(*NewCommandLine);
	FModuleManager::Get().StartProcessingNewlyLoadedObjects();

	FUserInterfaceCommand::Run();

	// shut down
	FEngineLoop::AppPreExit();
	FModuleManager::Get().UnloadModulesAtShutdown();

	return 0;
}
