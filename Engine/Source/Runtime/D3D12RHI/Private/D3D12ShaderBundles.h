// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "D3D12RHICommon.h"
#include "RHIResources.h"
#include "D3D12PipelineState.h"
#include "D3D12View.h"

class FD3D12Device;

class FD3D12ShaderBundle : public FRHIShaderBundle, public FD3D12DeviceChild
{
	friend class FD3D12CommandContext;
	friend class FD3D12DynamicRHI;

public:
	FD3D12ShaderBundle(FD3D12Device* InDevice, const FShaderBundleCreateInfo& CreateInfo);

private:
	TSharedPtr<FD3D12UnorderedAccessView> PredicationBufferUAV;
	TRefCountPtr<FD3D12Buffer> PredicationBuffer = nullptr;
};

template<>
struct TD3D12ResourceTraits<FRHIShaderBundle>
{
	typedef FD3D12ShaderBundle TConcreteType;
};
