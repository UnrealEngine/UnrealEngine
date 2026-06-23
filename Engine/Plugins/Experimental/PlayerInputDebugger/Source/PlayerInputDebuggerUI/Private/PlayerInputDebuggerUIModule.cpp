// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "PlayerInputDebuggerUIStyle.h"

class FPlayerInputDebuggerUIModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Register the style before any widget of this module is constructed.
		FPlayerInputDebuggerUIStyle::Get();
	}

	virtual void ShutdownModule() override
	{
		FPlayerInputDebuggerUIStyle::Shutdown();
	}
};

IMPLEMENT_MODULE(FPlayerInputDebuggerUIModule, PlayerInputDebuggerUI);
