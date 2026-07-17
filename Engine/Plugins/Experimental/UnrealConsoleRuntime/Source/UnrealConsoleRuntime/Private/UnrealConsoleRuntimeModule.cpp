// Copyright Epic Games, Inc. All Rights Reserved.

#include "IUnrealConsoleRuntimeModule.h"
#include "Modules/ModuleManager.h"

#include "UnrealConsole.h"

// The shared run entry. Drives the full FUnrealConsole lifecycle. Startup() runs the low-level bring-up
// itself for Standalone and skips it for EditorHost (the host already did it), so this one path serves
// both the monolithic UnrealConsole.exe and the editor fast-boot.
class FUnrealConsoleRuntimeModule : public IUnrealConsoleRuntimeModule
{
public:
	virtual int32 RunConsole(const FString& CmdLine, UE::UnrealConsole::EUnrealConsoleBootMode Mode) override
	{
		FUnrealConsole Console;
		Console.Startup(CmdLine, Mode);
		const int32 Result = Console.Run();
		Console.Shutdown();
		return Result;
	}
};

IMPLEMENT_MODULE(FUnrealConsoleRuntimeModule, UnrealConsoleRuntime);
