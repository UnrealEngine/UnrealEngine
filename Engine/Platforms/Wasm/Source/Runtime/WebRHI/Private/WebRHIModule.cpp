// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebRHI.h"
#include "Modules/ModuleManager.h"

class FWebRHIModule : public IDynamicRHIModule
{
public:
	virtual bool IsSupported() override
	{
		return true;
	}

	virtual FDynamicRHI* CreateRHI(ERHIFeatureLevel::Type RequestedFeatureLevel) override
	{
		return new FWebRHI();
	}
};

IMPLEMENT_MODULE(FWebRHIModule, WebRHI);
