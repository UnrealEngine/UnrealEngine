// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaLights.h"
#include "MegaLightsInternal.h"
#include "MegaLightsVisualizationData.h"
#include "PixelShaderUtils.h"

static TAutoConsoleVariable<int32> CVarMegaLightsDebugTileClassification(
	TEXT("r.MegaLights.Debug.TileClassification"),
	0,
	TEXT("Whether to visualize tile classification.")
	TEXT("0 - Disable\n")
	TEXT("1 - Visualize tiles\n")
	TEXT("2 - Visualize downsampled tiles"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMegaLightsDebugVisualizeLightComplexity(
	TEXT("r.MegaLights.Debug.VisualizeLightComplexity"),
	0,
	TEXT("Whether to visualize light complexity. 1 - opaque, 2 - hair strands."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMegaLightsDebugVisualizeLightComplexityMaxLightsToDisplay(
	TEXT("r.MegaLights.Debug.VisualizeLightComplexity.MaxLightsToDisplay"),
	32,
	TEXT("Maximum number of lights to display on screen."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarMegaLightsDebugVisualizeLightComplexityMaxLightSamplingCost(
	TEXT("r.MegaLights.Debug.VisualizeLightComplexity.MaxLightSamplingCost"),
	32.0f,
	TEXT("Light sampling cost normalization factor. The normalized cost is used to colorize pixels in the heatmap view."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMegaLightsDebugVisualizeLightComplexityFreeze(
	TEXT("r.MegaLights.Debug.VisualizeLightComplexity.Freeze"),
	0,
	TEXT("Whether to freeze the visualization."),
	ECVF_RenderThreadSafe
);

int32 GMegaLightsDebugVisualizeLightComplexityDump = 0;
static FAutoConsoleCommand CmdMegaLightsDebugVisualizeLightComplexityDump(
	TEXT("r.MegaLights.Debug.VisualizeLightComplexity.Dump"),
	TEXT("Dump the list of visualized lights to log."),
	FConsoleCommandDelegate::CreateLambda([]()
		{
			GMegaLightsDebugVisualizeLightComplexityDump = 1;
		})
);

namespace MegaLights
{
	int32 GetDebugTileClassificationMode()
	{
		return CVarMegaLightsDebugTileClassification.GetValueOnRenderThread();
	}

	bool ShouldVisualizeLightComplexity(const FViewInfo& View, EMegaLightsInput InputType)
	{
		const FMegaLightsVisualizationData& VisualizationData = GetMegaLightsVisualizationData();
		const FMegaLightsVisualizationData::EModeID ModeID = View.Family && View.Family->EngineShowFlags.VisualizeMegaLights ?
			VisualizationData.GetModeID(View.CurrentMegaLightsVisualizationMode) :
			FMegaLightsVisualizationData::EModeID::Invalid;

		int32 Target;
		switch (ModeID)
		{
		case FMegaLightsVisualizationData::EModeID::LightComplexity_Opaque:
			Target = 0;
			break;
		case FMegaLightsVisualizationData::EModeID::LightCompleixty_HairStrands:
			Target = 1;
			break;
		default:
			Target = FMath::Clamp(CVarMegaLightsDebugVisualizeLightComplexity.GetValueOnRenderThread(), 0, 2) - 1;
			break;
		}

		return InputType == EMegaLightsInput::Count ? Target >= 0 : (int32)InputType == Target;
	}

	bool IsUsingLightNames(const FViewInfo& View)
	{
		return ShouldVisualizeLightComplexity(View, EMegaLightsInput::Count);
	}

	bool IsVisualizeLightComplexityFrozen()
	{
		return CVarMegaLightsDebugVisualizeLightComplexityFreeze.GetValueOnRenderThread() != 0;
	}

	bool ShouldShowLightSamplingCostHeatmap(const FViewInfo& View, EMegaLightsInput InputType)
	{
		return ShouldVisualizeLightComplexity(View, InputType)
			&& !IsVisualizeLightComplexityFrozen()
			&& CVarMegaLightsDebugVisualizeLightComplexityMaxLightSamplingCost.GetValueOnRenderThread() > 0.0f;
	}

	bool ShouldAddVisualizeLightComplexityPostProcessingPass(const FViewInfo& View, const FLumenSceneFrameTemporaries& LumenFrameTemporaries)
	{
		return View.Family
			&& IsEnabled(*View.Family)
			&& ShouldShowLightSamplingCostHeatmap(View, EMegaLightsInput::Count)
			&& LumenFrameTemporaries.MegaLightsLightSamplingCostEstimate.GetRenderTarget() != nullptr;
	}
}

class FMegaLightsDebugCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FMegaLightsDebugCS)
	SHADER_USE_PARAMETER_STRUCT(FMegaLightsDebugCS, FGlobalShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		RDG_BUFFER_ACCESS(IndirectArgs, ERHIAccess::IndirectArgs)
		SHADER_PARAMETER_STRUCT_INCLUDE(FMegaLightsParameters, MegaLightsParameters)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, TileAllocator)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, TileData)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, DownsampledTileAllocator)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, DownsampledTileData)
		SHADER_PARAMETER(uint32, DebugTileClassificationMode)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetGroupSize()
	{
		return 64;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return MegaLights::ShouldCompileShaders(Parameters.Platform);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return EShaderPermutationPrecacheRequest::NotPrecached;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		MegaLights::ModifyCompilationEnvironment(Parameters.Platform, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GetGroupSize());
	}
};

IMPLEMENT_GLOBAL_SHADER(FMegaLightsDebugCS, "/Engine/Private/MegaLights/MegaLightsDebug.usf", "MegaLightsDebugCS", SF_Compute);

class FMegaLightsSortLightsForDisplayCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FMegaLightsSortLightsForDisplayCS)
	SHADER_USE_PARAMETER_STRUCT(FMegaLightsSortLightsForDisplayCS, FGlobalShader)

		class FInputType : SHADER_PERMUTATION_INT("INPUT_TYPE", int32(EMegaLightsInput::Count));
	class FHasLightVisibilityHistory : SHADER_PERMUTATION_BOOL("HAS_LIGHT_VISIBILITY_HISTORY");
	using FPermutationDomain = TShaderPermutationDomain<FInputType, FHasLightVisibilityHistory>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FMegaLightsParameters, MegaLightsParameters)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWSortedLightInfo)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, PackedPixelDataTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, EncodedReprojectionVectorTexture)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, VisibleLightHashHistory)
		SHADER_PARAMETER(FVector4f, HistoryScreenPositionScaleBias)
		SHADER_PARAMETER(FVector4f, HistoryGatherUVMinMax)
		SHADER_PARAMETER(FVector4f, HistoryBufferSizeAndInvSize)
		SHADER_PARAMETER(FIntPoint, HistoryVisibleLightHashViewMinInTiles)
		SHADER_PARAMETER(FIntPoint, HistoryVisibleLightHashViewSizeInTiles)
		SHADER_PARAMETER(float, TransmissionSampleWeight)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetGroupSize()
	{
		return 512;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return MegaLights::ShouldCompileShaders(Parameters.Platform);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return EShaderPermutationPrecacheRequest::NotPrecached;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		MegaLights::ModifyCompilationEnvironment(Parameters.Platform, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GetGroupSize());
		OutEnvironment.CompilerFlags.Add(CFLAG_WaveOperations);
	}
};

