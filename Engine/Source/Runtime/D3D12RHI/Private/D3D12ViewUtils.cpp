// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "D3D12ViewUtils.h"
#include "D3D12RHIPrivate.h"

void UE::D3D12ViewUtils::WriteViewDescriptor(FD3D12Device* Device, FD3D12Resource* Resource, const D3D12_SHADER_RESOURCE_VIEW_DESC& SRVDesc, D3D12_CPU_DESCRIPTOR_HANDLE Destination)
{
#if D3D12_RHI_RAYTRACING
	// NOTE (from D3D Debug runtime): pResource must be NULL for acceleration structures, since the resource location comes from a GPUVA in pDesc.
	ID3D12Resource* TargetResource = SRVDesc.ViewDimension != D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE
		? Resource->GetResource()
		: nullptr;
#else
	ID3D12Resource* TargetResource = Resource->GetResource();
#endif

	Device->GetDevice()->CreateShaderResourceView(TargetResource, &SRVDesc, Destination);
}

FD3D12ShaderResourceView::EFlags UE::D3D12ViewUtils::TranslateDesc(D3D12_SHADER_RESOURCE_VIEW_DESC& SRVDesc, FD3D12Buffer* Buffer, const FRHIViewDesc::FBufferSRV::FViewInfo& Info)
{
	if (!Info.bNullView)
	{
		SRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;

		if (Info.BufferType == FRHIViewDesc::EBufferType::AccelerationStructure)
		{
#if D3D12_RHI_RAYTRACING
			SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
			SRVDesc.Format = DXGI_FORMAT_UNKNOWN;

			SRVDesc.RaytracingAccelerationStructure.Location = Info.OffsetInBytes + Buffer->ResourceLocation.GetGPUVirtualAddress();
#else
			UE_LOGF(LogD3D12RHI, Fatal, "Raytracing not implemented.");
#endif
		}
		else
		{
			SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
			SRVDesc.Format = UE::DXGIUtilities::FindShaderResourceFormat(DXGI_FORMAT(GPixelFormats[Info.Format].PlatformFormat), false);
			SRVDesc.Buffer.FirstElement = (Info.OffsetInBytes + Buffer->ResourceLocation.GetOffsetFromBaseOfResource()) / Info.StrideInBytes;
			SRVDesc.Buffer.NumElements = Info.NumElements;

			switch (Info.BufferType)
			{
			case FRHIViewDesc::EBufferType::Raw:
				SRVDesc.Format = DXGI_FORMAT_R32_TYPELESS;
				SRVDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
				break;

			case FRHIViewDesc::EBufferType::Structured:
				SRVDesc.Buffer.StructureByteStride = Info.StrideInBytes;
				break;

			case FRHIViewDesc::EBufferType::Typed:
				// Nothing more to specify
				break;
			}
		}
	}

	return FD3D12ShaderResourceView::EFlags::None;
}

FD3D12ShaderResourceView::EFlags UE::D3D12ViewUtils::TranslateDesc(D3D12_SHADER_RESOURCE_VIEW_DESC& SRVDesc, FD3D12Texture* Texture, const FRHIViewDesc::FTextureSRV::FViewInfo& Info)
{
	FRHITextureDesc const& TextureDesc = Texture->GetDesc();

	DXGI_FORMAT const ViewFormat = UE::DXGIUtilities::FindShaderResourceFormat(DXGI_FORMAT(GPixelFormats[Info.Format].PlatformFormat), Info.bSRGB);
	DXGI_FORMAT const BaseFormat = UE::DXGIUtilities::GetPlatformTextureResourceFormat(DXGI_FORMAT(GPixelFormats[TextureDesc.Format].PlatformFormat), TextureDesc.Flags);

	SRVDesc.Format = ViewFormat;
	SRVDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;

	uint32 const PlaneSlice = UE::DXGIUtilities::GetPlaneSliceFromViewFormat(BaseFormat, ViewFormat);
	FRHIRange8 const PlaneRange(PlaneSlice, 1);
	FRHIViewDesc::EDimension ViewDimension = UE::RHICore::AdjustViewInfoDimensionForNarrowing(Info, TextureDesc);
	switch (ViewDimension)
	{
	case FRHIViewDesc::EDimension::Texture2D:
		if (TextureDesc.NumSamples > 1)
		{
			SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
		}
		else
		{
			SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			SRVDesc.Texture2D.MostDetailedMip = Info.MipRange.First;
			SRVDesc.Texture2D.MipLevels = Info.MipRange.Num;
			SRVDesc.Texture2D.PlaneSlice = PlaneSlice;
		}
		break;

	case FRHIViewDesc::EDimension::Texture2DArray:
		if (TextureDesc.NumSamples > 1)
		{
			SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMSARRAY;
			SRVDesc.Texture2DMSArray.FirstArraySlice = Info.ArrayRange.First;
			SRVDesc.Texture2DMSArray.ArraySize = Info.ArrayRange.Num;
		}
		else
		{
			SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
			SRVDesc.Texture2DArray.FirstArraySlice = Info.ArrayRange.First;
			SRVDesc.Texture2DArray.ArraySize = Info.ArrayRange.Num;
			SRVDesc.Texture2DArray.MostDetailedMip = Info.MipRange.First;
			SRVDesc.Texture2DArray.MipLevels = Info.MipRange.Num;
			SRVDesc.Texture2DArray.PlaneSlice = PlaneSlice;
		}
		break;

	case FRHIViewDesc::EDimension::Texture3D:
		SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
		SRVDesc.Texture3D.MostDetailedMip = Info.MipRange.First;
		SRVDesc.Texture3D.MipLevels = Info.MipRange.Num;
		break;

	case FRHIViewDesc::EDimension::TextureCube:
		SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
		SRVDesc.TextureCube.MostDetailedMip = Info.MipRange.First;
		SRVDesc.TextureCube.MipLevels = Info.MipRange.Num;
		break;

	case FRHIViewDesc::EDimension::TextureCubeArray:
		SRVDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
		SRVDesc.TextureCubeArray.MostDetailedMip = Info.MipRange.First;
		SRVDesc.TextureCubeArray.MipLevels = Info.MipRange.Num;
		SRVDesc.TextureCubeArray.First2DArrayFace = Info.ArrayRange.First * 6;
		SRVDesc.TextureCubeArray.NumCubes = Info.ArrayRange.Num;
		break;

	default:
		checkNoEntry();
		break;
	}

	FD3D12ShaderResourceView::EFlags Flags = FD3D12ShaderResourceView::EFlags::None;
	if (Texture->SkipsFastClearFinalize())
	{
		Flags |= FD3D12ShaderResourceView::EFlags::SkipFastClearFinalize;
	}

	return Flags;
}

