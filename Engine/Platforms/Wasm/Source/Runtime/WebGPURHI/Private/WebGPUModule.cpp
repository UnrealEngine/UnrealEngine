// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "RHI.h"
#include "Modules/ModuleManager.h"
#include "WebGPURHI.h"


/** Implements the NullDrv module as a dynamic RHI providing module. */
class FWebGPUDynamicRHIModule : public IDynamicRHIModule
{
public:

	// IDynamicRHIModule

	virtual bool SupportsDynamicReloading() override { return false; }
	virtual bool IsSupported() override { return true; }

	virtual FDynamicRHI* CreateRHI(ERHIFeatureLevel::Type RequestedFeatureLevel = ERHIFeatureLevel::Num) override
	{
		return new FWebGPURHI();
	}
};

IMPLEMENT_MODULE(FWebGPUDynamicRHIModule, WebGPURHI);
