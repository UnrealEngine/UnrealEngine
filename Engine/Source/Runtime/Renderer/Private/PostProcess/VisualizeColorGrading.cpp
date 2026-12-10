// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PostProcess/VisualizeColorGrading.h"
#include "PostProcess/ColorGradingScopes.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "ScreenPass.h"
#include "RenderGraphUtils.h"
#include "SceneRendering.h"
#include "GenerateMips.h"
#include "PostProcess/DisplayComposite.h"
#include "RenderBroker.h"
#include "Visualization/ColorScopesVisualization.h"
#include "Visualization/RenderTargetViewModeCompositor.h"

static bool UseWaveOps(EShaderPlatform ShaderPlatform)
{
	const ERHIFeatureSupport UseWaveOpsSupport = FDataDrivenShaderPlatformInfo::GetSupportsWaveOperations(ShaderPlatform);
	return (GRHISupportsWaveOperations && UseWaveOpsSupport == ERHIFeatureSupport::RuntimeDependent) || (UseWaveOpsSupport == ERHIFeatureSupport::RuntimeGuaranteed);
}

namespace UE::ColorParade
{
	constexpr uint32 FlagDrawSeparateColumnPerChannel = 1<<0;
	constexpr uint32 FlagColorize 					  = 1<<1;
	constexpr uint32 FlagHighlightNaNsAndInfs		  = 1<<2;

	bool IsPlatformSupported(EShaderPlatform Platform)
	{
		return IsFeatureLevelSupported(Platform, ERHIFeatureLevel::SM6);
	}