IMPLEMENT_GLOBAL_SHADER(FMegaLightsSortLightsForDisplayCS, "/Engine/Private/MegaLights/MegaLightsLightComplexity.usf", "MegaLightsSortLightsForDisplayCS", SF_Compute);

class FMegaLightsIntersectDisplayedLightsCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FMegaLightsIntersectDisplayedLightsCS)
	SHADER_USE_PARAMETER_STRUCT(FMegaLightsIntersectDisplayedLightsCS, FGlobalShader)

		using FPermutationDomain = TShaderPermutationDomain<>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FMegaLightsParameters, MegaLightsParameters)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, FrozenLightData)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWSelectedLightIndex)
		SHADER_PARAMETER(uint32, MaxNumLightsToDisplay)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetGroupSize()
	{
		return 64;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return MegaLights::ShouldCompileShaders(Parameters.Platform);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return EShaderPermutationPrecacheRequest::NotPrecached;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		MegaLights::ModifyCompilationEnvironment(Parameters.Platform, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GetGroupSize());
		OutEnvironment.CompilerFlags.Add(CFLAG_WaveOperations);
	}
};

IMPLEMENT_GLOBAL_SHADER(FMegaLightsIntersectDisplayedLightsCS, "/Engine/Private/MegaLights/MegaLightsLightComplexity.usf", "MegaLightsIntersectDisplayedLightsCS", SF_Compute);

class FMegaLightsDisplayLightsCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FMegaLightsDisplayLightsCS)
	SHADER_USE_PARAMETER_STRUCT(FMegaLightsDisplayLightsCS, FGlobalShader)

		class FInputType : SHADER_PERMUTATION_INT("INPUT_TYPE", int32(EMegaLightsInput::Count));
	using FPermutationDomain = TShaderPermutationDomain<FInputType>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FMegaLightsParameters, MegaLightsParameters)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, RWFrozenLightData)
		SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, FrozenLightData)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SortedLightInfo)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SelectedLightIndexBuffer)
		SHADER_PARAMETER(uint32, MaxNumLightsToDisplay)
		SHADER_PARAMETER(int32, bOutputFrozenLightData)
		SHADER_PARAMETER(int32, bUseFrozenLightData)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetGroupSize()
	{
		return 64;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return MegaLights::ShouldCompileShaders(Parameters.Platform);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return EShaderPermutationPrecacheRequest::NotPrecached;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		MegaLights::ModifyCompilationEnvironment(Parameters.Platform, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GetGroupSize());
		OutEnvironment.CompilerFlags.Add(CFLAG_WaveOperations);
	}
};

IMPLEMENT_GLOBAL_SHADER(FMegaLightsDisplayLightsCS, "/Engine/Private/MegaLights/MegaLightsLightComplexity.usf", "MegaLightsDisplayLightsCS", SF_Compute);

class FMegaLightsEstimateLightSamplingCostCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FMegaLightsEstimateLightSamplingCostCS)
	SHADER_USE_PARAMETER_STRUCT(FMegaLightsEstimateLightSamplingCostCS, FGlobalShader)

		class FInputType : SHADER_PERMUTATION_INT("INPUT_TYPE", int32(EMegaLightsInput::Count));
	using FPermutationDomain = TShaderPermutationDomain<FInputType>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FMegaLightsParameters, MegaLightsParameters)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWLightSamplingCostEstimate)
		SHADER_PARAMETER(int32, bUseHairComplexTransmittance)
	END_SHADER_PARAMETER_STRUCT()

	static int32 GetGroupSize()
	{
		return 8;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return MegaLights::ShouldCompileShaders(Parameters.Platform);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return EShaderPermutationPrecacheRequest::NotPrecached;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		MegaLights::ModifyCompilationEnvironment(Parameters.Platform, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), GetGroupSize());
	}
};

IMPLEMENT_GLOBAL_SHADER(FMegaLightsEstimateLightSamplingCostCS, "/Engine/Private/MegaLights/MegaLightsLightComplexity.usf", "MegaLightsEstimateLightSamplingCostCS", SF_Compute);

class FMegaLightsPostProcessVisualizePS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FMegaLightsPostProcessVisualizePS)
	SHADER_USE_PARAMETER_STRUCT(FMegaLightsPostProcessVisualizePS, FGlobalShader)

		using FPermutationDomain = TShaderPermutationDomain<>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, ViewUniformBuffer)
		SHADER_PARAMETER_STRUCT_INCLUDE(ShaderPrint::FShaderParameters, ShaderPrintUniformBuffer)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputSceneColor)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, LightSamplingCostEstimateTexture)
		SHADER_PARAMETER(FScreenTransform, OutputToInputPixelPos)
		SHADER_PARAMETER(float, MaxLightSamplingCost)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static FPermutationDomain RemapPermutation(FPermutationDomain PermutationVector)
	{
		return PermutationVector;
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return MegaLights::ShouldCompileShaders(Parameters.Platform);
	}

	static EShaderPermutationPrecacheRequest ShouldPrecachePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return EShaderPermutationPrecacheRequest::NotPrecached;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		ShaderPrint::ModifyCompilationEnvironment(Parameters.Platform, OutEnvironment);
	}
};

IMPLEMENT_GLOBAL_SHADER(FMegaLightsPostProcessVisualizePS, "/Engine/Private/MegaLights/MegaLightsLightComplexity.usf", "MegaLightsPostProcessVisualizePS", SF_Pixel);

