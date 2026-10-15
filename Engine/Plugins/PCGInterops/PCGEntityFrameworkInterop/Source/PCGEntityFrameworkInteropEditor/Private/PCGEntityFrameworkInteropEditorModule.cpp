// Copyright Epic Games, Inc. All Rights Reserved.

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
