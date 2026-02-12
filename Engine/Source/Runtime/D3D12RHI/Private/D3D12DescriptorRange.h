// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RHIDescriptorRange.h"
#include "RHIDescriptorAllocator.h"
#include "D3D12RHICommon.h"

class FD3D12DescriptorRange : public FRHIDescriptorRange, public FD3D12DeviceChild, public FD3D12LinkedAdapterObject<FD3D12DescriptorRange>
{
public:
	FD3D12DescriptorRange(FD3D12Device* InParent);
	FD3D12DescriptorRange(FD3D12Device* InParent, const FRHIDescriptorRangeDesc& InDesc, TConstArrayView<FRHIDescriptorResource> InResources, FRHIDescriptorAllocation Allocation);
	~FD3D12DescriptorRange();

	FRHIDescriptorRangeShaderData GetShaderData() const override;

	void InitializeDescriptors(TConstArrayView<FRHIDescriptorResource> InResources);
	void UpdateResources(const FRHIContextArray& Contexts, uint32 FirstResourceIndex, TConstArrayView<FRHIDescriptorResource> NewResources);

	FRHIDescriptorAllocation Allocation;
};

template<>
struct TD3D12ResourceTraits<FRHIDescriptorRange>
{
	using TConcreteType = FD3D12DescriptorRange;
};