void UE::D3D12ViewUtils::WriteViewDescriptor(FD3D12Device* Device, FD3D12Resource* Resource, FD3D12Resource* CounterResource, const D3D12_UNORDERED_ACCESS_VIEW_DESC& UAVDesc, D3D12_CPU_DESCRIPTOR_HANDLE Destination)
{
	ID3D12Resource* D3DResource = Resource->GetResource();

	ID3D12Resource* Counter = CounterResource
		? CounterResource->GetResource()
		: nullptr;

#if !D3D12RHI_SUPPORTS_UNCOMPRESSED_UAV
	if (const D3D12_RESOURCE_DESC* AliasResourceDesc = Resource->GetUAVAccessResourceDesc())
	{
		Device->CreateUnorderedAccessViewAlias(D3DResource, Counter, *AliasResourceDesc, UAVDesc, Destination);
		return;
	}
#endif

	Device->GetDevice()->CreateUnorderedAccessView(D3DResource, Counter, &UAVDesc, Destination);
}

FD3D12UnorderedAccessView::EFlags UE::D3D12ViewUtils::TranslateDesc(D3D12_UNORDERED_ACCESS_VIEW_DESC& UAVDesc, FD3D12Buffer* Buffer, const FRHIViewDesc::FBufferUAV::FViewInfo& Info)
{
	FD3D12UnorderedAccessView::EFlags Flags = FD3D12UnorderedAccessView::EFlags::None;
	if (!Info.bNullView)
	{
		if (Info.bAppendBuffer || Info.bAtomicCounter)
		{
			Flags = FD3D12UnorderedAccessView::EFlags::NeedsCounter;
		}

		UAVDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
		UAVDesc.Format = UE::DXGIUtilities::FindUnorderedAccessFormat(DXGI_FORMAT(GPixelFormats[Info.Format].PlatformFormat));
		UAVDesc.Buffer.FirstElement = (Info.OffsetInBytes + Buffer->ResourceLocation.GetOffsetFromBaseOfResource()) / Info.StrideInBytes;
		UAVDesc.Buffer.NumElements = Info.NumElements;

		switch (Info.BufferType)
		{
		case FRHIViewDesc::EBufferType::Raw:
			UAVDesc.Format = DXGI_FORMAT_R32_TYPELESS;
			UAVDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
			break;

		case FRHIViewDesc::EBufferType::Structured:
			UAVDesc.Buffer.StructureByteStride = Info.StrideInBytes;
			break;

		case FRHIViewDesc::EBufferType::Typed:
			// Nothing more to specify
			break;

		default:
			checkNoEntry(); // unsupported / unimplemented
			break;
		}
	}

	return Flags;
}

