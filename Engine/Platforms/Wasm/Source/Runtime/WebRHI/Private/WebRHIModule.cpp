// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
