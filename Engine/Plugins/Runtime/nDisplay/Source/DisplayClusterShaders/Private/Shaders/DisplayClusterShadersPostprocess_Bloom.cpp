// Copyright Epic Games, Inc. All Rights Reserved.

#include "Shaders/DisplayClusterShadersPostprocess_Bloom.h"
#include "ShaderParameters/DisplayClusterShaderParameters_Bloom.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "PixelFormat.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"

#include "PostProcess/PostProcessMaterialInputs.h"

namespace UE::DisplayClusterShaders::Private::Bloom
{
	static constexpr int32 GroupSize = 8;

	// The engine weights a Gaussian bloom tap X pixels away by exp(-16.7 (X / R)^2), with R = width * Size * SizeScale * 0.005.
	static constexpr float EngineGaussianExponent = 16.7f;

	// Bloom1..6. A stage whose sigma is under two map texels blurs each view's own image; the others read the shared map.
	static constexpr int32 NumStages = FDisplayClusterShadersBloomState::NumBloomStages;
	static constexpr float MinMapTexelsPerSigma = 2.f;

	// A narrow stage's result sits at the pyramid level where its kernel's minor axis is at least this many texels
	// everywhere in the view, and the apply pass reads it back with a cubic B-spline. Fewer texels would leave more of the
	// kernel to the pyramid's and the reads' own blur, which is only estimated.
	static constexpr float MinNarrowOutputTexelsPerSigma = 1.25f;

	// Most taps on each side of a narrow stage's one dimensional pass, a bound on its cost in very oblique views.
	static constexpr int32 NarrowMaxHalfTaps = 256;

	// A kernel ends sqrt(12) sigmas from its center (BLOOM_CUTOFF_SQ in BloomShaders.usf).
	static constexpr float KernelCutoffSigmas = 3.4641016f;

	// A map blur sits at the map level where its kernel is 1.5 to 3 texels at the center of a face.
	static constexpr float MinBlurTexelsPerSigma = 1.5f;

	// Blur of the map's own filtering (about a quarter texel squared) and of the apply pass's B-spline read (a third).
	static constexpr float MapPrefilterTexelsSq = 0.25f + 1.f / 3.f;

	// Blur of the B-spline upsample (a third of a texel squared) and, on average, of bilinear taps off the grid (a twelfth).
	static constexpr float NarrowUpsampleTexelsSq = 1.f / 3.f;
	static constexpr float NarrowTapTexelsSq = 1.f / 12.f;

	// The stages above the first pyramid level are summed at that level and read back once with a B-spline, which blurs
	// them by a third of a texel squared there. A narrow stage blurs that much less on its own; a wide stage, whose map
	// blur views share, joins the sum only where that adds under this share of its variance.
	static constexpr int32 CoarseLevel = 1;

	// Texels the coarse sum reaches past the view on each side: the B-spline read-back's reach, so it never stops at an edge.
	static constexpr int32 CoarseBorder = 2;
	static constexpr float CoarseUpsamplePixelsSq = NarrowUpsampleTexelsSq * static_cast<float>(1 << (2 * CoarseLevel));
	static constexpr float MaxCoarseWideVarianceShare = 0.01f;