static void ProcessDumpLightDataReadback(TConstArrayView<uint8> FrozenLightData, uint32 LightNameDwords)
{
	// Keep in-sync with MegaLightsLightComplexity.usf
	const uint32 GlobalFrozenDataBytes = 11 * sizeof(uint32);
	const uint32 LightFrozenDataNoNameDwords = 5;
	const uint32 LightFrozenDataBytes = (LightFrozenDataNoNameDwords + LightNameDwords) * sizeof(uint32);
	const uint8* ReadPtr = FrozenLightData.GetData();

	const uint32 NumLights = *(const uint32*)ReadPtr;
	ReadPtr += sizeof(uint32);

	check(GlobalFrozenDataBytes + NumLights * LightFrozenDataBytes <= (uint32)FrozenLightData.Num());

	const float LightTargetPDFSum = *(const float*)ReadPtr;
	ReadPtr += sizeof(float);
	// Skip pixel translated world position (3 dwords)
	ReadPtr += sizeof(FVector3f);
	const FVector3f PreViewTranslationLow = *(const FVector3f*)ReadPtr;
	ReadPtr += sizeof(FVector3f);
	const FVector3f PreViewTranslationHigh = *(const FVector3f*)ReadPtr;
	ReadPtr += sizeof(FVector3f);

	const FVector3d PreViewTranslation = FDFVector3(PreViewTranslationHigh, PreViewTranslationLow).GetVector3d();

	uint32 MaxLightNameLen = 0;
	for (uint32 LightIndex = 0; LightIndex < NumLights; ++LightIndex)
	{
		const uint8* LightDataBase = ReadPtr + LightIndex * LightFrozenDataBytes;
		const uint32 Packed0 = *(const uint32*)LightDataBase;
		const bool bValid = (Packed0 & 0x80000000) == 0;

		if (bValid)
		{
			const ANSICHAR* LightName = (const ANSICHAR*)(LightDataBase + LightFrozenDataNoNameDwords * sizeof(uint32));
			const uint32 LightNameLen = FCStringAnsi::Strnlen(LightName, LightNameDwords * sizeof(uint32));
			MaxLightNameLen = FMath::Max(LightNameLen, MaxLightNameLen);
		}
	}

	FString DumpOutputStr;
	DumpOutputStr.Appendf(TEXT("Dumping MegaLights VisualizeLightComplexity light list...\nNumLights: %d\n"), NumLights);
	DumpOutputStr.Appendf(TEXT("%*s | WeightRatio (Weight) | Visibility | LightType | WorldPosition or Direction\n"), MaxLightNameLen, TEXT("LightName"));

	for (uint32 LightIndex = 0; LightIndex < NumLights; ++LightIndex)
	{
		const uint32 Packed0 = *(const uint32*)ReadPtr;
		ReadPtr += sizeof(uint32);
		const float LightTargetPDF = *(const float*)ReadPtr;
		ReadPtr += sizeof(float);
		const FVector3f LightTWPositionOrDirection = *(const FVector3f*)ReadPtr;
		ReadPtr += sizeof(FVector3f);
		const ANSICHAR* LightName = (const ANSICHAR*)ReadPtr;
		ReadPtr += LightNameDwords * sizeof(uint32);

		const bool bValid = (Packed0 & 0x80000000) == 0;

		if (bValid)
		{
			const uint32 LightType = (Packed0 >> 8) & 0x3;
			const float LightVisibility = (Packed0 & 0xFF) / 255.0f;
			const FVector3d LightWorldPositionOrDirection = LightType != LIGHT_TYPE_DIRECTIONAL ? FVector3d(LightTWPositionOrDirection) - PreViewTranslation : FVector3d(LightTWPositionOrDirection);

			const FString WeightAndRatioStr = FString::Printf(TEXT("%.3f (%.3f)"), LightTargetPDF / FMath::Max(LightTargetPDFSum, 1e-6f), LightTargetPDF);

			const TCHAR* LightTypeStr;
			switch (LightType)
			{
			case LIGHT_TYPE_DIRECTIONAL:
				LightTypeStr = TEXT("Dir");
				break;
			case LIGHT_TYPE_POINT:
				LightTypeStr = TEXT("Point");
				break;
			case LIGHT_TYPE_SPOT:
				LightTypeStr = TEXT("Spot");
				break;
			case LIGHT_TYPE_RECT:
				LightTypeStr = TEXT("Rect");
				break;
			default:
				LightTypeStr = TEXT("Unknown");
				break;
			}

			DumpOutputStr.Appendf(TEXT("%*s ,%*s , %10.3f , %9s , (%.3f, %.3f, %.3f)\n"),
				MaxLightNameLen,
				StringCast<TCHAR>(LightName).Get(),
				21,
				*WeightAndRatioStr,
				LightVisibility,
				LightTypeStr,
				LightWorldPositionOrDirection.X,
				LightWorldPositionOrDirection.Y,
				LightWorldPositionOrDirection.Z);
		}
	}

	UE_LOG(LogRenderer, Log, TEXT("%s"), *DumpOutputStr);
}