	class FBuildColorParadeHistogramCS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FBuildColorParadeHistogramCS);
		SHADER_USE_PARAMETER_STRUCT(FBuildColorParadeHistogramCS, FGlobalShader);

		class FDimWaveOps : SHADER_PERMUTATION_BOOL("DIM_WAVE_OPS");
		using FPermutationDomain = TShaderPermutationDomain<FDimWaveOps>;

		inline static const FIntPoint GroupSize{ 1, 256 };
	
		// Number of histogram bins per column
		static constexpr uint32 NumBins = 1024;
	
		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, InputColorTexture)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, OutputTexture)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, OutputColumnFlagsBuffer)
			SHADER_PARAMETER(FVector4f, InputColorViewRect)
			SHADER_PARAMETER(FIntPoint, OutputHistogramSize)

			SHADER_PARAMETER(FVector2f, MinMaxValue)
			SHADER_PARAMETER(uint32, Flags)
		END_SHADER_PARAMETER_STRUCT()

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_X"), GroupSize.X);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_Y"), GroupSize.Y);

			OutEnvironment.SetDefine(TEXT("NUM_BINS"), NumBins);

			OutEnvironment.SetDefine(TEXT("FLAG_DRAW_SEPARATE_COLUMN_PER_CHANNEL"), FlagDrawSeparateColumnPerChannel);
			OutEnvironment.SetDefine(TEXT("FLAG_COLORIZE"), FlagColorize);
			OutEnvironment.SetDefine(TEXT("FLAG_HIGHLIGHT_NANS_AND_INFS"), FlagHighlightNaNsAndInfs);
		}

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			FPermutationDomain PermutationVector(Parameters.PermutationId);

			ERHIFeatureSupport WaveOpsSupport = FDataDrivenShaderPlatformInfo::GetSupportsWaveOperations(Parameters.Platform);
			if (PermutationVector.Get<FDimWaveOps>())
			{
				if (WaveOpsSupport == ERHIFeatureSupport::Unsupported)
				{
					return false;
				}
			}
			else
			{
				if (WaveOpsSupport == ERHIFeatureSupport::RuntimeGuaranteed)
				{
					return false;
				}
			}

			return IsPlatformSupported(Parameters.Platform);
		}
	};
	IMPLEMENT_GLOBAL_SHADER(FBuildColorParadeHistogramCS, "/Engine/Private/Tools/ColorGradingParade.usf", "BuildColorParadeHistogramCS", SF_Compute);

	class FDrawColorParadeCS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FDrawColorParadeCS);
		SHADER_USE_PARAMETER_STRUCT(FDrawColorParadeCS, FGlobalShader);

		inline static const FIntPoint GroupSize{ 8, 8 };

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, HistogramTexture)
			SHADER_PARAMETER_SAMPLER(SamplerState, HistogramTextureSampler)
			SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, ColumnFlagsBuffer)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float3>, OutputTexture)
			SHADER_PARAMETER(FIntPoint, InputViewSize)
			SHADER_PARAMETER(FIntPoint, HistogramSize)
			SHADER_PARAMETER(FIntVector4, OutputViewRect)
			SHADER_PARAMETER(float, Brightness)
			SHADER_PARAMETER(float, Gamma)
			SHADER_PARAMETER(float, DesaturationPower)

			SHADER_PARAMETER(FVector2f, MinMaxValue)
			SHADER_PARAMETER(uint32, Flags)
		END_SHADER_PARAMETER_STRUCT()

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_X"), GroupSize.X);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_Y"), GroupSize.Y);

			OutEnvironment.SetDefine(TEXT("NUM_BINS"), FBuildColorParadeHistogramCS::NumBins);

			OutEnvironment.SetDefine(TEXT("FLAG_DRAW_SEPARATE_COLUMN_PER_CHANNEL"), FlagDrawSeparateColumnPerChannel);
			OutEnvironment.SetDefine(TEXT("FLAG_COLORIZE"), FlagColorize);
			OutEnvironment.SetDefine(TEXT("FLAG_HIGHLIGHT_NANS_AND_INFS"), FlagHighlightNaNsAndInfs);
		}

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsPlatformSupported(Parameters.Platform);
		}
	};
	IMPLEMENT_GLOBAL_SHADER(FDrawColorParadeCS, "/Engine/Private/Tools/ColorGradingParade.usf", "DrawColorParadeCS", SF_Compute);

	void Draw(
		FRDGBuilder& GraphBuilder,
		FRDGTextureSRVRef InputSRV, FIntRect InputViewRect,
		FRDGTextureRef Output, FIntRect OutputViewRect,
		const FDrawParameters& Parameters)
	{
		constexpr int NumComponents = 3;

		check(IsPlatformSupported(GMaxRHIShaderPlatform));
		check(InputSRV);
		check(Output);
		check(InputViewRect.Size().X > 0);
		check(InputViewRect.Size().Y > 0);
		check(OutputViewRect.Size().X > 0);
		check(OutputViewRect.Size().Y > 0);

		RDG_EVENT_SCOPE(GraphBuilder, "ColorParade");

		FIntPoint OutputSize = OutputViewRect.Size();
		// One histogram column per output column, but no more than input columns, as the extra ones would stay empty, and no wider than a texture
		// holding NumComponents values per column can be.
		const int32 MaxHistogramColumns = int32(GetMax2DTextureDimension()) / NumComponents;
		FIntPoint HistogramSize(FMath::Min3(OutputSize.X, InputViewRect.Width(), MaxHistogramColumns), FBuildColorParadeHistogramCS::NumBins);

		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

		uint32 Flags = 0;
		Flags |= Parameters.bDrawSeparateColumnPerChannel ? FlagDrawSeparateColumnPerChannel : 0U;
		Flags |= Parameters.bColorize ? FlagColorize : 0U;
		Flags |= Parameters.bHighlightNaNsAndInfs ? FlagHighlightNaNsAndInfs : 0U;

		FVector2f MinMaxValue{ Parameters.MinValue, Parameters.MaxValue };

		// Build a per-column histogram of pixel values.
		FRDGTextureRef Histogram = nullptr;
		FRDGBufferRef ColumnFlags = nullptr;
		{
			FIntPoint HistogramTextureSize(HistogramSize.X * NumComponents, HistogramSize.Y);

			FRDGTextureDesc HistogramDesc = FRDGTextureDesc::Create2D(
				HistogramTextureSize,
				PF_R32_UINT, // used for support of atomics
				FClearValueBinding::Black,
				TexCreate_ShaderResource | TexCreate_UAV);

			Histogram = GraphBuilder.CreateTexture(HistogramDesc, TEXT("ColorParadeHistogram"));
			FRDGTextureUAVRef HistogramUAV = GraphBuilder.CreateUAV(Histogram);

			FRDGBufferDesc ColumnFlagsDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), HistogramTextureSize.X);
			ColumnFlags = GraphBuilder.CreateBuffer(ColumnFlagsDesc, TEXT("ColumnFlags"));
			FRDGBufferUAVRef ColumnFlagsUAV = GraphBuilder.CreateUAV(ColumnFlags);

			AddClearUAVPass(GraphBuilder, HistogramUAV, 0U);
			AddClearUAVPass(GraphBuilder, ColumnFlagsUAV, 0U);

			FBuildColorParadeHistogramCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FBuildColorParadeHistogramCS::FParameters>();
			PassParameters->InputColorTexture = InputSRV;
			PassParameters->OutputTexture = HistogramUAV;
			PassParameters->OutputColumnFlagsBuffer = ColumnFlagsUAV;
			PassParameters->InputColorViewRect = FVector4f(InputViewRect.Min, InputViewRect.Max);
			PassParameters->OutputHistogramSize = HistogramSize;
			PassParameters->MinMaxValue = MinMaxValue;
			PassParameters->Flags = Flags;

			FBuildColorParadeHistogramCS::FPermutationDomain PermutationVector;
			PermutationVector.Set<FBuildColorParadeHistogramCS::FDimWaveOps>(UseWaveOps(GMaxRHIShaderPlatform));
			auto ComputeShader = ShaderMap->GetShader<FBuildColorParadeHistogramCS>(PermutationVector);

			FComputeShaderUtils::AddPass(GraphBuilder,
										 RDG_EVENT_NAME("BuildColorParadeHistogramCS"),
										 ComputeShader,
										 PassParameters,
										 // One thread handles N input values, where N = InputWidth/HistogramWidth.
										 FComputeShaderUtils::GetGroupCount(FIntPoint(HistogramSize.X, InputViewRect.Size().Y), FBuildColorParadeHistogramCS::GroupSize));
		}

		// Draw this histogram data into a nice graph
		{
			FRDGTextureUAVRef RGBParadeUAV = GraphBuilder.CreateUAV(Output);

			FDrawColorParadeCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FDrawColorParadeCS::FParameters>();
			PassParameters->HistogramTexture = Histogram;
			PassParameters->HistogramTextureSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
			PassParameters->ColumnFlagsBuffer = GraphBuilder.CreateSRV(ColumnFlags);
			PassParameters->OutputTexture = RGBParadeUAV;
			PassParameters->InputViewSize = InputViewRect.Size();
			PassParameters->HistogramSize = HistogramSize;
			PassParameters->OutputViewRect = FIntVector4(OutputViewRect.Min.X, OutputViewRect.Min.Y, OutputViewRect.Max.X, OutputViewRect.Max.Y);
			PassParameters->Brightness = Parameters.Brightness;
			PassParameters->Gamma = Parameters.Gamma;
			PassParameters->DesaturationPower = Parameters.DesaturationPower;
			PassParameters->MinMaxValue = MinMaxValue;
			PassParameters->Flags = Flags;

			auto ComputeShader = ShaderMap->GetShader<FDrawColorParadeCS>();

			FComputeShaderUtils::AddPass(GraphBuilder,
										 RDG_EVENT_NAME("DrawColorParadeCS"),
										 ComputeShader,
										 PassParameters,
										 FComputeShaderUtils::GetGroupCount(OutputSize, FDrawColorParadeCS::GroupSize));
		}
	}
} // namespace UE::ColorParade

