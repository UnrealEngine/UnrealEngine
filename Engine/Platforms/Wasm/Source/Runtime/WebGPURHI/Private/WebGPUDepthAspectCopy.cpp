// Copyright Epic Games, Inc. All Rights Reserved.
// Depth-stencil aspect copies (WebGPUDepthAspectCopy.h).

#include "WebGPUDepthAspectCopy.h"

namespace UE::WebGPU
{
	namespace
	{
		constexpr uint8 DepthAspectBit = 1;
		constexpr uint8 StencilAspectBit = 2;

		/** The aspects draws asked a copy of, by texture name: a render target made again under the same name (the pools, a
		 *  resize) has its copy from its first pass on. Executor */
		TMap<FName, uint8> GAspectCopiesWantedByName;

		uint32 CopyLayers(const FRHITextureDesc& Desc)
		{
			return Desc.IsTextureArray() ? uint32(Desc.ArraySize) : 1u;
		}

		/** 2D and 2D-array textures with both aspects and one sample: what a texture-to-texture copy of the whole texture covers */
		bool CanCopyAspects(FWebGPUTexture* Texture)
		{
			const FRHITextureDesc& Desc = Texture->GetDesc();
			const FWebGPUFormatInfo& Format = WebGPUGetFormat(Desc.Format);
			return Texture->Texture && !Texture->bIsBackBuffer && Format.bDepth && Format.bStencil && Desc.NumSamples == 1
				&& !Desc.IsTexture3D() && !Desc.IsTextureCube();
		}
	}

	void NoteDepthStencilWrites(FRHITexture* DepthWritten, FRHITexture* StencilWritten)
	{
		if (DepthWritten)
		{
			++static_cast<FWebGPUTexture*>(DepthWritten)->DepthWrites;
		}
		if (StencilWritten)
		{
			++static_cast<FWebGPUTexture*>(StencilWritten)->StencilWrites;
		}
	}

	void CopyDepthAspectForPass(FRHITexture* DepthWritten, FRHITexture* StencilWritten)
	{
		// A pass that writes both aspects samples neither on any implementation (the stand-in binds); one that writes neither
		// conflicts with nothing
		if (GWebGPU.bPerAspectUsage || (DepthWritten != nullptr) == (StencilWritten != nullptr))
		{
			return;
		}
		FWebGPUTexture* Texture = static_cast<FWebGPUTexture*>(DepthWritten ? DepthWritten : StencilWritten);
		const uint8 Sampled = DepthWritten ? StencilAspectBit : DepthAspectBit;
		if (!(Texture->AspectCopiesWanted & Sampled))
		{
			const uint8* ByName = GAspectCopiesWantedByName.Find(Texture->GetName());
			if (!ByName || !(*ByName & Sampled))
			{
				return;
			}
			Texture->AspectCopiesWanted |= *ByName;
		}
		if (!CanCopyAspects(Texture))
		{
			return;
		}
		// The copy holds the sampled aspect as it is now: nothing to do. The aspect this pass writes is counted as written
		// already (NoteDepthStencilWrites when the pass was recorded), so the copy never claims it
		const bool bDepth = Sampled == DepthAspectBit;
		if (Texture->AspectCopy && (bDepth ? Texture->AspectCopyDepthWrites == Texture->DepthWrites : Texture->AspectCopyStencilWrites == Texture->StencilWrites))
		{
			return;
		}
		const FRHITextureDesc& Desc = Texture->GetDesc();
		const uint32 Layers = CopyLayers(Desc);
		if (!Texture->AspectCopy)
		{
			WGPUTextureDescriptor CopyDesc = WGPU_TEXTURE_DESCRIPTOR_INIT;
			CopyDesc.label = WebGPUString("DepthAspectCopy");
			CopyDesc.dimension = WGPUTextureDimension_2D;
			CopyDesc.size = { uint32(Desc.Extent.X), uint32(Desc.Extent.Y), Layers };
			CopyDesc.format = Texture->Format;
			CopyDesc.mipLevelCount = Desc.NumMips;
			CopyDesc.sampleCount = 1;
			CopyDesc.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
			Texture->AspectCopy = wgpuDeviceCreateTexture(GWebGPU.Device, &CopyDesc);
			UE_LOGF(LogWebGPU, Display, "WEBGPU_DEPTH_COPY %ls (%ls %dx%d): passes that write its %ls sample a copy of its %ls (usage is tracked for the whole texture)",
				*Texture->GetName().ToString(), GPixelFormats[Desc.Format].Name, Desc.Extent.X, Desc.Extent.Y,
				bDepth ? TEXT("stencil") : TEXT("depth"), bDepth ? TEXT("depth") : TEXT("stencil"));
		}
		EnsureEncoder();
		for (uint32 Mip = 0; Mip < uint32(Desc.NumMips); ++Mip)
		{
			// Depth-stencil formats copy whole subresources, both aspects
			WGPUTexelCopyTextureInfo From = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
			From.texture = Texture->Texture;
			From.mipLevel = Mip;
			WGPUTexelCopyTextureInfo To = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
			To.texture = Texture->AspectCopy;
			To.mipLevel = Mip;
			const WGPUExtent3D Extent = { uint32(FMath::Max(Desc.Extent.X >> Mip, 1)), uint32(FMath::Max(Desc.Extent.Y >> Mip, 1)), Layers };
			wgpuCommandEncoderCopyTextureToTexture(Exec().Encoder, &From, &To, &Extent);
		}
		Texture->AspectCopyDepthWrites = bDepth ? Texture->DepthWrites : 0;
		Texture->AspectCopyStencilWrites = bDepth ? 0 : Texture->StencilWrites;
	}