FD3D12UnorderedAccessView::EFlags UE::D3D12ViewUtils::TranslateDesc(D3D12_UNORDERED_ACCESS_VIEW_DESC& UAVDesc, FD3D12Texture* Texture, const FRHIViewDesc::FTextureUAV::FViewInfo& Info)
{
	const FRHITextureDesc& TextureDesc = Texture->GetDesc();
	check(TextureDesc.NumSamples == 1);

	DXGI_FORMAT const ViewFormat = UE::DXGIUtilities::FindUnorderedAccessFormat(DXGI_FORMAT(GPixelFormats[Info.Format].PlatformFormat));
	DXGI_FORMAT const BaseFormat = UE::DXGIUtilities::GetPlatformTextureResourceFormat(DXGI_FORMAT(GPixelFormats[TextureDesc.Format].PlatformFormat), TextureDesc.Flags);

	UAVDesc.Format = ViewFormat;

	uint32 const PlaneSlice = UE::DXGIUtilities::GetPlaneSliceFromViewFormat(BaseFormat, ViewFormat);
	FRHIRange8 const PlaneRange(PlaneSlice, 1);

	FRHIViewDesc::EDimension ViewDimension = UE::RHICore::AdjustViewInfoDimensionForNarrowing(Info, TextureDesc);
	switch (ViewDimension)
	{
	case FRHIViewDesc::EDimension::Texture2D:
		UAVDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		UAVDesc.Texture2D.MipSlice = Info.MipLevel;
		UAVDesc.Texture2D.PlaneSlice = PlaneSlice;
		break;

	case FRHIViewDesc::EDimension::TextureCube:
	case FRHIViewDesc::EDimension::TextureCubeArray:
		UAVDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
		UAVDesc.Texture2DArray.FirstArraySlice = Info.ArrayRange.First * 6;
		UAVDesc.Texture2DArray.ArraySize = Info.ArrayRange.Num * 6;
		UAVDesc.Texture2DArray.MipSlice = Info.MipLevel;
		UAVDesc.Texture2DArray.PlaneSlice = PlaneSlice;
		break;

	case FRHIViewDesc::EDimension::Texture2DArray:
		UAVDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
		UAVDesc.Texture2DArray.FirstArraySlice = Info.ArrayRange.First;
		UAVDesc.Texture2DArray.ArraySize = Info.ArrayRange.Num;
		UAVDesc.Texture2DArray.MipSlice = Info.MipLevel;
		UAVDesc.Texture2DArray.PlaneSlice = PlaneSlice;
		break;

	case FRHIViewDesc::EDimension::Texture3D:
		UAVDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
		UAVDesc.Texture3D.FirstWSlice = 0;
		UAVDesc.Texture3D.WSize = FMath::Max(TextureDesc.Depth >> Info.MipLevel, 1);
		UAVDesc.Texture3D.MipSlice = Info.MipLevel;
		break;

	default:
		checkNoEntry();
		break;
	}

	return FD3D12UnorderedAccessView::EFlags::None;
}

bool UE::D3D12ViewUtils::WriteViewDescriptor(FD3D12Device* Device, FRHIViewableResource* Resource, const FRHIViewDesc& ViewDesc, D3D12_CPU_DESCRIPTOR_HANDLE Destination)
{
	if (ViewDesc.IsBuffer())
	{
		FD3D12Buffer* Buffer = FD3D12DynamicRHI::ResourceCast(static_cast<FRHIBuffer*>(Resource));

		if (ViewDesc.IsSRV())
		{
			const FRHIViewDesc::FBufferSRV::FViewInfo Info = ViewDesc.Buffer.SRV.GetViewInfo(Buffer);
			if (Info.bNullView)
			{
				return false;
			}

			D3D12_SHADER_RESOURCE_VIEW_DESC SRVDesc{};
			TranslateDesc(SRVDesc, Buffer, Info);
			WriteViewDescriptor(Device, Buffer->GetResource(), SRVDesc, Destination);
		}
		else
		{
			const FRHIViewDesc::FBufferUAV::FViewInfo Info = ViewDesc.Buffer.UAV.GetViewInfo(Buffer);
			if (Info.bNullView)
			{
				return false;
			}

			D3D12_UNORDERED_ACCESS_VIEW_DESC UAVDesc{};
			const FD3D12UnorderedAccessView::EFlags Flags = TranslateDesc(UAVDesc, Buffer, Info);
			checkf(!EnumHasAnyFlags(Flags, FD3D12UnorderedAccessView::EFlags::NeedsCounter), TEXT("UAV counters are not supported by WriteViewDescriptor."));
			WriteViewDescriptor(Device, Buffer->GetResource(), nullptr, UAVDesc, Destination);
		}
	}
	else
	{
		FD3D12Texture* Texture = FD3D12DynamicRHI::ResourceCast(static_cast<FRHITexture*>(Resource));

		if (ViewDesc.IsSRV())
		{
			D3D12_SHADER_RESOURCE_VIEW_DESC SRVDesc{};
			TranslateDesc(SRVDesc, Texture, ViewDesc.Texture.SRV.GetViewInfo(Texture));
			WriteViewDescriptor(Device, Texture->GetResource(), SRVDesc, Destination);
		}
		else
		{
			D3D12_UNORDERED_ACCESS_VIEW_DESC UAVDesc{};
			TranslateDesc(UAVDesc, Texture, ViewDesc.Texture.UAV.GetViewInfo(Texture));
			WriteViewDescriptor(Device, Texture->GetResource(), nullptr, UAVDesc, Destination);
		}
	}

	return true;
}