namespace UE::VectorScope
{
	constexpr uint32 FlagColorize = 1<<0;
	constexpr uint32 HueResolution = 1024;
	constexpr uint32 SaturationResolution = 1024;

	bool IsPlatformSupported(EShaderPlatform Platform)
	{
		return IsFeatureLevelSupported(Platform, ERHIFeatureLevel::SM6);
	}

	class FBuildVectorScopeHistogramCS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FBuildVectorScopeHistogramCS);
		SHADER_USE_PARAMETER_STRUCT(FBuildVectorScopeHistogramCS, FGlobalShader);

		inline static const FIntPoint GroupSize{ 256, 1 };
		
		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, InputColorTexture)
			SHADER_PARAMETER(FIntVector4, InputColorViewRect)
			SHADER_PARAMETER(FVector2f, LuminanceFilterMinMax)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, OutputHistogramTexture)
		END_SHADER_PARAMETER_STRUCT()

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_X"), GroupSize.X);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_Y"), GroupSize.Y);

			OutEnvironment.SetDefine(TEXT("HUE_RESOLUTION"), HueResolution);
			OutEnvironment.SetDefine(TEXT("SATURATION_RESOLUTION"), SaturationResolution);
		}

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsPlatformSupported(Parameters.Platform);
		}
	};
	IMPLEMENT_GLOBAL_SHADER(FBuildVectorScopeHistogramCS, "/Engine/Private/Tools/ColorGradingVectorScope.usf", "BuildVectorScopeHistogramCS", SF_Compute);

	class FDrawVectorScopeCS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FDrawVectorScopeCS);
		SHADER_USE_PARAMETER_STRUCT(FDrawVectorScopeCS, FGlobalShader);

		inline static const FIntPoint GroupSize{ 8, 8 };
	
		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, HistogramTexture)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float3>, OutputTexture)
			SHADER_PARAMETER(FIntVector4, OutputViewRect)
			SHADER_PARAMETER(FIntVector4, InputColorViewRect)
			SHADER_PARAMETER(uint32, Flags)
			SHADER_PARAMETER(float, Brightness)
			SHADER_PARAMETER(float, Gamma)
			SHADER_PARAMETER(float, DesaturationPower)
		END_SHADER_PARAMETER_STRUCT()

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_X"), GroupSize.X);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_Y"), GroupSize.Y);

			OutEnvironment.SetDefine(TEXT("HUE_RESOLUTION"), HueResolution);
			OutEnvironment.SetDefine(TEXT("SATURATION_RESOLUTION"), SaturationResolution);

			OutEnvironment.SetDefine(TEXT("FLAG_COLORIZE"), FlagColorize);
		}

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsPlatformSupported(Parameters.Platform);
		}
	};
	IMPLEMENT_GLOBAL_SHADER(FDrawVectorScopeCS, "/Engine/Private/Tools/ColorGradingVectorScope.usf", "DrawVectorScopeCS", SF_Compute);

	void Draw(
		FRDGBuilder& GraphBuilder,
		FRDGTextureSRVRef InputSRV, FIntRect InputViewRect,
		FRDGTextureRef Output, FIntRect OutputViewRect,
		const FDrawParameters& Parameters)
	{
		check(IsPlatformSupported(GMaxRHIShaderPlatform));
		check(InputSRV);
		check(Output);
		check(InputViewRect.Size().X > 0);
		check(InputViewRect.Size().Y > 0);
		check(OutputViewRect.Size().X > 0);
		check(OutputViewRect.Size().Y > 0);
		
		RDG_EVENT_SCOPE(GraphBuilder, "VectorScope");

		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

		FIntPoint InputColorViewSize = InputViewRect.Size();

		uint32 Flags = 0;
		Flags |= Parameters.bColorize ? FlagColorize : 0;

		FRDGTextureRef HistogramTexture = nullptr;
		{
			FRDGTextureDesc HistogramTextureDesc = FRDGTextureDesc::Create2D(
				FIntPoint(SaturationResolution, HueResolution),
				PF_R32_UINT,
				FClearValueBinding::Black,
				TexCreate_ShaderResource | TexCreate_UAV);

			HistogramTexture = GraphBuilder.CreateTexture(HistogramTextureDesc, TEXT("VectorScopeHistogram"));

			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(HistogramTexture), 0U);

			FBuildVectorScopeHistogramCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FBuildVectorScopeHistogramCS::FParameters>();
			PassParameters->InputColorTexture = InputSRV;
			PassParameters->InputColorViewRect = FIntVector4(InputViewRect.Min.X, InputViewRect.Min.Y, InputViewRect.Max.X, InputViewRect.Max.Y);
			PassParameters->LuminanceFilterMinMax = FVector2f(Parameters.LuminanceFilterMin, Parameters.LuminanceFilterMax);
			PassParameters->OutputHistogramTexture = GraphBuilder.CreateUAV(HistogramTexture);

			auto ComputeShader = ShaderMap->GetShader<FBuildVectorScopeHistogramCS>();

			FComputeShaderUtils::AddPass(GraphBuilder,
										 RDG_EVENT_NAME("BuildVectorScopeHistogramCS"),
										 ComputeShader,
										 PassParameters,
										 FComputeShaderUtils::GetGroupCountWrapped(InputColorViewSize.X * InputColorViewSize.Y, FBuildVectorScopeHistogramCS::GroupSize.X));
		}

		{
			FDrawVectorScopeCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FDrawVectorScopeCS::FParameters>();
			PassParameters->HistogramTexture = HistogramTexture;
			PassParameters->OutputTexture = GraphBuilder.CreateUAV(Output);
			PassParameters->OutputViewRect = FIntVector4(OutputViewRect.Min.X, OutputViewRect.Min.Y, OutputViewRect.Max.X, OutputViewRect.Max.Y);
			PassParameters->InputColorViewRect = FIntVector4(InputViewRect.Min.X, InputViewRect.Min.Y, InputViewRect.Max.X, InputViewRect.Max.Y);
			PassParameters->Brightness = Parameters.Brightness;
			PassParameters->Gamma = Parameters.Gamma;
			PassParameters->DesaturationPower = Parameters.DesaturationPower;
			PassParameters->Flags = Flags;

			auto ComputeShader = ShaderMap->GetShader<FDrawVectorScopeCS>();

			FComputeShaderUtils::AddPass(GraphBuilder,
										 RDG_EVENT_NAME("DrawVectorScopeCS"),
										 ComputeShader,
										 PassParameters,
										 FComputeShaderUtils::GetGroupCount(OutputViewRect.Size(), FDrawVectorScopeCS::GroupSize));
		}
	}
} // namespace UE::VectorScope