	class FBloomCS : public FGlobalShader
	{
	public:
		FBloomCS() = default;
		FBloomCS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
			: FGlobalShader(Initializer)
		{ }

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsPCPlatform(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GroupSize);
			OutEnvironment.SetDefine(TEXT("COARSE_BORDER"), CoarseBorder);
		}
	};

	/** The engine's bloom threshold, applied to the view's image and to the map before they are blurred. */
	BEGIN_SHADER_PARAMETER_STRUCT(FThresholdParameters, )
		SHADER_PARAMETER(float, BloomThreshold)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, EyeAdaptationBuffer)
	END_SHADER_PARAMETER_STRUCT()

	class FCopyRectCS : public FBloomCS
	{
		DECLARE_GLOBAL_SHADER(FCopyRectCS);
		SHADER_USE_PARAMETER_STRUCT(FCopyRectCS, FBloomCS);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
			SHADER_PARAMETER_STRUCT_INCLUDE(FThresholdParameters, Threshold)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
			SHADER_PARAMETER(FIntPoint, InputRectMin)
			SHADER_PARAMETER(FIntPoint, OutputSize)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutputMip)
		END_SHADER_PARAMETER_STRUCT()
	};
	IMPLEMENT_GLOBAL_SHADER(FCopyRectCS, "/Plugin/nDisplay/Private/BloomShaders.usf", "CopyRectCS", SF_Compute);

	class FDownsampleCS : public FBloomCS
	{
		DECLARE_GLOBAL_SHADER(FDownsampleCS);
		SHADER_USE_PARAMETER_STRUCT(FDownsampleCS, FBloomCS);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float4>, SourceMip)
			SHADER_PARAMETER_SAMPLER(SamplerState, SourceSampler)
			SHADER_PARAMETER(FIntPoint, SourceSize)
			SHADER_PARAMETER(FIntPoint, DestSize)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, DestMip)
		END_SHADER_PARAMETER_STRUCT()
	};
	IMPLEMENT_GLOBAL_SHADER(FDownsampleCS, "/Plugin/nDisplay/Private/BloomShaders.usf", "DownsampleCS", SF_Compute);

	class FMapResampleCS : public FBloomCS
	{
		DECLARE_GLOBAL_SHADER(FMapResampleCS);
		SHADER_USE_PARAMETER_STRUCT(FMapResampleCS, FBloomCS);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_STRUCT_INCLUDE(FThresholdParameters, Threshold)
			SHADER_PARAMETER_RDG_TEXTURE(TextureCube, CaptureTexture)
			SHADER_PARAMETER_SAMPLER(SamplerState, CaptureSampler)
			SHADER_PARAMETER(uint32, CaptureSize)
			SHADER_PARAMETER(uint32, MapSize)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, MapOutput)
		END_SHADER_PARAMETER_STRUCT()
	};
	IMPLEMENT_GLOBAL_SHADER(FMapResampleCS, "/Plugin/nDisplay/Private/BloomShaders.usf", "MapResampleCS", SF_Compute);

	class FMapHistoryCS : public FBloomCS
	{
		DECLARE_GLOBAL_SHADER(FMapHistoryCS);
		SHADER_USE_PARAMETER_STRUCT(FMapHistoryCS, FBloomCS);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(TextureCube, CaptureTexture)
			SHADER_PARAMETER_SAMPLER(SamplerState, CaptureSampler)
			SHADER_PARAMETER(uint32, CaptureSize)
			SHADER_PARAMETER(uint32, MapSize)
			SHADER_PARAMETER(FMatrix44f, WorldToCapture)
			SHADER_PARAMETER(uint32, HistorySlot)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, HistoryOutput)
		END_SHADER_PARAMETER_STRUCT()
	};
	IMPLEMENT_GLOBAL_SHADER(FMapHistoryCS, "/Plugin/nDisplay/Private/BloomShaders.usf", "MapHistoryCS", SF_Compute);

	class FMapPackCS : public FBloomCS
	{
		DECLARE_GLOBAL_SHADER(FMapPackCS);
		SHADER_USE_PARAMETER_STRUCT(FMapPackCS, FBloomCS);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, HistoryTexture)
			SHADER_PARAMETER(uint32, NumHistorySlots)
			SHADER_PARAMETER(uint32, MapSize)
			SHADER_PARAMETER(float, PackScale)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, PackedOutput)
		END_SHADER_PARAMETER_STRUCT()
	};
	IMPLEMENT_GLOBAL_SHADER(FMapPackCS, "/Plugin/nDisplay/Private/BloomShaders.usf", "MapPackCS", SF_Compute);

	class FMapAverageCS : public FBloomCS
	{
		DECLARE_GLOBAL_SHADER(FMapAverageCS);
		SHADER_USE_PARAMETER_STRUCT(FMapAverageCS, FBloomCS);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, HistoryTexture)
			SHADER_PARAMETER(uint32, NumHistorySlots)
			SHADER_PARAMETER(uint32, MapSize)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, MapOutput)
		END_SHADER_PARAMETER_STRUCT()
	};
	IMPLEMENT_GLOBAL_SHADER(FMapAverageCS, "/Plugin/nDisplay/Private/BloomShaders.usf", "MapAverageCS", SF_Compute);

	class FMapUnpackCS : public FBloomCS
	{
		DECLARE_GLOBAL_SHADER(FMapUnpackCS);
		SHADER_USE_PARAMETER_STRUCT(FMapUnpackCS, FBloomCS);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PackedTexture)
			SHADER_PARAMETER(uint32, MapSize)
			SHADER_PARAMETER(float, PackScale)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, MapOutput)
		END_SHADER_PARAMETER_STRUCT()
	};
	IMPLEMENT_GLOBAL_SHADER(FMapUnpackCS, "/Plugin/nDisplay/Private/BloomShaders.usf", "MapUnpackCS", SF_Compute);

	class FCubeDownsampleCS : public FBloomCS
	{
		DECLARE_GLOBAL_SHADER(FCubeDownsampleCS);
		SHADER_USE_PARAMETER_STRUCT(FCubeDownsampleCS, FBloomCS);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE_SRV(TextureCube, SourceCube)
			SHADER_PARAMETER_SAMPLER(SamplerState, SourceSampler)
			SHADER_PARAMETER(uint32, DestCubeSize)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, DestCube)
		END_SHADER_PARAMETER_STRUCT()
	};
	IMPLEMENT_GLOBAL_SHADER(FCubeDownsampleCS, "/Plugin/nDisplay/Private/BloomShaders.usf", "CubeDownsampleCS", SF_Compute);

	class FMapBlurCS : public FBloomCS
	{
		DECLARE_GLOBAL_SHADER(FMapBlurCS);
		SHADER_USE_PARAMETER_STRUCT(FMapBlurCS, FBloomCS);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(TextureCube, MapTexture)
			SHADER_PARAMETER_SAMPLER(SamplerState, MapSampler)
			SHADER_PARAMETER(uint32, MapLevel)
			SHADER_PARAMETER(uint32, BlurSize)
			SHADER_PARAMETER(float, KernelAngle)
			SHADER_PARAMETER(float, PrefilterTexelsSq)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float4>, BlurOutput)
		END_SHADER_PARAMETER_STRUCT()
	};
	IMPLEMENT_GLOBAL_SHADER(FMapBlurCS, "/Plugin/nDisplay/Private/BloomShaders.usf", "MapBlurCS", SF_Compute);

	class FNarrowPassCS : public FBloomCS
	{
		DECLARE_GLOBAL_SHADER(FNarrowPassCS);
		SHADER_USE_PARAMETER_STRUCT(FNarrowPassCS, FBloomCS);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, NarrowSource)
			SHADER_PARAMETER_SAMPLER(SamplerState, NarrowSampler)
			SHADER_PARAMETER(float, NarrowSourceMip)
			SHADER_PARAMETER(FVector2f, NarrowSourceSize)
			SHADER_PARAMETER(uint32, NarrowPassDirection)
			SHADER_PARAMETER(FUintVector2, RectSize)
			SHADER_PARAMETER(FVector4f, ProjParams)
			SHADER_PARAMETER(float, KernelAngle)
			SHADER_PARAMETER(float, PrefilterTexelsSq)
			SHADER_PARAMETER(uint32, OutputLevel)
			SHADER_PARAMETER(FUintVector2, NarrowOutputSize)
			SHADER_PARAMETER(uint32, MaxHalfTaps)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, NarrowOutput)
		END_SHADER_PARAMETER_STRUCT()
	};
	IMPLEMENT_GLOBAL_SHADER(FNarrowPassCS, "/Plugin/nDisplay/Private/BloomShaders.usf", "NarrowPassCS", SF_Compute);

	/** The narrow results and map blurs, their tints and where they lie: what CoarseCS and ApplyCS sum, each for its stages. */
	BEGIN_SHADER_PARAMETER_STRUCT(FStageParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER(FUintVector2, RectSize)
		SHADER_PARAMETER(FVector4f, ProjParams)
		SHADER_PARAMETER(FMatrix44f, ViewDirToWorld)
		SHADER_PARAMETER_ARRAY(FVector4f, KernelTints, [NumStages])
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, NarrowTexture0)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, NarrowTexture1)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, NarrowTexture2)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, NarrowTexture3)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, NarrowTexture4)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, NarrowTexture5)
		SHADER_PARAMETER_SAMPLER(SamplerState, NarrowSampler)
		SHADER_PARAMETER(uint32, NarrowLevels)
		SHADER_PARAMETER_RDG_TEXTURE(TextureCube, BlurTexture0)
		SHADER_PARAMETER_RDG_TEXTURE(TextureCube, BlurTexture1)
		SHADER_PARAMETER_RDG_TEXTURE(TextureCube, BlurTexture2)
		SHADER_PARAMETER_RDG_TEXTURE(TextureCube, BlurTexture3)
		SHADER_PARAMETER_RDG_TEXTURE(TextureCube, BlurTexture4)
		SHADER_PARAMETER_RDG_TEXTURE(TextureCube, BlurTexture5)
		SHADER_PARAMETER_SAMPLER(SamplerState, BlurSampler)
		SHADER_PARAMETER(uint32, NarrowMask)
		SHADER_PARAMETER(uint32, WideMask)
	END_SHADER_PARAMETER_STRUCT()

	class FCoarseCS : public FBloomCS
	{
		DECLARE_GLOBAL_SHADER(FCoarseCS);
		SHADER_USE_PARAMETER_STRUCT(FCoarseCS, FBloomCS);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_STRUCT_INCLUDE(FStageParameters, Stages)
			SHADER_PARAMETER(FUintVector2, CoarseSize)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, CoarseOutput)
		END_SHADER_PARAMETER_STRUCT()
	};
	IMPLEMENT_GLOBAL_SHADER(FCoarseCS, "/Plugin/nDisplay/Private/BloomShaders.usf", "CoarseCS", SF_Compute);

	class FApplyCS : public FBloomCS
	{
		DECLARE_GLOBAL_SHADER(FApplyCS);
		SHADER_USE_PARAMETER_STRUCT(FApplyCS, FBloomCS);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_STRUCT_INCLUDE(FStageParameters, Stages)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
			SHADER_PARAMETER(FIntPoint, InputRectMin)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutputTexture)
			SHADER_PARAMETER(FIntPoint, OutputRectMin)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, CoarseTexture)
			SHADER_PARAMETER(FUintVector2, CoarseSize)
		END_SHADER_PARAMETER_STRUCT()
	};
	IMPLEMENT_GLOBAL_SHADER(FApplyCS, "/Plugin/nDisplay/Private/BloomShaders.usf", "ApplyCS", SF_Compute);

	/** Gaussian sigma of a bloom stage in radians at the center of the ViewPoint's frame. */
	static float GetKernelAngle(const FFinalPostProcessSettings& Settings, const float StageSize, const float LensProjectionM00)
	{
		const float SigmaOverFrameWidth = StageSize * Settings.BloomSizeScale * 0.01f * 0.5f / FMath::Sqrt(2.f * EngineGaussianExponent);
		const float FrameWidthInTangent = 2.f / LensProjectionM00;
		return SigmaOverFrameWidth * FrameWidthInTangent;
	}

	static FVector4f ToVector(const FLinearColor& Color, const float Scale)
	{
		return FVector4f(Color.R * Scale, Color.G * Scale, Color.B * Scale, 0.f);
	}

	/**
	 * The view's eye adaptation buffer, as the renderer's GetEyeAdaptationBuffer (a private header) returns it. The bloom
	 * pass runs before the frame's eye adaptation, so it holds last frame's exposure.
	 */
	static FRDGBufferRef RegisterEyeAdaptationBuffer(FRDGBuilder& GraphBuilder, const FSceneView& View)
	{
		if (View.HasValidEyeAdaptationBuffer())
		{
			return GraphBuilder.RegisterExternalBuffer(View.GetEyeAdaptationBuffer(), ERDGBufferFlags::MultiFrame);
		}
		return GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(FVector4f), FVector4f::One());
	}

	/**
	 * Copies the map into the state with the bloom threshold, builds its mips and blurs it once for each bloom stage in
	 * InMapStageMask. Called by the first view of a frame, and by any later view whose kernel angles or threshold differ;
	 * views with the same settings read the same blurs, made at the exposure of the view that made them.
	 */
	static void BlurMap(FRDGBuilder& GraphBuilder, FGlobalShaderMap* ShaderMap, FRHITexture* InMapCube, const FThresholdParameters& InThreshold, const float (&InStageAngles)[NumStages], const uint32 InMapStageMask, FDisplayClusterShadersBloomState& InOutState, FRDGTextureRef (&OutBlurs)[NumStages])
	{
		FRHISamplerState* PointClamp = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		FRHISamplerState* BilinearClamp = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

		FRDGTextureRef Received = RegisterExternalTexture(GraphBuilder, InMapCube, TEXT("nDisplay.Bloom.ReceivedMap"));
		const int32 MapSize = Received->Desc.Extent.X;
		const int32 MapMips = static_cast<int32>(FMath::FloorLog2(static_cast<uint32>(MapSize))) + 1;

		FRDGTextureRef Map = nullptr;
		if (InOutState.Map.IsValid() && InOutState.Map->GetDesc().Extent.X == MapSize)
		{
			Map = GraphBuilder.RegisterExternalTexture(InOutState.Map);
		}
		else
		{
			Map = GraphBuilder.CreateTexture(
				FRDGTextureDesc::CreateCube(MapSize, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV, MapMips),
				TEXT("nDisplay.Bloom.Map"));
		}

		{
			FMapResampleCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMapResampleCS::FParameters>();
			PassParameters->Threshold = InThreshold;
			PassParameters->CaptureTexture = Received;
			PassParameters->CaptureSampler = PointClamp;
			PassParameters->CaptureSize = static_cast<uint32>(MapSize);
			PassParameters->MapSize = static_cast<uint32>(MapSize);
			PassParameters->MapOutput = GraphBuilder.CreateUAV(FRDGTextureUAVDesc(Map, 0));
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MapCopy %d", MapSize), TShaderMapRef<FMapResampleCS>(ShaderMap), PassParameters,
				FComputeShaderUtils::GetGroupCount(FIntVector(MapSize, MapSize, 6), FIntVector(GroupSize, GroupSize, 1)));
		}

		for (int32 MipIndex = 1; MipIndex < MapMips; ++MipIndex)
		{
			const int32 DestSize = FMath::Max(MapSize >> MipIndex, 1);
			FCubeDownsampleCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCubeDownsampleCS::FParameters>();
			PassParameters->SourceCube = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(Map, MipIndex - 1));
			PassParameters->SourceSampler = BilinearClamp;
			PassParameters->DestCubeSize = static_cast<uint32>(DestSize);
			PassParameters->DestCube = GraphBuilder.CreateUAV(FRDGTextureUAVDesc(Map, MipIndex));
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MapMip %d", MipIndex), TShaderMapRef<FCubeDownsampleCS>(ShaderMap), PassParameters,
				FComputeShaderUtils::GetGroupCount(FIntVector(DestSize, DestSize, 6), FIntVector(GroupSize, GroupSize, 1)));
		}
		GraphBuilder.QueueTextureExtraction(Map, &InOutState.Map);

		for (int32 StageIndex = 0; StageIndex < NumStages; ++StageIndex)
		{
			InOutState.Blurs[StageIndex].SafeRelease();
			if ((InMapStageMask & (1u << StageIndex)) == 0)
			{
				continue;
			}

			// On the grid of the map level of that size; the face texel is about 2 / size radians.
			const float KernelAngle = InStageAngles[StageIndex];
			const int32 BlurSize = FMath::Clamp(static_cast<int32>(FMath::RoundUpToPowerOfTwo(static_cast<uint32>(FMath::CeilToInt(2.f * MinBlurTexelsPerSigma / KernelAngle)))), 4, MapSize);
			const int32 MapLevel = static_cast<int32>(FMath::FloorLog2(static_cast<uint32>(MapSize / BlurSize)));

			FRDGTextureRef Blur = GraphBuilder.CreateTexture(
				FRDGTextureDesc::CreateCube(BlurSize, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
				TEXT("nDisplay.Bloom.MapBlur"));

			FMapBlurCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMapBlurCS::FParameters>();
			PassParameters->MapTexture = Map;
			PassParameters->MapSampler = PointClamp;
			PassParameters->MapLevel = static_cast<uint32>(MapLevel);
			PassParameters->BlurSize = static_cast<uint32>(BlurSize);
			PassParameters->KernelAngle = KernelAngle;
			PassParameters->PrefilterTexelsSq = MapPrefilterTexelsSq;
			PassParameters->BlurOutput = GraphBuilder.CreateUAV(FRDGTextureUAVDesc(Blur, 0));
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MapBlur Bloom%d %d", StageIndex + 1, BlurSize), TShaderMapRef<FMapBlurCS>(ShaderMap), PassParameters,
				FComputeShaderUtils::GetGroupCount(FIntVector(BlurSize, BlurSize, 6), FIntVector(GroupSize, GroupSize, 1)));

			OutBlurs[StageIndex] = Blur;
			GraphBuilder.QueueTextureExtraction(Blur, &InOutState.Blurs[StageIndex]);
		}
	}
}

