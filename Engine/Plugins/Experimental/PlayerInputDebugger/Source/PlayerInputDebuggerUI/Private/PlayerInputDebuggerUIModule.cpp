// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"
#include "PlayerInputDebuggerModel.h"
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
		FPlayerInputDebuggerModel::Shutdown();
		FPlayerInputDebuggerUIStyle::Shutdown();
	}
};

IMPLEMENT_MODULE(FPlayerInputDebuggerUIModule, PlayerInputDebuggerUI);