namespace UE::ColorHistogram
{
	constexpr uint32 FlagDrawSeparateRowPerChannel = 1<<0;
	constexpr uint32 FlagColorize 				   = 1<<1;

	constexpr uint32 PerChannelResolution = 1024;

	bool IsPlatformSupported(EShaderPlatform Platform)
	{
		return IsFeatureLevelSupported(Platform, ERHIFeatureLevel::SM6);
	}

	class FBuildColorHistogramCS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FBuildColorHistogramCS);
		SHADER_USE_PARAMETER_STRUCT(FBuildColorHistogramCS, FGlobalShader);

		inline static const FIntPoint GroupSize{ 16, 16 };
		
		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, InputColorTexture)
			SHADER_PARAMETER(FIntVector4, InputColorViewRect)
			SHADER_PARAMETER(FVector2f, MinMaxValue)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, OutputHistogramTexture)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, OutputMetaDataBuffer)
		END_SHADER_PARAMETER_STRUCT()

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_X"), GroupSize.X);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_Y"), GroupSize.Y);

			OutEnvironment.SetDefine(TEXT("PER_CHANNEL_RESOLUTION"), PerChannelResolution);
		}

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsPlatformSupported(Parameters.Platform);
		}
	};
	IMPLEMENT_GLOBAL_SHADER(FBuildColorHistogramCS, "/Engine/Private/Tools/ColorGradingHistogram.usf", "BuildColorHistogramCS", SF_Compute);

	class FDrawColorHistogramCS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FDrawColorHistogramCS);
		SHADER_USE_PARAMETER_STRUCT(FDrawColorHistogramCS, FGlobalShader);

		inline static const FIntPoint GroupSize{ 8, 8 };
	
		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, HistogramTexture)
			SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, MetaDataBuffer)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float3>, OutputTexture)
			SHADER_PARAMETER(FIntVector4, OutputViewRect)
			SHADER_PARAMETER(FIntVector4, InputColorViewRect)
			SHADER_PARAMETER(uint32, Flags)
		END_SHADER_PARAMETER_STRUCT()

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_X"), GroupSize.X);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE_Y"), GroupSize.Y);

			OutEnvironment.SetDefine(TEXT("PER_CHANNEL_RESOLUTION"), PerChannelResolution);

			OutEnvironment.SetDefine(TEXT("FLAG_COLORIZE"), FlagColorize);
			OutEnvironment.SetDefine(TEXT("FLAG_DRAW_SEPARATE_ROW_PER_CHANNEL"), FlagDrawSeparateRowPerChannel);
		}

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsPlatformSupported(Parameters.Platform);
		}
	};
	IMPLEMENT_GLOBAL_SHADER(FDrawColorHistogramCS, "/Engine/Private/Tools/ColorGradingHistogram.usf", "DrawColorHistogramCS", SF_Compute);

	void Draw(
		FRDGBuilder& GraphBuilder,
		FRDGTextureSRVRef InputSRV, FIntRect InputViewRect,
		FRDGTextureRef Output, FIntRect OutputViewRect,
		const FDrawParameters& Parameters)
	{
		check(IsPlatformSupported(GMaxRHIShaderPlatform));
		check(InputSRV);
		check(Output);
		check(InputViewRect.Size().X > 0);
		check(InputViewRect.Size().Y > 0);
		check(OutputViewRect.Size().X > 0);
		check(OutputViewRect.Size().Y > 0);
		
		RDG_EVENT_SCOPE(GraphBuilder, "ColorHistogram");

		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

		FIntPoint InputColorViewSize = InputViewRect.Size();

		uint32 Flags = 0;
		Flags |= Parameters.bDrawSeparateRowPerChannel ? FlagDrawSeparateRowPerChannel : 0;
		Flags |= Parameters.bColorize ? FlagColorize : 0;

		FVector2f MinMaxValue{ Parameters.MinValue, Parameters.MaxValue };

		FRDGTextureRef HistogramTexture = nullptr;
		FRDGBufferRef MetaDataBuffer = nullptr;
		{
			FRDGTextureDesc HistogramTextureDesc = FRDGTextureDesc::Create2D(
				FIntPoint(PerChannelResolution, 3),
				PF_R32_UINT,
				FClearValueBinding::Black,
				TexCreate_ShaderResource | TexCreate_UAV);

			HistogramTexture = GraphBuilder.CreateTexture(HistogramTextureDesc, TEXT("ColorHistogram"));
			FRDGTextureUAVRef HistogramTextureUAV = GraphBuilder.CreateUAV(HistogramTexture);
			
			FRDGBufferDesc MetaDataBufferDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), 3);
			MetaDataBuffer = GraphBuilder.CreateBuffer(MetaDataBufferDesc, TEXT("MetaData"));
			FRDGBufferUAVRef MetaDataBufferUAV =  GraphBuilder.CreateUAV(MetaDataBuffer);

			AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(HistogramTexture), 0U);
			AddClearUAVPass(GraphBuilder, MetaDataBufferUAV, 0U);

			FBuildColorHistogramCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FBuildColorHistogramCS::FParameters>();
			PassParameters->InputColorTexture = InputSRV;
			PassParameters->InputColorViewRect = FIntVector4(InputViewRect.Min.X, InputViewRect.Min.Y, InputViewRect.Max.X, InputViewRect.Max.Y);
			PassParameters->MinMaxValue = MinMaxValue;
			PassParameters->OutputHistogramTexture = HistogramTextureUAV;
			PassParameters->OutputMetaDataBuffer = MetaDataBufferUAV;

			auto ComputeShader = ShaderMap->GetShader<FBuildColorHistogramCS>();

			FComputeShaderUtils::AddPass(GraphBuilder,
										 RDG_EVENT_NAME("BuildColorHistogramCS"),
										 ComputeShader,
										 PassParameters,
										 FComputeShaderUtils::GetGroupCount(InputColorViewSize, FBuildColorHistogramCS::GroupSize));
		}

		{
			FDrawColorHistogramCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FDrawColorHistogramCS::FParameters>();
			PassParameters->HistogramTexture = HistogramTexture;
			PassParameters->MetaDataBuffer = GraphBuilder.CreateSRV(MetaDataBuffer);
			PassParameters->OutputTexture = GraphBuilder.CreateUAV(Output);
			PassParameters->OutputViewRect = FIntVector4(OutputViewRect.Min.X, OutputViewRect.Min.Y, OutputViewRect.Max.X, OutputViewRect.Max.Y);
			PassParameters->InputColorViewRect = FIntVector4(InputViewRect.Min.X, InputViewRect.Min.Y, InputViewRect.Max.X, InputViewRect.Max.Y);
			PassParameters->Flags = Flags;

			auto ComputeShader = ShaderMap->GetShader<FDrawColorHistogramCS>();

			FComputeShaderUtils::AddPass(GraphBuilder,
										 RDG_EVENT_NAME("DrawColorHistogramCS"),
										 ComputeShader,
										 PassParameters,
										 FComputeShaderUtils::GetGroupCount(OutputViewRect.Size(), FDrawColorHistogramCS::GroupSize));
		}
	}
} // namespace UE::ColorHistogram

