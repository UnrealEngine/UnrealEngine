// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ScreenPass.h"

class FEyeAdaptationParameters;

enum class EDownsampleFlags : uint8
{
	None = 0,

	// Forces the downsample pass to run on the raster pipeline, regardless of view settings.
	ForceRaster = 0x1
};
ENUM_CLASS_FLAGS(EDownsampleFlags);

enum class EDownsampleQuality : uint8
{
	// Single filtered sample (2x2 tap).
	Low,

	// Four filtered samples (4x4 tap).
	High,

	Both,

	MAX
};

// The set of inputs needed to add a downsample pass to RDG.
struct FDownsamplePassInputs
{
	FDownsamplePassInputs() = default;

	// Friendly name of the pass. Used for logging and profiling.
	const TCHAR* Name = nullptr;
	const TCHAR* HighQualityOutputName = nullptr;

	// Optional user supplied output buffer. Must not be used with EDownsampleQuality::Both.
	IPooledRenderTarget* UserSuppliedOutput = nullptr;

	// Input scene color RDG texture / view rect. Must not be null.
	FScreenPassTextureSlice SceneColor;

	// The downsample method to use.
	EDownsampleQuality Quality = EDownsampleQuality::Low;

	// Flags to control how the downsample pass is run.
	EDownsampleFlags Flags = EDownsampleFlags::None;

	// The format to use for the output texture (if unknown, the input format is used).
	EPixelFormat FormatOverride = PF_Unknown;
};

// When quality is both, returned texture is low quality filtered and OutHighQualityDownsampled which must be valid is high quality filtered
FScreenPassTexture AddDownsamplePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FDownsamplePassInputs& Inputs, FScreenPassTexture* OutHighQualityDownsampled = nullptr);

void AddDownsampleComputePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTexture Input, FScreenPassTexture Output, EDownsampleQuality Quality, ERDGPassFlags PassFlags);
void AddDownsampleComputePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTextureSlice Input, FScreenPassTexture Output, EDownsampleQuality Quality, ERDGPassFlags PassFlags);
void AddDownsampleComputePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTextureSlice Input, TConstArrayView<FScreenPassTexture> Outputs, EDownsampleQuality Quality, ERDGPassFlags PassFlags);


class FTextureDownsampleChain
{
public:
	FTextureDownsampleChain() = default;

	// Output both quality up to SecondaryStageCount
	void Init(
		FRDGBuilder& GraphBuilder,
		const FViewInfo& View,
		const FEyeAdaptationParameters& EyeAdaptationParameters,
		FScreenPassTextureSlice InputTexture,
		EDownsampleQuality MainDownsampleQuality,
		uint32 StageCount,
		uint32 SecondaryStageCount,
		bool bLogLumaInAlpha,
		const TCHAR* TextureName,
		uint32 InputResolutionExponent);

	void Init(
		FRDGBuilder& GraphBuilder,
		const FViewInfo& View,
		const FEyeAdaptationParameters& EyeAdaptationParameters,
		FScreenPassTextureSlice InputTexture,
		EDownsampleQuality DownsampleQuality,
		uint32 StageCount,
		bool bLogLumaInAlpha,
		const TCHAR* TextureName = nullptr,
		uint32 InputResolutionExponent = 0);

	bool IsInitialized() const
	{
		return bInitialized;
	}

	FScreenPassTextureSlice GetTexture(uint32 StageIndex) const
	{
		return Textures[StageIndex];
	}

	FScreenPassTextureSlice GetSecondaryTexture(uint32 StageIndex) const
	{
		check(SecondaryTextures[StageIndex].IsValid());
		return SecondaryTextures[StageIndex];
	}

	FScreenPassTextureSlice GetFirstTexture() const
	{
		return Textures[0];
	}

	FScreenPassTextureSlice GetLastTexture() const
	{
		return Textures.Last();
	}

	uint32 GetStageCount() const
	{
		return Textures.Num();
	}

private:
	TArray<FScreenPassTextureSlice> Textures;
	TArray<FScreenPassTextureSlice> SecondaryTextures;
	bool bInitialized = false;
};