FScreenPassTexture FDisplayClusterShadersPostprocess_Bloom::AddBloomPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& Inputs, const FDisplayClusterShaderParameters_Bloom& InParameters)
{
	using namespace UE::DisplayClusterShaders::Private::Bloom;

	const FScreenPassTextureSlice SceneColorSlice = Inputs.GetInput(EPostProcessMaterialInput::SceneColor);
	if (!SceneColorSlice.IsValid() || Inputs.OverrideOutput.IsValid() || View.Family == nullptr || InParameters.State == nullptr || InParameters.MapCube == nullptr)
	{
		return Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);
	}

	const FScreenPassTexture SceneColor = FScreenPassTexture::CopyFromSlice(GraphBuilder, SceneColorSlice);
	const FIntRect Rect = SceneColor.ViewRect;
	const FIntPoint RectSize = Rect.Size();
	if (RectSize.X <= 0 || RectSize.Y <= 0)
	{
		return SceneColor;
	}

	FDisplayClusterShadersBloomState& State = *InParameters.State;
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(View.GetShaderPlatform());
	RDG_EVENT_SCOPE(GraphBuilder, "nDisplay.Bloom");

	const FFinalPostProcessSettings& Settings = View.FinalPostProcessSettings;
	const FMatrix& Projection = View.ViewMatrices.GetViewToClipNoAA();
	const float LensProjectionM00 = InParameters.LensProjectionM00 > 0.f ? InParameters.LensProjectionM00 : static_cast<float>(Projection.M[0][0]);
	const FVector4f ProjParams(Projection.M[0][0], Projection.M[1][1], Projection.M[2][0], Projection.M[2][1]);

	const float StageSizes[NumStages] = { Settings.Bloom1Size, Settings.Bloom2Size, Settings.Bloom3Size, Settings.Bloom4Size, Settings.Bloom5Size, Settings.Bloom6Size };
	const FLinearColor StageTints[NumStages] = { Settings.Bloom1Tint, Settings.Bloom2Tint, Settings.Bloom3Tint, Settings.Bloom4Tint, Settings.Bloom5Tint, Settings.Bloom6Tint };
	const int32 MapSize = InParameters.MapCube->GetDesc().Extent.X;
	const float MapTexelAngle = 2.f / static_cast<float>(MapSize);
	float StageAngles[NumStages];
	uint32 MapStageMask = 0;
	for (int32 StageIndex = 0; StageIndex < NumStages; ++StageIndex)
	{
		StageAngles[StageIndex] = FMath::Max(GetKernelAngle(Settings, StageSizes[StageIndex], LensProjectionM00), 1.e-5f);
		if (StageSizes[StageIndex] > UE_SMALL_NUMBER && StageAngles[StageIndex] >= MinMapTexelsPerSigma * MapTexelAngle)
		{
			MapStageMask |= 1u << StageIndex;
		}
	}
	const uint32 NarrowMask = ~MapStageMask & ((1u << NumStages) - 1u);

	// Same scale as the engine's Gaussian bloom, which divides the intensity among its six stages.
	const float TintScale = Settings.BloomIntensity / static_cast<float>(NumStages);

	FThresholdParameters Threshold;
	Threshold.BloomThreshold = Settings.BloomThreshold;
	Threshold.EyeAdaptationBuffer = GraphBuilder.CreateSRV(RegisterEyeAdaptationBuffer(GraphBuilder, View));

	FRHISamplerState* BilinearClamp = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

	// Mip pyramid of the view's image, for the narrow stages.
	const int32 PyramidMips = FMath::Clamp(static_cast<int32>(FMath::FloorLog2(static_cast<uint32>(FMath::Max(RectSize.X, RectSize.Y)))) + 1, 1, 10);
	FRDGTextureRef Pyramid = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(RectSize, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV, PyramidMips),
		TEXT("nDisplay.Bloom.Pyramid"));
	{
		FCopyRectCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCopyRectCS::FParameters>();
		PassParameters->View = View.ViewUniformBuffer;
		PassParameters->Threshold = Threshold;
		PassParameters->InputTexture = SceneColor.Texture;
		PassParameters->InputRectMin = Rect.Min;
		PassParameters->OutputSize = RectSize;
		PassParameters->OutputMip = GraphBuilder.CreateUAV(FRDGTextureUAVDesc(Pyramid, 0));
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("CopyRect %dx%d", RectSize.X, RectSize.Y), TShaderMapRef<FCopyRectCS>(ShaderMap), PassParameters,
			FComputeShaderUtils::GetGroupCount(RectSize, GroupSize));
	}
	{
		FIntPoint SourceSize = RectSize;
		for (int32 MipIndex = 1; MipIndex < PyramidMips; ++MipIndex)
		{
			const FIntPoint DestSize(FMath::Max(SourceSize.X >> 1, 1), FMath::Max(SourceSize.Y >> 1, 1));
			FDownsampleCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FDownsampleCS::FParameters>();
			PassParameters->SourceMip = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(Pyramid, MipIndex - 1));
			PassParameters->SourceSampler = BilinearClamp;
			PassParameters->SourceSize = SourceSize;
			PassParameters->DestSize = DestSize;
			PassParameters->DestMip = GraphBuilder.CreateUAV(FRDGTextureUAVDesc(Pyramid, MipIndex));
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Downsample %d", MipIndex), TShaderMapRef<FDownsampleCS>(ShaderMap), PassParameters,
				FComputeShaderUtils::GetGroupCount(DestSize, GroupSize));
			SourceSize = DestSize;
		}
	}

	// Each narrow stage at the coarsest pyramid level that still gives its kernel's minor axis MinNarrowOutputTexelsPerSigma
	// texels everywhere in the view. The kernel is smallest in pixels at the view's point nearest its principal point.
	FRDGTextureRef NarrowTextures[NumStages] = {};
	uint32 NarrowLevels = 0;
	uint32 CoarseNarrowMask = 0;
	const bool bCanSumCoarse = RectSize.X >= (1 << CoarseLevel) && RectSize.Y >= (1 << CoarseLevel);
	const FVector2f TangentMin((-1.f - ProjParams.Z) / ProjParams.X, (-1.f - ProjParams.W) / ProjParams.Y);
	const FVector2f TangentMax((1.f - ProjParams.Z) / ProjParams.X, (1.f - ProjParams.W) / ProjParams.Y);
	const FVector2f NearestTangent(FMath::Clamp(0.f, TangentMin.X, TangentMax.X), FMath::Clamp(0.f, TangentMin.Y, TangentMax.Y));
	const float MinPixelsPerRadian = 0.5f * FMath::Min(ProjParams.X * RectSize.X, ProjParams.Y * RectSize.Y) * FMath::Sqrt(1.f + NearestTangent.SizeSquared());
	{
		// The kernel is longest in pixels along the line from the principal point at the view's farthest corner, where a
		// radian spans PixelsPerTangent * (1 + tangent^2) pixels.
		const float FarthestTangentSq = FMath::Max(FMath::Square(TangentMin.X), FMath::Square(TangentMax.X)) + FMath::Max(FMath::Square(TangentMin.Y), FMath::Square(TangentMax.Y));
		const float MaxPixelsPerRadian = 0.5f * FMath::Max(FMath::Abs(ProjParams.X) * RectSize.X, FMath::Abs(ProjParams.Y) * RectSize.Y) * (1.f + FarthestTangentSq);

		for (int32 StageIndex = 0; StageIndex < NumStages; ++StageIndex)
		{
			if ((NarrowMask & (1u << StageIndex)) == 0 || StageSizes[StageIndex] <= UE_SMALL_NUMBER)
			{
				continue;
			}

			const float MinorPixels = StageAngles[StageIndex] * MinPixelsPerRadian;
			const int32 Level = FMath::Clamp(FMath::FloorToInt(FMath::Log2(FMath::Max(MinorPixels / MinNarrowOutputTexelsPerSigma, 1.f))), 0, PyramidMips - 1);
			const FIntPoint LevelSize(FMath::Max(RectSize.X >> Level, 1), FMath::Max(RectSize.Y >> Level, 1));

			const int32 HalfTaps = FMath::Clamp(FMath::CeilToInt(KernelCutoffSigmas * StageAngles[StageIndex] * MaxPixelsPerRadian / static_cast<float>(1 << Level)) + 1, 1, NarrowMaxHalfTaps);

			// The [1 3 3 1] cascade blurs by 0.25 (1 - 4^-L) texels squared at level L.
			const float LevelScaleSq = static_cast<float>(1 << (2 * Level));
			const bool bCoarse = bCanSumCoarse && Level > CoarseLevel;
			const float CoarseUpsampleTexelsSq = bCoarse ? CoarseUpsamplePixelsSq / LevelScaleSq : 0.f;
			const float PrefilterTexelsSq = 0.25f * (1.f - 1.f / LevelScaleSq) + (Level > 0 ? NarrowUpsampleTexelsSq : 0.f) + NarrowTapTexelsSq + CoarseUpsampleTexelsSq;

			FRDGTextureRef Across = GraphBuilder.CreateTexture(
				FRDGTextureDesc::Create2D(LevelSize, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
				TEXT("nDisplay.Bloom.NarrowAcross"));
			FRDGTextureRef Narrow = GraphBuilder.CreateTexture(
				FRDGTextureDesc::Create2D(LevelSize, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
				TEXT("nDisplay.Bloom.Narrow"));

			for (uint32 Direction = 0; Direction < 2; ++Direction)
			{
				FNarrowPassCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FNarrowPassCS::FParameters>();
				PassParameters->NarrowSource = Direction == 0 ? Pyramid : Across;
				PassParameters->NarrowSampler = BilinearClamp;
				PassParameters->NarrowSourceMip = Direction == 0 ? static_cast<float>(Level) : 0.f;
				PassParameters->NarrowSourceSize = FVector2f(static_cast<float>(LevelSize.X), static_cast<float>(LevelSize.Y));
				PassParameters->NarrowPassDirection = Direction;
				PassParameters->RectSize = FUintVector2(static_cast<uint32>(RectSize.X), static_cast<uint32>(RectSize.Y));
				PassParameters->ProjParams = ProjParams;
				PassParameters->KernelAngle = StageAngles[StageIndex];
				PassParameters->PrefilterTexelsSq = PrefilterTexelsSq;
				PassParameters->OutputLevel = static_cast<uint32>(Level);
				PassParameters->NarrowOutputSize = FUintVector2(static_cast<uint32>(LevelSize.X), static_cast<uint32>(LevelSize.Y));
				PassParameters->MaxHalfTaps = static_cast<uint32>(HalfTaps);
				PassParameters->NarrowOutput = GraphBuilder.CreateUAV(Direction == 0 ? Across : Narrow);
				FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Narrow Bloom%d %s level %d %dx%d", StageIndex + 1, Direction == 0 ? TEXT("across") : TEXT("along"), Level, LevelSize.X, LevelSize.Y),
					TShaderMapRef<FNarrowPassCS>(ShaderMap), PassParameters, FComputeShaderUtils::GetGroupCount(LevelSize, GroupSize));
			}

			NarrowTextures[StageIndex] = Narrow;
			NarrowLevels |= static_cast<uint32>(Level) << (4 * StageIndex);
			CoarseNarrowMask |= bCoarse ? 1u << StageIndex : 0u;
		}
	}

	// The wide stages, blurred from the map by the first view of a frame and read by every view of it with the same settings.
	// The threshold weights the map at the exposure of the view that copied it; GetLastEyeAdaptationExposure tells views
	// with other exposures apart.
	const float ThresholdExposure = Settings.BloomThreshold > -1.f ? View.GetLastEyeAdaptationExposure() : 0.f;
	bool bSameBlurSettings = State.FrameCounter == View.Family->FrameCounter && State.MapStageMask == MapStageMask && State.BloomThreshold == Settings.BloomThreshold
		&& FMath::IsNearlyEqual(State.ThresholdExposure, ThresholdExposure, 0.01f * FMath::Max(State.ThresholdExposure, ThresholdExposure));
	for (int32 StageIndex = 0; StageIndex < NumStages && bSameBlurSettings; ++StageIndex)
	{
		bSameBlurSettings = State.StageAngles[StageIndex] == StageAngles[StageIndex];
	}

	FRDGTextureRef Blurs[NumStages] = {};
	if (!bSameBlurSettings)
	{
		State.FrameCounter = View.Family->FrameCounter;
		State.MapStageMask = MapStageMask;
		State.BloomThreshold = Settings.BloomThreshold;
		State.ThresholdExposure = ThresholdExposure;
		for (int32 StageIndex = 0; StageIndex < NumStages; ++StageIndex)
		{
			State.StageAngles[StageIndex] = StageAngles[StageIndex];
		}
		BlurMap(GraphBuilder, ShaderMap, InParameters.MapCube, Threshold, StageAngles, MapStageMask, State, Blurs);
	}
	else
	{
		for (int32 StageIndex = 0; StageIndex < NumStages; ++StageIndex)
		{
			if ((MapStageMask & (1u << StageIndex)) != 0 && State.Blurs[StageIndex].IsValid())
			{
				Blurs[StageIndex] = GraphBuilder.RegisterExternalTexture(State.Blurs[StageIndex]);
			}
		}
	}

	FRDGTextureRef Output = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(SceneColor.Texture->Desc.Extent, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable),
		TEXT("nDisplay.Bloom.Output"));
	{
		FRDGTextureRef BlackCube = GSystemTextures.GetCubeBlackDummy(GraphBuilder);
		FRDGTextureRef Black = GSystemTextures.GetBlackDummy(GraphBuilder);
		uint32 WideMask = MapStageMask;
		uint32 AppliedNarrowMask = NarrowMask;
		for (int32 StageIndex = 0; StageIndex < NumStages; ++StageIndex)
		{
			if (!Blurs[StageIndex])
			{
				WideMask &= ~(1u << StageIndex);
				Blurs[StageIndex] = BlackCube;
			}
			if (!NarrowTextures[StageIndex])
			{
				AppliedNarrowMask &= ~(1u << StageIndex);
				NarrowTextures[StageIndex] = Black;
			}
		}

		FStageParameters Stages;
		Stages.View = View.ViewUniformBuffer;
		Stages.RectSize = FUintVector2(static_cast<uint32>(RectSize.X), static_cast<uint32>(RectSize.Y));
		Stages.ProjParams = ProjParams;
		Stages.ViewDirToWorld = FMatrix44f(View.ViewMatrices.GetViewToWorld().RemoveTranslation());
		for (int32 StageIndex = 0; StageIndex < NumStages; ++StageIndex)
		{
			Stages.KernelTints[StageIndex] = ToVector(StageTints[StageIndex], TintScale);
		}
		Stages.NarrowTexture0 = NarrowTextures[0];
		Stages.NarrowTexture1 = NarrowTextures[1];
		Stages.NarrowTexture2 = NarrowTextures[2];
		Stages.NarrowTexture3 = NarrowTextures[3];
		Stages.NarrowTexture4 = NarrowTextures[4];
		Stages.NarrowTexture5 = NarrowTextures[5];
		Stages.NarrowSampler = BilinearClamp;
		Stages.NarrowLevels = NarrowLevels;
		Stages.BlurTexture0 = Blurs[0];
		Stages.BlurTexture1 = Blurs[1];
		Stages.BlurTexture2 = Blurs[2];
		Stages.BlurTexture3 = Blurs[3];
		Stages.BlurTexture4 = Blurs[4];
		Stages.BlurTexture5 = Blurs[5];
		Stages.BlurSampler = BilinearClamp;

		// A wide stage joins the coarse sum where the sum's read-back blurs it by under MaxCoarseWideVarianceShare of its
		// variance, measured where the view's pixels are largest in angle.
		uint32 CoarseWideMask = 0;
		for (int32 StageIndex = 0; StageIndex < NumStages && bCanSumCoarse; ++StageIndex)
		{
			const float SigmaPixels = StageAngles[StageIndex] * MinPixelsPerRadian;
			if ((WideMask & (1u << StageIndex)) != 0 && CoarseUpsamplePixelsSq < MaxCoarseWideVarianceShare * FMath::Square(SigmaPixels))
			{
				CoarseWideMask |= 1u << StageIndex;
			}
		}
		CoarseNarrowMask &= AppliedNarrowMask;

		FRDGTextureRef Coarse = Black;
		FIntPoint CoarseSize = FIntPoint::ZeroValue;
		if ((CoarseNarrowMask | CoarseWideMask) != 0)
		{
			CoarseSize = FIntPoint(FMath::Max(RectSize.X >> CoarseLevel, 1), FMath::Max(RectSize.Y >> CoarseLevel, 1)) + FIntPoint(2 * CoarseBorder);
			Coarse = GraphBuilder.CreateTexture(
				FRDGTextureDesc::Create2D(CoarseSize, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
				TEXT("nDisplay.Bloom.Coarse"));

			FCoarseCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCoarseCS::FParameters>();
			PassParameters->Stages = Stages;
			PassParameters->Stages.NarrowMask = CoarseNarrowMask;
			PassParameters->Stages.WideMask = CoarseWideMask;
			PassParameters->CoarseSize = FUintVector2(static_cast<uint32>(CoarseSize.X), static_cast<uint32>(CoarseSize.Y));
			PassParameters->CoarseOutput = GraphBuilder.CreateUAV(Coarse);
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Coarse %dx%d", CoarseSize.X, CoarseSize.Y), TShaderMapRef<FCoarseCS>(ShaderMap), PassParameters,
				FComputeShaderUtils::GetGroupCount(CoarseSize, GroupSize));
		}

		FApplyCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FApplyCS::FParameters>();
		PassParameters->Stages = Stages;
		PassParameters->Stages.NarrowMask = AppliedNarrowMask & ~CoarseNarrowMask;
		PassParameters->Stages.WideMask = WideMask & ~CoarseWideMask;
		PassParameters->InputTexture = SceneColor.Texture;
		PassParameters->InputRectMin = Rect.Min;
		PassParameters->OutputTexture = GraphBuilder.CreateUAV(Output);
		PassParameters->OutputRectMin = Rect.Min;
		PassParameters->CoarseTexture = Coarse;
		PassParameters->CoarseSize = FUintVector2(static_cast<uint32>(CoarseSize.X), static_cast<uint32>(CoarseSize.Y));
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Apply %dx%d", RectSize.X, RectSize.Y), TShaderMapRef<FApplyCS>(ShaderMap), PassParameters,
			FComputeShaderUtils::GetGroupCount(RectSize, GroupSize));
	}

	return FScreenPassTexture(Output, Rect);
}