namespace UE::Renderer::ColorScopes
{
#if UE_WITH_RENDER_VISUALIZATION
	/** Draws a scope at four times its displayed size, with mips to filter it down. */
	static FRDGTextureRef CreateScopeTexture(FRDGBuilder& GraphBuilder, FIntPoint DisplaySize, const TCHAR* Name)
	{
		constexpr int32 DownsampleFactor = 4;
		FIntPoint RenderSize = DisplaySize.ComponentMax(FIntPoint(1, 1)) * DownsampleFactor;
		const int32 MaxDimension = int32(GetMax2DTextureDimension());
		if (RenderSize.GetMax() > MaxDimension)
		{
			// Only for views over twice the maximum texture size: keep the aspect ratio, so mip 2 is smaller than the display size.
			RenderSize = FIntPoint(int32(int64(RenderSize.X) * MaxDimension / RenderSize.GetMax()), int32(int64(RenderSize.Y) * MaxDimension / RenderSize.GetMax())).ComponentMax(FIntPoint(1, 1));
		}
		// At least mips 0-2, so mip 2 is the display size; tiny views can't fit a fourth.
		const int32 NumMips = FMath::Min(DownsampleFactor, int32(FMath::FloorLog2(uint32(RenderSize.GetMax()))) + 1);
		const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(
			RenderSize,
			PF_FloatRGB,
			FClearValueBinding::Black,
			TexCreate_ShaderResource | TexCreate_UAV,
			NumMips);
		return GraphBuilder.CreateTexture(Desc, Name);
	}