void FMegaLightsViewContext::DispatchDebugTileClassificationPasses()
{
	if (DebugTileClassificationMode != 0 && ((DebugTileClassificationMode - 1) / 2) == (uint32)InputType)
	{
		FMegaLightsDebugCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMegaLightsDebugCS::FParameters>();
		PassParameters->IndirectArgs = DownsampledTileIndirectArgs;
		PassParameters->MegaLightsParameters = MegaLightsParameters;
		PassParameters->TileAllocator = GraphBuilder.CreateSRV(TileAllocator);
		PassParameters->TileData = GraphBuilder.CreateSRV(TileData);
		PassParameters->DownsampledTileAllocator = GraphBuilder.CreateSRV(DownsampledTileAllocator);
		PassParameters->DownsampledTileData = GraphBuilder.CreateSRV(DownsampledTileData);
		PassParameters->DebugTileClassificationMode = DebugTileClassificationMode;

		auto ComputeShader = View.ShaderMap->GetShader<FMegaLightsDebugCS>();
		const FIntVector GroupCount = FComputeShaderUtils::GetGroupCount(ViewSizeInTiles.X * ViewSizeInTiles.Y, FMegaLightsDebugCS::GetGroupSize());

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("Debug"),
			ComputeShader,
			PassParameters,
			GroupCount);
	}
}

