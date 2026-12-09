// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WebRHICommands.h"

class FWebRHIGPUFence final : public FRHIGPUFence
{
public:
	explicit FWebRHIGPUFence(FName Name);
	virtual ~FWebRHIGPUFence() override;

	virtual void Clear() override;
	virtual bool Poll() const override;
	virtual void Wait(FRHICommandListImmediate& RHICmdList, FRHIGPUMask GPUMask) const override;

	FWebGpuFence* Gpu = nullptr;
};

class FWebRHIRenderQuery final : public FRHIRenderQuery
{
public:
	explicit FWebRHIRenderQuery(ERenderQueryType Type);
	virtual ~FWebRHIRenderQuery() override;

	FWebGpuQuery* Gpu = nullptr;
};