	static FText GetInvalidRangeReason(float MinValue, float MaxValue)
	{
		return MaxValue > MinValue ? FText() : NSLOCTEXT("ColorScopes", "InvalidRange", "MaxValue must be greater than MinValue.");
	}

	/** The shaders raise the scaled counts to Gamma and DesaturationPower: pow is only defined for those on non-negative counts. */
	static FText GetInvalidToneReason(float Brightness, float Gamma, float DesaturationPower)
	{
		return Brightness >= 0.0f && Gamma > 0.0f && DesaturationPower > 0.0f
			? FText()
			: NSLOCTEXT("ColorScopes", "InvalidTone", "Brightness must not be negative, and Gamma and DesaturationPower must be positive.");
	}

	/** Why the shaders can't draw a scope with Parameters, or empty if they can. */
	static FText GetInvalidParametersReason(const FColorParadeDrawParameters& Parameters)
	{
		const FText RangeReason = GetInvalidRangeReason(Parameters.MinValue, Parameters.MaxValue);
		return RangeReason.IsEmpty() ? GetInvalidToneReason(Parameters.Brightness, Parameters.Gamma, Parameters.DesaturationPower) : RangeReason;
	}

	static FText GetInvalidParametersReason(const FVectorScopeDrawParameters& Parameters)
	{
		return GetInvalidToneReason(Parameters.Brightness, Parameters.Gamma, Parameters.DesaturationPower);
	}

	static FText GetInvalidParametersReason(const FColorHistogramDrawParameters& Parameters)
	{
		return GetInvalidRangeReason(Parameters.MinValue, Parameters.MaxValue);
	}