void FMegaLightsViewContext::DispatchVisualizeLightsPasses()
{
	if (bVisualizeLightComplexity && View.ForwardLightingResources.ForwardLightUniformParameters)
	{
		const FForwardLightUniformParameters& ForwardLightUniforms = *View.ForwardLightingResources.ForwardLightUniformParameters;

		// Keep in-sync with the layout in MegaLightsLightComplexity.usf
		const uint32 GlobalFrozenDataDwords = 11;
		const uint32 LightFrozenDataDwords = 5 + ForwardLightUniforms.LightNameDwords;
		const uint32 MaxNumLightsToSort = ForwardLightUniforms.MaxCulledLightsPerCell + ForwardLightUniforms.NumDirectionalLights;
		const bool bAnyLightInView = MaxNumLightsToSort > 0;

		FRDGBufferRef FrozenLightDataBufferIn = nullptr;
		FRDGBufferRef FrozenLightDataBufferOut = nullptr;
		bool bOutputFrozenLightData = false;
		bool bUseFrozenLightData = false;
		FMegaLightsViewState::FResources* MegaLightsViewState = nullptr;

		if (View.ViewState)
		{
			MegaLightsViewState = InputType == EMegaLightsInput::HairStrands ? &View.ViewState->MegaLights.HairStrands : &View.ViewState->MegaLights.GBuffer;

			if (bVisualizeLightComplexityDump && MegaLightsViewState->DumpLightDataReadback)
			{
				// Skip the new dump request because there is a pending request
				bVisualizeLightComplexityDump = false;
			}

			if (bVisualizeLightComplexityFrozen || bVisualizeLightComplexityDump)
			{
				if (MegaLightsViewState->FrozenLightData)
				{
					FrozenLightDataBufferIn = GraphBuilder.RegisterExternalBuffer(MegaLightsViewState->FrozenLightData);
					bUseFrozenLightData = true;
				}
				else if (bAnyLightInView)
				{
					const uint32 BufferSizeInBytes = (GlobalFrozenDataDwords + LightFrozenDataDwords * MaxNumLightsToSort) * sizeof(uint32);
					FrozenLightDataBufferOut = GraphBuilder.CreateBuffer(
						FRDGBufferDesc::CreateByteAddressDesc(BufferSizeInBytes),
						TEXT("MegaLights.LightComplexity.FrozenLightData"));
					bOutputFrozenLightData = true;
				}
			}
			else
			{
				MegaLightsViewState->FrozenLightData = nullptr;
			}
		}

		FRDGBufferRef SortedLightInfoBuffer = nullptr;
		if (!bUseFrozenLightData && bAnyLightInView)
		{
			// Keep in-sync with MegaLightsLightComplexity.usf
			const uint32 BufferSizeInDwords = 2 + MaxNumLightsToSort * 2;

			SortedLightInfoBuffer = GraphBuilder.CreateBuffer(
				FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), BufferSizeInDwords),
				TEXT("MegaLights.LightComplexity.SortedLightInfo"));
		}

		if (!FrozenLightDataBufferIn)
		{
			FrozenLightDataBufferIn = CreateByteAddressBuffer(GraphBuilder, TEXT("MegaLights.LightComplexity.DummyFrozenLightDataIn"), TArray<uint32>({ 0 }));
		}
		if (!FrozenLightDataBufferOut)
		{
			FrozenLightDataBufferOut = CreateByteAddressBuffer(GraphBuilder, TEXT("MegaLights.LightComplexity.DummyFrozenLightDataOut"), TArray<uint32>({ 0 }));
		}
		if (!SortedLightInfoBuffer)
		{
			SortedLightInfoBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MegaLights.LightComplexity.DummySortedLightInfo"), TArray<uint32>({ 0 }));
		}

		if (!bUseFrozenLightData && bAnyLightInView)
		{
			const bool bHasLightVisibilityHistory = VisibleLightHashHistory != nullptr;

			FMegaLightsSortLightsForDisplayCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMegaLightsSortLightsForDisplayCS::FParameters>();
			PassParameters->MegaLightsParameters = MegaLightsParameters;
			PassParameters->RWSortedLightInfo = GraphBuilder.CreateUAV(SortedLightInfoBuffer, PF_R32_UINT);
			PassParameters->PackedPixelDataTexture = PackedPixelData;
			PassParameters->EncodedReprojectionVectorTexture = EncodedReprojectionVector;
			PassParameters->VisibleLightHashHistory = VisibleLightHashHistory != nullptr ? GraphBuilder.CreateSRV(VisibleLightHashHistory) : nullptr;
			PassParameters->HistoryScreenPositionScaleBias = HistoryScreenPositionScaleBias;
			PassParameters->HistoryGatherUVMinMax = HistoryGatherUVMinMax;
			PassParameters->HistoryBufferSizeAndInvSize = HistoryBufferSizeAndInvSize;
			PassParameters->HistoryVisibleLightHashViewMinInTiles = HistoryVisibleLightHashViewMinInTiles;
			PassParameters->HistoryVisibleLightHashViewSizeInTiles = HistoryVisibleLightHashViewSizeInTiles;
			PassParameters->TransmissionSampleWeight = MegaLights::GetTransmissionSampleWeight();

			FMegaLightsSortLightsForDisplayCS::FPermutationDomain PermutationVector;
			PermutationVector.Set<FMegaLightsSortLightsForDisplayCS::FInputType>(int32(InputType));
			PermutationVector.Set<FMegaLightsSortLightsForDisplayCS::FHasLightVisibilityHistory>(bHasLightVisibilityHistory);
			auto ComputeShader = View.ShaderMap->GetShader<FMegaLightsSortLightsForDisplayCS>(PermutationVector);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("SortLightsForDisplay"),
				ComputeShader,
				PassParameters,
				FIntVector(1, 1, 1));
		}

		const uint32 MaxNumLightsToDisplay = FMath::Max(CVarMegaLightsDebugVisualizeLightComplexityMaxLightsToDisplay.GetValueOnRenderThread(), 0);
		FRDGBufferRef SelectedLightIndexBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MegaLights.LightComplexity.SelectedLightIndexBuffer"), TArray<uint32>({ 0 }));

		if (bUseFrozenLightData)
		{
			FMegaLightsIntersectDisplayedLightsCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMegaLightsIntersectDisplayedLightsCS::FParameters>();
			PassParameters->MegaLightsParameters = MegaLightsParameters;
			PassParameters->FrozenLightData = GraphBuilder.CreateSRV(FrozenLightDataBufferIn);
			PassParameters->RWSelectedLightIndex = GraphBuilder.CreateUAV(SelectedLightIndexBuffer);
			PassParameters->MaxNumLightsToDisplay = MaxNumLightsToDisplay;

			FMegaLightsIntersectDisplayedLightsCS::FPermutationDomain PermutationVector;
			auto ComputeShader = View.ShaderMap->GetShader<FMegaLightsIntersectDisplayedLightsCS>(PermutationVector);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("IntersectDisplayedLights"),
				ComputeShader,
				PassParameters,
				FIntVector(1, 1, 1));
		}

		if (bUseFrozenLightData || bAnyLightInView)
		{
			FMegaLightsDisplayLightsCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMegaLightsDisplayLightsCS::FParameters>();
			PassParameters->MegaLightsParameters = MegaLightsParameters;
			PassParameters->RWFrozenLightData = GraphBuilder.CreateUAV(FrozenLightDataBufferOut);
			PassParameters->FrozenLightData = GraphBuilder.CreateSRV(FrozenLightDataBufferIn);
			PassParameters->SortedLightInfo = GraphBuilder.CreateSRV(SortedLightInfoBuffer, PF_R32_UINT);
			PassParameters->SelectedLightIndexBuffer = GraphBuilder.CreateSRV(SelectedLightIndexBuffer);
			PassParameters->MaxNumLightsToDisplay = MaxNumLightsToDisplay;
			PassParameters->bOutputFrozenLightData = bOutputFrozenLightData;
			PassParameters->bUseFrozenLightData = bUseFrozenLightData;

			FMegaLightsDisplayLightsCS::FPermutationDomain PermutationVector;
			PermutationVector.Set<FMegaLightsDisplayLightsCS::FInputType>(int32(InputType));
			auto ComputeShader = View.ShaderMap->GetShader<FMegaLightsDisplayLightsCS>(PermutationVector);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("DisplayLights"),
				ComputeShader,
				PassParameters,
				FIntVector(1, 1, 1));
		}

		if (LightSamplingCostEstimate != nullptr)
		{
			FMegaLightsEstimateLightSamplingCostCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMegaLightsEstimateLightSamplingCostCS::FParameters>();
			PassParameters->MegaLightsParameters = MegaLightsParameters;
			PassParameters->RWLightSamplingCostEstimate = GraphBuilder.CreateUAV(LightSamplingCostEstimate);
			PassParameters->bUseHairComplexTransmittance = bUseHairComplexTransmittance;

			FMegaLightsEstimateLightSamplingCostCS::FPermutationDomain PermutationVector;
			PermutationVector.Set<FMegaLightsEstimateLightSamplingCostCS::FInputType>(int32(InputType));
			auto ComputeShader = View.ShaderMap->GetShader<FMegaLightsEstimateLightSamplingCostCS>(PermutationVector);

			FComputeShaderUtils::AddPass(
				GraphBuilder,
				RDG_EVENT_NAME("EstimateLightSamplingCost"),
				ComputeShader,
				PassParameters,
				FComputeShaderUtils::GetGroupCount(View.ViewRect.Size(), FMegaLightsEstimateLightSamplingCostCS::GetGroupSize()));
		}

		if (bVisualizeLightComplexityDump && (bUseFrozenLightData || bOutputFrozenLightData))
		{
			FRDGBufferRef LightDataBuffer = bUseFrozenLightData ? FrozenLightDataBufferIn : FrozenLightDataBufferOut;

			check(MegaLightsViewState && !MegaLightsViewState->DumpLightDataReadback);
			FRHIGPUBufferReadback* LightDataReadback = new FRHIGPUBufferReadback("MegaLights.LightDataReadback");
			MegaLightsViewState->DumpLightDataReadback = LightDataReadback;
			MegaLightsViewState->PendingDumpLightDataReadbackSize = LightDataBuffer->GetSize();

			AddReadbackBufferPass(GraphBuilder, RDG_EVENT_NAME("LightDataReadback"), LightDataBuffer,
				[LightDataReadback, LightDataBuffer](FRDGAsyncTask, FRHICommandList& RHICmdList)
				{
					LightDataReadback->EnqueueCopy(RHICmdList, LightDataBuffer->GetRHI());
				});
		}

		if (bOutputFrozenLightData && bVisualizeLightComplexityFrozen)
		{
			check(MegaLightsViewState);
			GraphBuilder.QueueBufferExtraction(FrozenLightDataBufferOut, &MegaLightsViewState->FrozenLightData);
		}

		if (MegaLightsViewState && MegaLightsViewState->DumpLightDataReadback && MegaLightsViewState->DumpLightDataReadback->IsReady())
		{
			const uint8* LockedPtr = (const uint8*)MegaLightsViewState->DumpLightDataReadback->Lock(MegaLightsViewState->PendingDumpLightDataReadbackSize);
			const TConstArrayView<uint8> DumpLightDataView(LockedPtr, MegaLightsViewState->PendingDumpLightDataReadbackSize);

			ProcessDumpLightDataReadback(DumpLightDataView, ForwardLightUniforms.LightNameDwords);

			MegaLightsViewState->DumpLightDataReadback->Unlock();
			delete MegaLightsViewState->DumpLightDataReadback;
			MegaLightsViewState->DumpLightDataReadback = nullptr;
			MegaLightsViewState->PendingDumpLightDataReadbackSize = 0;
		}
	}
	else
	{
		if (View.ViewState)
		{
			FMegaLightsViewState::FResources& MegaLightsViewState = InputType == EMegaLightsInput::HairStrands ? View.ViewState->MegaLights.HairStrands : View.ViewState->MegaLights.GBuffer;

			MegaLightsViewState.FrozenLightData = nullptr;

			if (MegaLightsViewState.DumpLightDataReadback && MegaLightsViewState.DumpLightDataReadback->IsReady())
			{
				delete MegaLightsViewState.DumpLightDataReadback;
				MegaLightsViewState.DumpLightDataReadback = nullptr;
				MegaLightsViewState.PendingDumpLightDataReadbackSize = 0;
			}
		}
	}
}

