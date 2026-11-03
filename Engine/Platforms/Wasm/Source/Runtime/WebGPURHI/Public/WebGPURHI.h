// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P2.2): the WebGPU RHI module.

#pragma once

#include "CoreMinimal.h"
#include "DynamicRHI.h"
#include "Modules/ModuleInterface.h"

/** Uncaptured WebGPU device errors so far (the harness and the tests read it; 0 is the pass condition) */
extern WEBGPURHI_API std::atomic<int32> GWebGPUErrorCount;

class FWebGPUDynamicRHIModule : public IDynamicRHIModule
{
public:
	virtual bool SupportsDynamicReloading() override { return false; }
	virtual bool IsSupported() override;
	virtual bool IsSupported(ERHIFeatureLevel::Type RequestedFeatureLevel) override;
	virtual FDynamicRHI* CreateRHI(ERHIFeatureLevel::Type RequestedFeatureLevel = ERHIFeatureLevel::Num) override;
};
