// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IFuelRuntimeModule.h"
#include "Modules/ModuleManager.h"

#include "Fuel.h"

// The shared run entry. Drives the full FFuel lifecycle. Startup() runs the low-level bring-up
// itself for Standalone and skips it for EditorHost (the host already did it), so this one path serves
// both the monolithic Fuel.exe and the editor fast-boot.
class FFuelRuntimeModule : public IFuelRuntimeModule
{
public:
	virtual int32 RunConsole(const FString& CmdLine, UE::Fuel::EFuelBootMode Mode) override
	{
		FFuel Console;
		Console.Startup(CmdLine, Mode);
		const int32 Result = Console.Run();
		Console.Shutdown();
		return Result;
	}
};

IMPLEMENT_MODULE(FFuelRuntimeModule, FuelRuntime);