FScreenPassTexture MegaLights::AddVisualizeLightComplexityPostProcessingPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FLumenSceneFrameTemporaries& LumenFrameTemporaries,
	FScreenPassTexture InputSceneColor,
	FScreenPassRenderTarget OverrideOutput)
{
	FScreenPassRenderTarget OutputSceneColor = OverrideOutput;
	if (!OutputSceneColor.IsValid())
	{
		OutputSceneColor = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, InputSceneColor, View.GetOverwriteLoadAction(), TEXT("SceneColorWithMegaLightsSamplingCost"));
	}

	FScreenPassTexture ScreenPassCostEstimate(LumenFrameTemporaries.MegaLightsLightSamplingCostEstimate.GetRenderTarget(), View.ViewRect);

	FMegaLightsPostProcessVisualizePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMegaLightsPostProcessVisualizePS::FParameters>();
	PassParameters->ViewUniformBuffer = View.ViewUniformBuffer;
	ShaderPrint::SetParameters(GraphBuilder, View.ShaderPrintData, PassParameters->ShaderPrintUniformBuffer);
	PassParameters->InputSceneColor = InputSceneColor.Texture;
	PassParameters->LightSamplingCostEstimateTexture = ScreenPassCostEstimate.Texture;
	PassParameters->OutputToInputPixelPos =
		FScreenTransform::ChangeTextureBasisFromTo(InputSceneColor, FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
		FScreenTransform::ChangeTextureBasisFromTo(ScreenPassCostEstimate, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TexelPosition);
	PassParameters->MaxLightSamplingCost = CVarMegaLightsDebugVisualizeLightComplexityMaxLightSamplingCost.GetValueOnRenderThread();
	PassParameters->RenderTargets[0] = FRenderTargetBinding(OutputSceneColor.Texture, ERenderTargetLoadAction::ELoad);

	FMegaLightsPostProcessVisualizePS::FPermutationDomain PermutationVector;
	auto PixelShader = View.ShaderMap->GetShader<FMegaLightsPostProcessVisualizePS>(PermutationVector);

	FRHIBlendState* BlendState = TStaticBlendState<CW_RGB, BO_Add, BF_One, BF_SourceAlpha, BO_Add, BF_Zero, BF_One>::GetRHI();

	FPixelShaderUtils::AddFullscreenPass<FMegaLightsPostProcessVisualizePS>(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("MegaLightsVisualizeLightSamplingCost"),
		PixelShader,
		PassParameters,
		OutputSceneColor.ViewRect,
		BlendState);

	return OutputSceneColor;
}