void FDisplayClusterShadersPostprocess_Bloom::AddMapHistoryPass(FRDGBuilder& GraphBuilder, FRDGTexture* InCaptureCube, const FMatrix44f& InWorldToCapture, FRDGTexture* InOutHistory, int32 InSlot)
{
	using namespace UE::DisplayClusterShaders::Private::Bloom;

	if (!InCaptureCube || !InOutHistory || InSlot < 0)
	{
		return;
	}

	const int32 MapSize = InOutHistory->Desc.Extent.X;
	FMapHistoryCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMapHistoryCS::FParameters>();
	PassParameters->CaptureTexture = InCaptureCube;
	PassParameters->CaptureSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	PassParameters->CaptureSize = static_cast<uint32>(InCaptureCube->Desc.Extent.X);
	PassParameters->MapSize = static_cast<uint32>(MapSize);
	PassParameters->WorldToCapture = InWorldToCapture;
	PassParameters->HistorySlot = static_cast<uint32>(InSlot);
	PassParameters->HistoryOutput = GraphBuilder.CreateUAV(InOutHistory);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("nDisplay.Bloom.MapHistory %d to %d slot %d", InCaptureCube->Desc.Extent.X, MapSize, InSlot),
		TShaderMapRef<FMapHistoryCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), PassParameters,
		FComputeShaderUtils::GetGroupCount(FIntVector(MapSize, MapSize, 6), FIntVector(GroupSize, GroupSize, 1)));
}