	/**
	 * Offers Endpoint, and draws its scope with DrawScope(Texture, Parameters) for each request: with the request's parameters, or
	 * DefaultParameters if it has none. Each response's data is the draw parameters it was drawn with.
	 * Requests that crop or scale the scope get it filtered from its mips: the broker would point sample mip 0, skipping narrow features.
	 */
	template<typename FDrawParameters>
	static void RespondToScopeRequests(FRDGBuilder& GraphBuilder, const FViewInfo& View, FName Endpoint, const FText& Description, FIntPoint DisplaySize,
		const TCHAR* TextureName, const FDrawParameters& DefaultParameters, TFunctionRef<void(FRDGTextureRef, const FDrawParameters&)> DrawScope)
	{
		using namespace UE::Renderer::Requests;

		FBroker& Broker = FBroker::Get(View);
		const TConstArrayView<const FRequest*> Requests = Broker.Offer(View, {
			.EndpointName = Endpoint,
			.ParametersType = FDrawParameters::StaticStruct(),
			.PrimaryOutput = ScopeOutput,
			.Description = Description });
		if (Requests.IsEmpty())
		{
			return;
		}

		// The scopes share their shader platform requirement.
		if (!UE::ColorParade::IsPlatformSupported(GMaxRHIShaderPlatform))
		{
			for (const FRequest* Request : Requests)
			{
				Broker.Fail(*Request, EResultCode::Unavailable, NSLOCTEXT("ColorScopes", "Unsupported", "Color scopes require SM6."));
			}
			return;
		}

		for (const FRequest* Request : Requests)
		{
			const FDrawParameters* RequestParameters = Request->Parameters.template GetPtr<FDrawParameters>();
			const FDrawParameters& Parameters = RequestParameters ? *RequestParameters : DefaultParameters;
			const FText InvalidReason = GetInvalidParametersReason(Parameters);
			if (!InvalidReason.IsEmpty())
			{
				Broker.Fail(*Request, EResultCode::BadRequest, InvalidReason);
				continue;
			}

			const FRDGTextureRef Scope = CreateScopeTexture(GraphBuilder, DisplaySize, TextureName);
			const FIntPoint ScopeExtent = Scope->Desc.Extent;
			const FRDGTextureDesc OutputDesc = FRDGTextureDesc::Create2D(
				ScopeExtent,
				Scope->Desc.Format,
				FClearValueBinding::Black,
				TexCreate_ShaderResource | TexCreate_RenderTargetable);
			FOutputTextureMapping Mapping;
			if (!Broker.MapOutputTexture(GraphBuilder, *Request, ScopeOutput, FScreenPassTextureViewport(Scope), OutputDesc, Mapping))
			{
				continue;
			}

			DrawScope(Scope, Parameters);
			FGenerateMips::Execute(GraphBuilder, GMaxRHIShaderPlatform, Scope, TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI());

			FResponseBuilder Response;
			Response.Data = FInstancedStruct::Make(Parameters);
			if (Mapping.Input.Rect == FIntRect(FIntPoint::ZeroValue, ScopeExtent) && Mapping.Output.ViewRect.Size() == ScopeExtent)
			{
				// Untransformed: the mapped output is left unused. Nothing writes the scope after this, so the broker can hand it out as is,
				// with its mips; a copy would only hold mip 0.
				Response.Textures.Add({ .Name = ScopeOutput, .Texture = FScreenPassTexture(Scope), .Flags = EResourceExportFlags::None });
			}
			else
			{
				AddDisplayCompositePass(GraphBuilder, View, FScreenPassTexture(Scope, Mapping.Input.Rect), Mapping.Output,
					EDisplayColorEncoding::Linear, EDisplayCompositeFlags::Opaque, Mapping.Output.ViewRect);
				Response.Textures.Add({ .Name = ScopeOutput, .Texture = Mapping.Output, .Flags = EResourceExportFlags::TransformApplied });
			}
			Broker.Respond(GraphBuilder, *Request, MoveTemp(Response));
		}
	}
#endif

