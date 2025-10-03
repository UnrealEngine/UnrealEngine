// Copyright Epic Games, Inc. All Rights Reserved.

#include "D3D12ShaderBundles.h"

#include "Async/ParallelFor.h"
#include "Containers/DynamicRHIResourceArray.h"
#include "D3D12ExplicitDescriptorCache.h"
#include "D3D12RHIPrivate.h"
#include "D3D12ResourceCollection.h"
#include "D3D12Shader.h"
#include "D3D12TextureReference.h"
#include "PipelineStateCache.h"
#include "ShaderBundles.h"
#include "RHIUniformBufferUtilities.h"

FD3D12ShaderBundle::FD3D12ShaderBundle(FD3D12Device* InDevice, const FShaderBundleCreateInfo& CreateInfo)
: FRHIShaderBundle(CreateInfo)
, FD3D12DeviceChild(InDevice)
{
	FRHIGPUMask GPUMask = FRHIGPUMask::FromIndex(InDevice->GetGPUIndex());
	ID3D12ResourceAllocator* ResourceAllocator = nullptr;
	bool bHasInitialData = false;

	const uint32 PredicationBufferSizeInBytes = CreateInfo.NumRecords * sizeof(uint64);

	const FRHIBufferCreateDesc CreateDesc =
		FRHIBufferCreateDesc::Create(TEXT("BundlePredicationBuffer"), PredicationBufferSizeInBytes, 0, BUF_Static | BUF_ByteAddressBuffer | BUF_ShaderResource | BUF_UnorderedAccess | BUF_DrawIndirect)
	.SetGPUMask(GPUMask)
	.SetInitialState(ERHIAccess::UAVMask);

	D3D12_RESOURCE_DESC PredicationBufferDesc = CD3DX12_RESOURCE_DESC::Buffer(PredicationBufferSizeInBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);

	FD3D12Buffer* PredicationBufferPtr = InDevice->GetParentAdapter()->CreateRHIBuffer(
		PredicationBufferDesc,
		8,
		CreateDesc,
		ED3D12ResourceStateMode::MultiState,
		ED3D12Access::UAVMask,
		bHasInitialData,
		ResourceAllocator
	);

	SetD3D12ResourceName(PredicationBufferPtr, TEXT("BundlePredicationBuffer"));

	D3D12_UNORDERED_ACCESS_VIEW_DESC UAVDesc = {};
	UAVDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
	UAVDesc.Format = DXGI_FORMAT_R32_TYPELESS;
	UAVDesc.Buffer.FirstElement = 0;
	UAVDesc.Buffer.NumElements = PredicationBufferSizeInBytes >> 2u;
	UAVDesc.Buffer.StructureByteStride = 0;
	UAVDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;

	PredicationBufferUAV = MakeShared<FD3D12UnorderedAccessView>(InDevice, nullptr, ERHIDescriptorType::BufferUAV);
	PredicationBufferUAV->CreateView(PredicationBufferPtr, UAVDesc, FD3D12UnorderedAccessView::EFlags::None);

	PredicationBuffer = PredicationBufferPtr;
}
