// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PostProcess/PostProcessDownsample.h"
#include "PostProcess/PostProcessEyeAdaptation.h"
#include "PixelShaderUtils.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "SceneRendering.h"

namespace
{
const int32 GDownsampleTileSizeX = 8;
const int32 GDownsampleTileSizeY = 8;

BEGIN_SHADER_PARAMETER_STRUCT(FDownsampleParameters, )
	SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, ViewUniformBuffer)
	SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
	SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Output)
	SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, InputTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, InputSampler)
END_SHADER_PARAMETER_STRUCT()

FDownsampleParameters GetDownsampleParameters(const FViewInfo& View, FScreenPassTexture Output, FScreenPassTextureSlice Input, EDownsampleQuality DownsampleMethod)
{
	check(Output.IsValid());
	check(Input.IsValid());

	const FScreenPassTextureViewportParameters InputParameters = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Input));
	const FScreenPassTextureViewportParameters OutputParameters = GetScreenPassTextureViewportParameters(FScreenPassTextureViewport(Output));

	FDownsampleParameters Parameters;
	Parameters.ViewUniformBuffer = View.ViewUniformBuffer;
	Parameters.Input = InputParameters;
	Parameters.Output = OutputParameters;
	Parameters.InputTexture = Input.TextureSRV;
	Parameters.InputSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	return Parameters;
}

class FDownsampleQualityDimension : SHADER_PERMUTATION_ENUM_CLASS("DOWNSAMPLE_QUALITY", EDownsampleQuality);
using FDownsamplePermutationDomain = TShaderPermutationDomain<FDownsampleQualityDimension>;

class FDownsamplePS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FDownsamplePS);
	SHADER_USE_PARAMETER_STRUCT(FDownsamplePS, FGlobalShader);

	using FPermutationDomain = FDownsamplePermutationDomain;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FDownsampleParameters, Common)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return true;
	}
};

IMPLEMENT_GLOBAL_SHADER(FDownsamplePS, "/Engine/Private/PostProcessDownsample.usf", "MainPS", SF_Pixel);

class FDownsampleCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FDownsampleCS);
	SHADER_USE_PARAMETER_STRUCT(FDownsampleCS, FGlobalShader);

	using FPermutationDomain = FDownsamplePermutationDomain;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FDownsampleParameters, Common)
		SHADER_PARAMETER(FScreenTransform, DispatchThreadIdToInputUV)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutComputeTexture0)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutComputeTexture1)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters,OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEX"), GDownsampleTileSizeX);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZEY"), GDownsampleTileSizeY);
	}
};

IMPLEMENT_GLOBAL_SHADER(FDownsampleCS, "/Engine/Private/PostProcessDownsample.usf", "MainCS", SF_Compute);
} //! namespace

FScreenPassTexture AddDownsamplePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FDownsamplePassInputs& Inputs,
	FScreenPassTexture* OutHighQualityDownsampled)
{
	check(Inputs.SceneColor.IsValid());

	const bool bOutputBothQuality = Inputs.Quality == EDownsampleQuality::Both;
	bool bIsComputePass = View.bUseComputePasses;

	if ((Inputs.Flags & EDownsampleFlags::ForceRaster) == EDownsampleFlags::ForceRaster)
	{
		bIsComputePass = false;
	}

	FScreenPassTexture Outputs[2];

	// Construct the output texture to be half resolution (rounded up to even) with an optional format override.
	{
		FScreenPassTextureViewport SceneColorViewport(Inputs.SceneColor);
		FScreenPassTextureViewport DownscaledViewport = GetDownscaledViewport(SceneColorViewport, 2);

		const FRDGTextureDesc& InputDesc = Inputs.SceneColor.TextureSRV->Desc.Texture->Desc;
		const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(
			DownscaledViewport.Extent,
			Inputs.FormatOverride != PF_Unknown ? Inputs.FormatOverride : InputDesc.Format,
			FClearValueBinding::Transparent,
			TexCreate_ShaderResource | GFastVRamConfig.Downsample | (bIsComputePass ? TexCreate_UAV : (TexCreate_RenderTargetable | TexCreate_NoFastClear)));

		if (Inputs.UserSuppliedOutput && Translate(Inputs.UserSuppliedOutput->GetDesc()) == Desc)
		{
			check(!bOutputBothQuality);
			Outputs[0].Texture = GraphBuilder.RegisterExternalTexture(Inputs.UserSuppliedOutput, Inputs.Name);
		}
		else
		{
			Outputs[0].Texture = GraphBuilder.CreateTexture(Desc, Inputs.Name);
		}
		Outputs[0].ViewRect = DownscaledViewport.Rect;
		Outputs[0].UpdateVisualizeTextureExtent();

		if (bOutputBothQuality)
		{
			Outputs[1].Texture = GraphBuilder.CreateTexture(Desc, Inputs.HighQualityOutputName);
			Outputs[1].ViewRect = DownscaledViewport.Rect;
			Outputs[1].UpdateVisualizeTextureExtent();
		}
	}

	if (bIsComputePass)
	{
		AddDownsampleComputePass(GraphBuilder, View, Inputs.SceneColor, MakeConstArrayView(Outputs, bOutputBothQuality ? 2 : 1), Inputs.Quality, ERDGPassFlags::Compute);
	}
	else
	{
		FDownsamplePermutationDomain PermutationVector;
		PermutationVector.Set<FDownsampleQualityDimension>(Inputs.Quality);

		FDownsamplePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FDownsamplePS::FParameters>();
		PassParameters->Common = GetDownsampleParameters(View, Outputs[0], Inputs.SceneColor, Inputs.Quality);
		PassParameters->RenderTargets[0] = FRenderTargetBinding(Outputs[0].Texture, ERenderTargetLoadAction::ENoAction);
		if (bOutputBothQuality)
		{
			PassParameters->RenderTargets[1] = FRenderTargetBinding(Outputs[1].Texture, ERenderTargetLoadAction::ENoAction);
		}

		TShaderMapRef<FDownsamplePS> PixelShader(View.ShaderMap, PermutationVector);
		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			View.ShaderMap,
			RDG_EVENT_NAME("Downsample(%s Quality=%s PS) %dx%d -> %dx%d",
				Outputs[0].Texture->Name,
				bOutputBothQuality ? TEXT("Both") : (Inputs.Quality == EDownsampleQuality::High ? TEXT("High") : TEXT("Bilinear")),
				Inputs.SceneColor.ViewRect.Width(), Inputs.SceneColor.ViewRect.Height(),
				Outputs[0].ViewRect.Width(), Outputs[0].ViewRect.Height()),
			PixelShader,
			PassParameters,
			Outputs[0].ViewRect);
	}

	if (bOutputBothQuality)
	{
		check(OutHighQualityDownsampled);
		*OutHighQualityDownsampled = MoveTemp(Outputs[1]);
	}

	return MoveTemp(Outputs[0]);
}

void AddDownsampleComputePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTextureSlice Input, TConstArrayView<FScreenPassTexture> Outputs, EDownsampleQuality Quality, ERDGPassFlags PassFlags)
{
	check(PassFlags == ERDGPassFlags::Compute || PassFlags == ERDGPassFlags::AsyncCompute);
	check(Outputs.Num() == (Quality == EDownsampleQuality::Both ? 2 : 1));
	check(Outputs.Num() < 2 || FScreenPassTextureViewport(Outputs[0]) == FScreenPassTextureViewport(Outputs[1]));

	FDownsampleCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FDownsampleCS::FParameters>();
	PassParameters->Common = GetDownsampleParameters(View, Outputs[0], Input, Quality);
	PassParameters->DispatchThreadIdToInputUV = ((FScreenTransform::Identity + 0.5f) / Outputs[0].ViewRect.Size()) * FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Input), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
	PassParameters->OutComputeTexture0 = GraphBuilder.CreateUAV(Outputs[0].Texture);
	PassParameters->OutComputeTexture1 = Quality == EDownsampleQuality::Both ? GraphBuilder.CreateUAV(Outputs[1].Texture) : nullptr;

	FDownsamplePermutationDomain PermutationVector;
	PermutationVector.Set<FDownsampleQualityDimension>(Quality);

	TShaderMapRef<FDownsampleCS> ComputeShader(View.ShaderMap, PermutationVector);
	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("Downsample(%s Quality=%s CS) %dx%d -> %dx%d",
			Outputs[0].Texture->Name,
			Quality == EDownsampleQuality::Both ? TEXT("Both") : (Quality == EDownsampleQuality::High ? TEXT("High") : TEXT("Bilinear")),
			Input.ViewRect.Width(), Input.ViewRect.Height(),
			Outputs[0].ViewRect.Width(), Outputs[0].ViewRect.Height()),
		PassFlags,
		ComputeShader,
		PassParameters,
		FComputeShaderUtils::GetGroupCount(Outputs[0].ViewRect.Size(), FIntPoint(GDownsampleTileSizeX, GDownsampleTileSizeY)));
}

void AddDownsampleComputePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTextureSlice Input, FScreenPassTexture Output, EDownsampleQuality Quality, ERDGPassFlags PassFlags)
{
	return AddDownsampleComputePass(GraphBuilder, View, Input, MakeConstArrayView(&Output, 1), Quality, PassFlags);
}

void AddDownsampleComputePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FScreenPassTexture Input, FScreenPassTexture Output, EDownsampleQuality Quality, ERDGPassFlags PassFlags)
{
	return AddDownsampleComputePass(GraphBuilder, View, FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, Input), Output, Quality, PassFlags);
}