	bool DepthAspectCopyView(FWebGPUTexture* Texture, FRHIResource* Bound, const FWebGPUShaderBinding& Binding, bool bStencilView,
		WGPUTextureView& OutView, EWebGPUSampleType& OutType)
	{
		if (GWebGPU.bPerAspectUsage || !Texture || !Bound)
		{
			return false;
		}
		const uint8 Sampled = bStencilView ? StencilAspectBit : DepthAspectBit;
		if (!(Texture->AspectCopiesWanted & Sampled))
		{
			Texture->AspectCopiesWanted |= Sampled;
			GAspectCopiesWantedByName.FindOrAdd(Texture->GetName()) |= Sampled;
		}
		if (!Texture->AspectCopy || !CanCopyAspects(Texture)
			|| (bStencilView ? Texture->AspectCopyStencilWrites != Texture->StencilWrites : Texture->AspectCopyDepthWrites != Texture->DepthWrites))
		{
			return false;   // asked for: the next pass that writes the other aspect makes the copy
		}
		const FRHITextureDesc& Desc = Texture->GetDesc();
		const uint32 Layers = CopyLayers(Desc);
		uint32 FirstMip = 0, NumMips = Desc.NumMips, FirstSlice = 0, NumSlices = Layers;
		if (Bound->GetType() == RRT_ShaderResourceView)
		{
			const FRHIViewDesc::FTextureSRV::FViewInfo Info = static_cast<FRHIShaderResourceView*>(Bound)->GetDesc().Texture.SRV.GetViewInfo(Texture);
			FirstMip = Info.MipRange.First;
			NumMips = Info.MipRange.Num;
			FirstSlice = Info.ArrayRange.First;
			NumSlices = Info.ArrayRange.Num;
		}
		FirstMip = FMath::Min<uint32>(FirstMip, Desc.NumMips - 1);
		NumMips = FMath::Clamp<uint32>(NumMips, 1, Desc.NumMips - FirstMip);
		FirstSlice = FMath::Min<uint32>(FirstSlice, Layers - 1);
		NumSlices = FMath::Clamp<uint32>(NumSlices, 1, Layers - FirstSlice);
		WGPUTextureViewDimension Dimension = ViewDimension(Binding.Dimension);
		if (Dimension != WGPUTextureViewDimension_2D && Dimension != WGPUTextureViewDimension_2DArray)
		{
			return false;   // a cube or volume slot: the slot checks before this bind its stand-in
		}
		const uint64 Key = uint64(FirstMip) | (uint64(NumMips) << 8) | (uint64(FirstSlice) << 16) | (uint64(NumSlices) << 32) | (uint64(Dimension) << 48)
			| (uint64(bStencilView) << 56);
		if (WGPUTextureView* Found = Texture->AspectCopyViews.Find(Key))
		{
			OutView = *Found;
		}
		else
		{
			WGPUTextureViewDescriptor ViewDesc = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
			ViewDesc.format = bStencilView ? WGPUTextureFormat_Stencil8
				: (Texture->Format == WGPUTextureFormat_Depth32FloatStencil8 ? WGPUTextureFormat_Depth32Float : WGPUTextureFormat_Depth24Plus);
			ViewDesc.dimension = Dimension;
			ViewDesc.baseMipLevel = FirstMip;
			ViewDesc.mipLevelCount = NumMips;
			ViewDesc.baseArrayLayer = FirstSlice;
			ViewDesc.arrayLayerCount = Dimension == WGPUTextureViewDimension_2D ? 1 : NumSlices;
			ViewDesc.aspect = bStencilView ? WGPUTextureAspect_StencilOnly : WGPUTextureAspect_DepthOnly;
			OutView = wgpuTextureCreateView(Texture->AspectCopy, &ViewDesc);
			Texture->AspectCopyViews.Add(Key, OutView);
		}
		OutType = bStencilView ? EWebGPUSampleType::Uint : Texture->SampleType;
		return true;
	}
}
