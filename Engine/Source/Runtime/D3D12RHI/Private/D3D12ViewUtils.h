// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "D3D12View.h"

// Translation from RHI view descriptions to D3D12 descriptors, shared by the SRV / UAV view classes and descriptor ranges.
namespace UE::D3D12ViewUtils
{
	FD3D12ShaderResourceView::EFlags TranslateDesc(D3D12_SHADER_RESOURCE_VIEW_DESC& SRVDesc, FD3D12Buffer* Buffer, const FRHIViewDesc::FBufferSRV::FViewInfo& Info);
	FD3D12ShaderResourceView::EFlags TranslateDesc(D3D12_SHADER_RESOURCE_VIEW_DESC& SRVDesc, FD3D12Texture* Texture, const FRHIViewDesc::FTextureSRV::FViewInfo& Info);
	FD3D12UnorderedAccessView::EFlags TranslateDesc(D3D12_UNORDERED_ACCESS_VIEW_DESC& UAVDesc, FD3D12Buffer* Buffer, const FRHIViewDesc::FBufferUAV::FViewInfo& Info);
	FD3D12UnorderedAccessView::EFlags TranslateDesc(D3D12_UNORDERED_ACCESS_VIEW_DESC& UAVDesc, FD3D12Texture* Texture, const FRHIViewDesc::FTextureUAV::FViewInfo& Info);

	void WriteViewDescriptor(FD3D12Device* Device, FD3D12Resource* Resource, const D3D12_SHADER_RESOURCE_VIEW_DESC& SRVDesc, D3D12_CPU_DESCRIPTOR_HANDLE Destination);
	void WriteViewDescriptor(FD3D12Device* Device, FD3D12Resource* Resource, FD3D12Resource* CounterResource, const D3D12_UNORDERED_ACCESS_VIEW_DESC& UAVDesc, D3D12_CPU_DESCRIPTOR_HANDLE Destination);

	// Resource must be the per-GPU object, and UAV counters are not supported.
	// Returns false for null views (zero sized buffers), in which case nothing is written.
	bool WriteViewDescriptor(FD3D12Device* Device, FRHIViewableResource* Resource, const FRHIViewDesc& ViewDesc, D3D12_CPU_DESCRIPTOR_HANDLE Destination);
}