void FTextureDownsampleChain::Init(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FEyeAdaptationParameters& EyeAdaptationParameters,
	FScreenPassTextureSlice InputTexture,
	EDownsampleQuality MainDownsampleQuality,
	uint32 StageCount,
	uint32 SecondaryStageCount,
	bool bLogLumaInAlpha,
	const TCHAR* TextureName,
	uint32 InputResolutionExponent)
{
	check(InputTexture.IsValid());
	check(MainDownsampleQuality != EDownsampleQuality::Both);

	RDG_EVENT_SCOPE(GraphBuilder, "TextureDownsampleChain");

#if !UE_BUILD_SHIPPING
	checkf(IsInRenderingThread(), TEXT("Potential race condition accessing DebugNames?"));
	static TSet<FString> DebugNames;
#endif

	SecondaryStageCount = FMath::Min(SecondaryStageCount, StageCount);
	Textures.SetNum(StageCount);
	SecondaryTextures.SetNum(StageCount);

	// The first stage is the input.
	Textures[0] = InputTexture;

	auto GetMainTexture = [this, MainDownsampleQuality, SecondaryStageCount](uint32 StageIndex) -> FScreenPassTextureSlice&
	{
		if (StageIndex == 0)
		{
			return Textures[0];
		}

		return StageIndex < SecondaryStageCount && MainDownsampleQuality == EDownsampleQuality::High ? SecondaryTextures[StageIndex] : Textures[StageIndex];
	};

	for (uint32 StageIndex = 1; StageIndex < StageCount; StageIndex++)
	{
		const uint32 PreviousStageIndex = StageIndex - 1;
		const bool bOutputBothQuality = StageIndex < SecondaryStageCount;
		const bool bSinglePass = bOutputBothQuality && StageIndex == 1;

		const TCHAR* DebugNamePtr = bOutputBothQuality ? TEXT("DownsampledTextureLowQuality") : TEXT("DownsampledTexture");
		const TCHAR* DebugHighQualityOutputNamePtr = TEXT("DownsampledTextureHighQuality");
#if !UE_BUILD_SHIPPING
		const TCHAR* TextureNamePtr = TextureName ? TextureName : InputTexture.TextureSRV->Desc.Texture->Name;
		const uint32 DownsampleFactor = 1u << (StageIndex + InputResolutionExponent);
		const FString TextureDebugName = FString::Printf(TEXT("%s(1/%u%s)"), TextureNamePtr, DownsampleFactor, bOutputBothQuality ? TEXT(",LowQuality") : TEXT(""));
		DebugNamePtr = *DebugNames.FindOrAdd(TextureDebugName);
		if (bOutputBothQuality)
		{
			const FString HighQualityOutputDebugName = FString::Printf(TEXT("%s(1/%u,HighQuality)"), TextureNamePtr, DownsampleFactor);
			DebugHighQualityOutputNamePtr = *DebugNames.FindOrAdd(HighQualityOutputDebugName);
		}
#endif

		FDownsamplePassInputs PassInputs;
		PassInputs.Name = DebugNamePtr;
		PassInputs.HighQualityOutputName = DebugHighQualityOutputNamePtr;

		FScreenPassTexture HighQualityDownsampled;

		if (bOutputBothQuality)
		{
			if (bSinglePass)
			{
				PassInputs.SceneColor = Textures[PreviousStageIndex];
				PassInputs.Quality = EDownsampleQuality::Both;
			}
			else
			{
				PassInputs.SceneColor = Textures[PreviousStageIndex];
				PassInputs.Quality = EDownsampleQuality::Low;

				FDownsamplePassInputs HighQualityPassInputs;
				HighQualityPassInputs.Name = DebugHighQualityOutputNamePtr;
				HighQualityPassInputs.SceneColor = SecondaryTextures[PreviousStageIndex];
				HighQualityPassInputs.Quality = EDownsampleQuality::High;

				HighQualityDownsampled = AddDownsamplePass(GraphBuilder, View, HighQualityPassInputs);
			}
		}
		else
		{
			PassInputs.SceneColor = GetMainTexture(PreviousStageIndex);
			PassInputs.Quality = MainDownsampleQuality;
		}

		Textures[StageIndex] = FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, AddDownsamplePass(GraphBuilder, View, PassInputs, bSinglePass ? &HighQualityDownsampled : nullptr));
		SecondaryTextures[StageIndex] = FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, HighQualityDownsampled);

		if (bLogLumaInAlpha)
		{
			bLogLumaInAlpha = false;

			FScreenPassTextureSlice& MainTexture = GetMainTexture(StageIndex);
			MainTexture = FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, AddBasicEyeAdaptationSetupPass(GraphBuilder, View, EyeAdaptationParameters, FScreenPassTexture(MainTexture)));
		}
	}

	if (MainDownsampleQuality == EDownsampleQuality::High)
	{
		for (uint32 StageIndex = 1; StageIndex < SecondaryStageCount; ++StageIndex)
		{
			Swap(Textures[StageIndex], SecondaryTextures[StageIndex]);
		}
	}

	bInitialized = true;
}

void FTextureDownsampleChain::Init(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FEyeAdaptationParameters& EyeAdaptationParameters,
	FScreenPassTextureSlice InputTexture,
	EDownsampleQuality DownsampleQuality,
	uint32 StageCount,
	bool bLogLumaInAlpha,
	const TCHAR* TextureName,
	uint32 InputResolutionExponent)
{
	Init(GraphBuilder, View, EyeAdaptationParameters, InputTexture, DownsampleQuality, StageCount, 0 /*SecondaryStageCount*/, bLogLumaInAlpha, TextureName, InputResolutionExponent);
}