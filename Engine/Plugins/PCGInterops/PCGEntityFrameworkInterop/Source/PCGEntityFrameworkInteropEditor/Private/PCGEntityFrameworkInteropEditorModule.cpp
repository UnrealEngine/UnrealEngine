// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChangeTracking/PCGEntityTracker.h"

#include "PCGModule.h"

#include "Modules/ModuleManager.h"

class FPCGEntityFrameworkInteropEditorModule final : public IModuleInterface
{
public:
	//~ IModuleInterface implementation
	virtual void StartupModule() override
	{
		FPCGModule::GetMutableChangeTrackingRegistry().RegisterTrackerFactory(FPCGEntityTracker::GetName(), FPCGCreateTrackerInstance::CreateStatic(&FPCGEntityTracker::MakeInstance));
	}

	virtual void ShutdownModule() override
	{
		if (FPCGModule::IsPCGModuleLoaded())
		{
			FPCGModule::GetMutableChangeTrackingRegistry().UnregisterTrackerFactory(FPCGEntityTracker::GetName());
		}
	}
	//~ End IModuleInterface implementation
};

IMPLEMENT_MODULE(FPCGEntityFrameworkInteropEditorModule, PCGEntityFrameworkInteropEditor);
