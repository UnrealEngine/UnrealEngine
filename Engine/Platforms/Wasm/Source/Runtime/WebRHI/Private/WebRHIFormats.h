// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "WebRHIDevice.h"
#include "WebShaderCode.h"
#include "PixelFormat.h"
#include "RHIDefinitions.h"

struct FWebFormatInfo
{
	WGPUTextureFormat Format = WGPUTextureFormat_Undefined;
	WGPUTextureFormat SrgbFormat = WGPUTextureFormat_Undefined;
	EWebTexelFormat Texel = EWebTexelFormat::Unknown;
	EWebTextureSampleType SampleType = EWebTextureSampleType::None;
	// UE::WebShaderCode::MakeTypedBufferFormat, or 0 when the format cannot back a typed buffer view
	uint32 TypedBufferCode = 0;
	// Bytes per element of a typed buffer view
	uint32 TypedBufferStride = 0;
	bool bDepth = false;
	bool bStencil = false;
	bool bRenderable = false;
	bool bBlendable = false;
	bool bStorage = false;
	bool bReadWriteStorage = false;
	bool bCompressed = false;
	// Typed-buffer stores of narrower than 32-bit components are read-modify-write of a shared word, so not offered for UAVs
	bool bTypedBufferStore = false;
};

namespace UE::WebRHI
{
	void InitPixelFormats(const FWebRHIDevice& Device);
	const FWebFormatInfo& GetFormatInfo(EPixelFormat Format);

	// WebGPU has 1x and 4x MSAA only; any multisampled count maps to 4
	inline uint32 ToSampleCount(uint32 NumSamples)
	{
		return NumSamples > 1 ? 4u : 1u;
	}

	WGPUTextureFormat GetTextureFormat(EPixelFormat Format, bool bSRGB);
	EWebTexelFormat GetTexelFormat(WGPUTextureFormat Format);
	WGPUTextureFormat GetTextureFormat(EWebTexelFormat Texel);
	WGPUVertexFormat GetVertexFormat(EVertexElementType Type);
	EWebTextureSampleType GetNaturalSampleType(WGPUTextureFormat Format, bool bStencilAspect);
	uint32 GetBytesPerBlock(WGPUTextureFormat Format);
	FIntPoint GetBlockSize(WGPUTextureFormat Format);
	// WebGPU cannot copy depth24plus between a texture and a buffer; true for those formats, logged once
	bool SkipDepth24PlusBufferCopy(WGPUTextureFormat Format);

	bool IsBlendable(WGPUTextureFormat Format, const FWebRHIDevice& Device);

	// Encodes a clear value as one texel (or typed-buffer element) of Format; false when the format has no encoding here
	bool EncodeTexel(EPixelFormat Format, const FVector4f& FloatValue, const FUintVector4& UintValue, bool bFloat, TArray<uint8, TInlineAllocator<16>>& OutTexel);
}