	void RespondToEndpointRequests(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& SceneColor)
	{
#if UE_WITH_RENDER_VISUALIZATION
		static const FText ParadeDescription = INVTEXT(
			"Color parade of the post processing chain's scene color, after the tonemapper: per scene color column, the histogram of red,\n"
			"green and blue values, from MinValue (bottom) to MaxValue (top), values beyond counted at the ends, at the aspect ratio of\n"
			"scene color's view.\n"
			"Parameters: optional FColorParadeDrawParameters; without, the range is -0.1 to 1.1 and Gamma is 1.\n"
			"Scope: PF_FloatRGB, linear (1 = white); histogram counts are mapped to brightness with the parameters' Brightness, Gamma and\n"
			"DesaturationPower. Has mips averaging mip 0, unless the request crops, scales or provides the texture; cropped or scaled scopes\n"
			"are filtered from the mips. Mip 2 is sized as the color grading view mode displays it over a view of scene color's resolution,\n"
			"within the maximum texture size.\n"
			"Data: the FColorParadeDrawParameters the scope was drawn with.");
		static const FText VectorScopeDescription = INVTEXT(
			"Vector scope of the post processing chain's scene color, after the tonemapper: the histogram of hue (angle) and saturation\n"
			"(radius), square, Cb increasing to the right and Cr upwards; colors outside the plotted range, only possible for values beyond\n"
			"0-1, aren't counted.\n"
			"Parameters: optional FVectorScopeDrawParameters; without, the defaults, with Gamma 1.\n"
			"Scope: PF_FloatRGB, linear (1 = white); histogram counts are mapped to brightness with the parameters' Brightness, Gamma and\n"
			"DesaturationPower. Has mips averaging mip 0, unless the request crops, scales or provides the texture; cropped or scaled scopes\n"
			"are filtered from the mips. Mip 2 is sized as the color grading view mode displays it over a view of scene color's resolution,\n"
			"within the maximum texture size.\n"
			"Data: the FVectorScopeDrawParameters the scope was drawn with.");
		static const FText HistogramDescription = INVTEXT(
			"Color histogram of the post processing chain's scene color, after the tonemapper: the histogram of red, green and blue values\n"
			"from MinValue (left) to MaxValue (right), values beyond counted in the end bins, at a 2:1 aspect ratio.\n"
			"Parameters: optional FColorHistogramDrawParameters; without, the defaults (range 0 to 1).\n"
			"Scope: PF_FloatRGB, linear (1 = white). Has mips averaging mip 0, unless the request crops, scales or provides the texture;\n"
			"cropped or scaled scopes are filtered from the mips. Mip 2 is sized as the color grading view mode displays it over a view of\n"
			"scene color's resolution, within the maximum texture size.\n"
			"Data: the FColorHistogramDrawParameters the scope was drawn with.");

		FRDGTextureSRVRef InputSRV = nullptr;
		auto GetInputSRV = [&]()
		{
			if (!InputSRV)
			{
				InputSRV = GraphBuilder.CreateSRV(SceneColor.Texture);
			}
			return InputSRV;
		};

		const FIntPoint ViewSize = SceneColor.ViewRect.Size();
		const int32 MinViewSize = FMath::Min(ViewSize.X, ViewSize.Y);
		// The scopes are linear by default, so their mips are linear averages and any output encodes them for its own display.
		constexpr float Gamma = 1.0f;
		const FIntRect InputViewRect = SceneColor.ViewRect;

		const UE::ColorParade::FDrawParameters DefaultParadeParameters
		{
			.MinValue = -0.1f,
			.MaxValue =  1.1f,
			.Gamma 	  = Gamma
		};
		const int32 ParadeWidth = MinViewSize / 2;
		RespondToScopeRequests<UE::ColorParade::FDrawParameters>(GraphBuilder, View, ParadeEndpoint, ParadeDescription,
			FIntPoint(ParadeWidth, (ViewSize.Y * ParadeWidth) / FMath::Max(ViewSize.X, 1)), TEXT("ColorParade"), DefaultParadeParameters,
			[&](FRDGTextureRef Scope, const UE::ColorParade::FDrawParameters& Parameters)
		{
			UE::ColorParade::Draw(GraphBuilder, GetInputSRV(), InputViewRect, Scope, FIntRect(FIntPoint::ZeroValue, Scope->Desc.Extent), Parameters);
		});

		const UE::VectorScope::FDrawParameters DefaultVectorScopeParameters{ .Gamma = Gamma };
		const int32 VectorScopeWidth = MinViewSize / 3;
		RespondToScopeRequests<UE::VectorScope::FDrawParameters>(GraphBuilder, View, VectorScopeEndpoint, VectorScopeDescription,
			FIntPoint(VectorScopeWidth, VectorScopeWidth), TEXT("VectorScope"), DefaultVectorScopeParameters,
			[&](FRDGTextureRef Scope, const UE::VectorScope::FDrawParameters& Parameters)
		{
			UE::VectorScope::Draw(GraphBuilder, GetInputSRV(), InputViewRect, Scope, FIntRect(FIntPoint::ZeroValue, Scope->Desc.Extent), Parameters);
		});

		const int32 HistogramWidth = MinViewSize / 3;
		RespondToScopeRequests<UE::ColorHistogram::FDrawParameters>(GraphBuilder, View, HistogramEndpoint, HistogramDescription,
			FIntPoint(HistogramWidth, HistogramWidth / 2), TEXT("ColorHistogramTexture"), UE::ColorHistogram::FDrawParameters{},
			[&](FRDGTextureRef Scope, const UE::ColorHistogram::FDrawParameters& Parameters)
		{
			UE::ColorHistogram::Draw(GraphBuilder, GetInputSRV(), InputViewRect, Scope, FIntRect(FIntPoint::ZeroValue, Scope->Desc.Extent), Parameters);
		});
#endif
	}
}