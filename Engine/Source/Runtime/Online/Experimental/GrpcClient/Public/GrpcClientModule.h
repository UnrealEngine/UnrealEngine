// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

GRPCCLIENT_API DECLARE_LOG_CATEGORY_EXTERN(LogGrpcClient, Log, All);

class FGrpcClientModule : public IModuleInterface
{
public:
	GRPCCLIENT_API static FGrpcClientModule& Get();

	FGrpcClientModule();

	// IModuleInterface

	/**
	 * Called right after the module DLL has been loaded and the module object has been created
	 * Overloaded to allow the default subsystem a chance to load
	 */
	virtual void StartupModule() override;

	/**
	 * Called before the module is unloaded, right before the module object is destroyed.
	 * Overloaded to shut down all loaded online subsystems
	 */
	virtual void ShutdownModule() override;

	/**
	 * Override this to set whether your module is allowed to be unloaded on the fly
	 *
	 * @return	Whether the module supports shutdown separate from the rest of the engine.
	 */
	virtual bool SupportsDynamicReloading() override
	{
		return false;
	}

	GRPCCLIENT_API TSharedRef<class FGrpcAsyncManager> GetGrpcManager() const;

protected:
	static FGrpcClientModule* Singleton;
	TSharedPtr<class FGrpcAsyncManager> GrpcManager;
};