void FDisplayClusterShadersPostprocess_Bloom::AddMapPackPass(FRDGBuilder& GraphBuilder, FRDGTexture* InHistory, int32 InNumSlots, float InTransportScale, FRDGTexture* OutPackedImage)
{
	using namespace UE::DisplayClusterShaders::Private::Bloom;

	if (!InHistory || !OutPackedImage || InNumSlots <= 0)
	{
		return;
	}

	const int32 MapSize = InHistory->Desc.Extent.X;
	FMapPackCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMapPackCS::FParameters>();
	PassParameters->HistoryTexture = InHistory;
	PassParameters->NumHistorySlots = static_cast<uint32>(InNumSlots);
	PassParameters->MapSize = static_cast<uint32>(MapSize);
	PassParameters->PackScale = InTransportScale;
	PassParameters->PackedOutput = GraphBuilder.CreateUAV(OutPackedImage);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("nDisplay.Bloom.MapPack %d, %d frames", MapSize, InNumSlots),
		TShaderMapRef<FMapPackCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), PassParameters,
		FComputeShaderUtils::GetGroupCount(FIntVector(MapSize, MapSize, 6), FIntVector(GroupSize, GroupSize, 1)));
}

void FDisplayClusterShadersPostprocess_Bloom::AddMapAveragePass(FRDGBuilder& GraphBuilder, FRDGTexture* InHistory, int32 InNumSlots, FRDGTexture* OutMapCube)
{
	using namespace UE::DisplayClusterShaders::Private::Bloom;

	if (!InHistory || !OutMapCube || InNumSlots <= 0)
	{
		return;
	}

	const int32 MapSize = OutMapCube->Desc.Extent.X;
	FMapAverageCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMapAverageCS::FParameters>();
	PassParameters->HistoryTexture = InHistory;
	PassParameters->NumHistorySlots = static_cast<uint32>(InNumSlots);
	PassParameters->MapSize = static_cast<uint32>(MapSize);
	PassParameters->MapOutput = GraphBuilder.CreateUAV(FRDGTextureUAVDesc(OutMapCube, 0));
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("nDisplay.Bloom.MapAverage %d, %d frames", MapSize, InNumSlots),
		TShaderMapRef<FMapAverageCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), PassParameters,
		FComputeShaderUtils::GetGroupCount(FIntVector(MapSize, MapSize, 6), FIntVector(GroupSize, GroupSize, 1)));
}

void FDisplayClusterShadersPostprocess_Bloom::AddMapUnpackPass(FRDGBuilder& GraphBuilder, FRDGTexture* InPackedImage, float InTransportScale, FRDGTexture* OutMapCube)
{
	using namespace UE::DisplayClusterShaders::Private::Bloom;

	if (!InPackedImage || !OutMapCube || InTransportScale <= 0.f)
	{
		return;
	}

	const int32 MapSize = OutMapCube->Desc.Extent.X;
	FMapUnpackCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMapUnpackCS::FParameters>();
	PassParameters->PackedTexture = InPackedImage;
	PassParameters->MapSize = static_cast<uint32>(MapSize);
	PassParameters->PackScale = 1.f / InTransportScale;
	PassParameters->MapOutput = GraphBuilder.CreateUAV(FRDGTextureUAVDesc(OutMapCube, 0));
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("nDisplay.Bloom.MapUnpack %d", MapSize),
		TShaderMapRef<FMapUnpackCS>(GetGlobalShaderMap(GMaxRHIFeatureLevel)), PassParameters,
		FComputeShaderUtils::GetGroupCount(FIntVector(MapSize, MapSize, 6), FIntVector(GroupSize, GroupSize, 1)));
}
