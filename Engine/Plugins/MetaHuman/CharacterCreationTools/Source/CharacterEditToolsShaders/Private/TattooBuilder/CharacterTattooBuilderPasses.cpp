// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/CharacterTattooBuilderPasses.h"

#include "CharacterEditToolsShaderPaths.h"
#include "TattooBuilder/CharacterTattooBuilderShaderSupport.h"

// Core
#include "Misc/App.h"

// RenderCore
#include "CommonRenderResources.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "PipelineStateCache.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterStruct.h"

// RHI
#include "DataDrivenShaderPlatformInfo.h"
#include "RHI.h"
#include "RHIGlobals.h"
#include "RHIStaticStates.h"

namespace UE::CharacterEditTools::Shaders
{
	namespace TattooPasses
	{
		static constexpr int32 ThreadGroupSize = 8;

		static bool ShouldCompileTattooPermutation(const FGlobalShaderPermutationParameters& InParameters)
		{
			return IsFeatureLevelSupported(InParameters.Platform, ERHIFeatureLevel::SM5);
		}

		static void SetTattooDefines(FShaderCompilerEnvironment& OutEnvironment)
		{
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
			OutEnvironment.SetDefine(TEXT("MAX_LAYERS_PER_PASS"), MaxTattooLayersPerPass);
		}
	}

	/** Clears the P/W and M accumulators (CompositeCS.usf, MainClearCS). */
	class FCharacterTattooClearCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooClearCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooClearCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(FUintVector2, RectMin)
			SHADER_PARAMETER(FUintVector2, RectSize)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWAccum)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWMax)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooPasses::ShouldCompileTattooPermutation(Parameters);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			TattooPasses::SetTattooDefines(OutEnvironment);
			OutEnvironment.SetDefine(TEXT("TATTOO_CLEAR_CS"), 1);
		}
	};

	/** Batched layer accumulate over a pixel rect (CompositeCS.usf, MainAccumulateCS). */
	class FCharacterTattooAccumulateCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooAccumulateCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooAccumulateCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWAccum)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWMax)
			SHADER_PARAMETER(FUintVector2, RectMin)
			SHADER_PARAMETER(FUintVector2, RectSize)
			SHADER_PARAMETER(FVector2f, InvResolution)
			SHADER_PARAMETER(uint32, NumLayers)
			SHADER_PARAMETER_ARRAY(FVector4f, LayerCenterSize, [MaxTattooLayersPerPass])
			SHADER_PARAMETER_ARRAY(FVector4f, LayerAngleOpacity, [MaxTattooLayersPerPass])
			SHADER_PARAMETER_TEXTURE(Texture2D, Artwork0)
			SHADER_PARAMETER_TEXTURE(Texture2D, Artwork1)
			SHADER_PARAMETER_TEXTURE(Texture2D, Artwork2)
			SHADER_PARAMETER_TEXTURE(Texture2D, Artwork3)
			SHADER_PARAMETER_TEXTURE(Texture2D, Artwork4)
			SHADER_PARAMETER_TEXTURE(Texture2D, Artwork5)
			SHADER_PARAMETER_TEXTURE(Texture2D, Artwork6)
			SHADER_PARAMETER_TEXTURE(Texture2D, Artwork7)
			SHADER_PARAMETER_SAMPLER(SamplerState, ArtworkSampler)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooPasses::ShouldCompileTattooPermutation(Parameters);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			TattooPasses::SetTattooDefines(OutEnvironment);
			OutEnvironment.SetDefine(TEXT("TATTOO_ACCUMULATE_CS"), 1);
			// Reads RWAccum (TattooAccumFormat): IsTattooBuilderShadersAvailable checks the RHI supports typed UAV loads of it.
			OutEnvironment.CompilerFlags.Add(CFLAG_AllowTypedUAVLoads);
		}
	};

	/** Writes the Color/Alpha maps from P/W/M (CompositeCS.usf, MainResolveCS). */
	class FCharacterTattooResolveCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooResolveCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooResolveCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(FUintVector2, RectMin)
			SHADER_PARAMETER(FUintVector2, RectSize)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, Accum)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, MaxTexture)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWColor)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWAlpha)
			SHADER_PARAMETER(uint32, ColorSRGB)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooPasses::ShouldCompileTattooPermutation(Parameters);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			TattooPasses::SetTattooDefines(OutEnvironment);
			OutEnvironment.SetDefine(TEXT("TATTOO_RESOLVE_CS"), 1);
		}
	};

	/** Shared parameters of the coverage raster (TransferCoverageVS.usf, TransferCoveragePS.usf). */
	BEGIN_SHADER_PARAMETER_STRUCT(FCharacterTattooCoverageParameters, )
		SHADER_PARAMETER(uint32, Resolution)
		SHADER_PARAMETER(uint32, bUseSourceUV)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Corners)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	class FCharacterTattooCoverageVS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooCoverageVS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooCoverageVS, FGlobalShader);
		using FParameters = FCharacterTattooCoverageParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooPasses::ShouldCompileTattooPermutation(Parameters);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			TattooPasses::SetTattooDefines(OutEnvironment);
		}
	};

	class FCharacterTattooCoveragePS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooCoveragePS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooCoveragePS, FGlobalShader);
		using FParameters = FCharacterTattooCoverageParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooPasses::ShouldCompileTattooPermutation(Parameters);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			TattooPasses::SetTattooDefines(OutEnvironment);
			OutEnvironment.SetRenderTargetOutputFormat(0, TattooIdFormat);
		}
	};

	/** Shared parameters of the transfer raster (TransferVS.usf, TransferPS.usf). */
	BEGIN_SHADER_PARAMETER_STRUCT(FCharacterTattooTransferParameters, )
		SHADER_PARAMETER(uint32, Resolution)
		SHADER_PARAMETER(FVector2f, SourceInvResolution)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Corners)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, SourceAccum)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SourceMax)
		SHADER_PARAMETER_SAMPLER(SamplerState, SourceSampler)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	class FCharacterTattooTransferVS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooTransferVS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooTransferVS, FGlobalShader);
		using FParameters = FCharacterTattooTransferParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooPasses::ShouldCompileTattooPermutation(Parameters);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			TattooPasses::SetTattooDefines(OutEnvironment);
		}
	};

	class FCharacterTattooTransferPS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooTransferPS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooTransferPS, FGlobalShader);
		using FParameters = FCharacterTattooTransferParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooPasses::ShouldCompileTattooPermutation(Parameters);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			TattooPasses::SetTattooDefines(OutEnvironment);
			OutEnvironment.SetRenderTargetOutputFormat(0, TattooAccumFormat);
			OutEnvironment.SetRenderTargetOutputFormat(1, TattooMaxFormat);
		}
	};

	/** One gutter step on a pixel-id map (TransferDilateCS.usf). */
	class FCharacterTattooDilateCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooDilateCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooDilateCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(uint32, Resolution)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, InIds)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<uint>, RWIds)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooPasses::ShouldCompileTattooPermutation(Parameters);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			TattooPasses::SetTattooDefines(OutEnvironment);
		}
	};

	/** Copies P/W/M through a pixel-id map (TransferGatherCS.usf). */
	class FCharacterTattooGatherCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooGatherCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooGatherCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(uint32, Resolution)
			SHADER_PARAMETER(FUintVector2, RectMin)
			SHADER_PARAMETER(FUintVector2, RectSize)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, Ids)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, GatherAccum)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, GatherMax)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWAccum)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWMax)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooPasses::ShouldCompileTattooPermutation(Parameters);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			TattooPasses::SetTattooDefines(OutEnvironment);
		}
	};

	/** Gather through a pixel-id map, then resolve into Color/Alpha (TransferGatherResolveCS.usf). */
	class FCharacterTattooGatherResolveCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooGatherResolveCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooGatherResolveCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(uint32, Resolution)
			SHADER_PARAMETER(FUintVector2, RectMin)
			SHADER_PARAMETER(FUintVector2, RectSize)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, Ids)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, GatherAccum)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, GatherMax)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWColor)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWAlpha)
			SHADER_PARAMETER(uint32, ColorSRGB)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooPasses::ShouldCompileTattooPermutation(Parameters);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			TattooPasses::SetTattooDefines(OutEnvironment);
		}
	};

	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooClearCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "CompositeCS.usf", "MainClearCS", SF_Compute);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooAccumulateCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "CompositeCS.usf", "MainAccumulateCS", SF_Compute);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooResolveCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "CompositeCS.usf", "MainResolveCS", SF_Compute);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooCoverageVS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "TransferCoverageVS.usf", "MainCoverageVS", SF_Vertex);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooCoveragePS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "TransferCoveragePS.usf", "MainCoveragePS", SF_Pixel);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooTransferVS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "TransferVS.usf", "MainTransferVS", SF_Vertex);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooTransferPS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "TransferPS.usf", "MainTransferPS", SF_Pixel);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooDilateCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "TransferDilateCS.usf", "MainDilateCS", SF_Compute);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooGatherCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "TransferGatherCS.usf", "MainGatherCS", SF_Compute);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooGatherResolveCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "TransferGatherResolveCS.usf", "MainGatherResolveCS", SF_Compute);

	namespace TattooPasses
	{
		static FGlobalShaderMap* GetShaderMap()
		{
			return GetGlobalShaderMap(GMaxRHIShaderPlatform);
		}

		static int32 GetResolution(FRDGTextureRef InTexture)
		{
			check(InTexture);
			return InTexture->Desc.Extent.X;
		}

		static FUintVector2 ToUint(const FIntPoint& InPoint)
		{
			return FUintVector2(static_cast<uint32>(FMath::Max(0, InPoint.X)), static_cast<uint32>(FMath::Max(0, InPoint.Y)));
		}

		static FIntRect FullRect(const FIntPoint& InExtent)
		{
			return FIntRect(FIntPoint::ZeroValue, InExtent);
		}

		static FIntRect ClipRect(const FIntRect& InRect, const FIntPoint& InExtent)
		{
			return FIntRect(FMath::Max(InRect.Min.X, 0), FMath::Max(InRect.Min.Y, 0), FMath::Min(InRect.Max.X, InExtent.X), FMath::Min(InRect.Max.Y, InExtent.Y));
		}

		static bool IsEmptyRect(const FIntRect& InRect)
		{
			return InRect.Width() <= 0 || InRect.Height() <= 0;
		}

		/**
		 * Draws NumTriangles triangles from Corners with an empty vertex declaration (vertices are read by SV_VertexID), scissored to
		 * InScissor when it is not empty.
		 */
		template <typename VSType, typename PSType, typename ParametersType>
		static void AddTriangleRasterPass(FRDGBuilder& GraphBuilder, FRDGEventName&& InEventName, ParametersType* InPassParameters,
			int32 InNumTriangles, int32 InResolution, const FIntRect& InScissor = FIntRect())
		{
			const TShaderMapRef<VSType> VertexShader(GetShaderMap());
			const TShaderMapRef<PSType> PixelShader(GetShaderMap());

			GraphBuilder.AddPass(
				MoveTemp(InEventName),
				InPassParameters,
				ERDGPassFlags::Raster,
				[VertexShader, PixelShader, InPassParameters, InNumTriangles, InResolution, InScissor](FRDGAsyncTask, FRHICommandList& InRHICmdList)
				{
					InRHICmdList.SetViewport(0.0f, 0.0f, 0.0f, static_cast<float>(InResolution), static_cast<float>(InResolution), 1.0f);
					if (!IsEmptyRect(InScissor))
					{
						InRHICmdList.SetScissorRect(true, InScissor.Min.X, InScissor.Min.Y, InScissor.Max.X, InScissor.Max.Y);
					}

					FGraphicsPipelineStateInitializer GraphicsPSOInit;
					InRHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
					GraphicsPSOInit.BlendState = TStaticBlendState<>::GetRHI();
					GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
					GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
					GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
					GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
					GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
					GraphicsPSOInit.PrimitiveType = PT_TriangleList;
					SetGraphicsPipelineState(InRHICmdList, GraphicsPSOInit, 0);

					SetShaderParameters(InRHICmdList, VertexShader, VertexShader.GetVertexShader(), *InPassParameters);
					SetShaderParameters(InRHICmdList, PixelShader, PixelShader.GetPixelShader(), *InPassParameters);

					InRHICmdList.SetStreamSource(0, nullptr, 0);
					InRHICmdList.DrawPrimitive(0, InNumTriangles, 1);

					// The scissor is command list state: leaving it on would clip later raster passes.
					if (!IsEmptyRect(InScissor))
					{
						InRHICmdList.SetScissorRect(false, 0, 0, 0, 0);
					}
				});
		}
	}

	bool Private::CanRunTattooShaders()
	{
		return GIsRHIInitialized && GDynamicRHI && !GUsingNullRHI && FApp::CanEverRender() && IsFeatureLevelSupported(GMaxRHIShaderPlatform, ERHIFeatureLevel::SM5);
	}

	bool IsTattooBuilderShadersAvailable()
	{
		if (!Private::CanRunTattooShaders())
		{
			return false;
		}
		// The passes read-modify-write the accumulation and max targets in place (typed UAV loads), optional on some D3D12,
		// Metal and Vulkan hardware. Without them the CPU backend is used instead of undefined results.
		if (!RHIIsTypedUAVLoadSupported(TattooAccumFormat) || !RHIIsTypedUAVLoadSupported(TattooMaxFormat))
		{
			return false;
		}
		// HasShader, not TShaderMapRef: the latter asserts when a shader is missing.
		const FGlobalShaderMap* ShaderMap = TattooPasses::GetShaderMap();
		if (!ShaderMap)
		{
			return false;
		}
		FShaderType* const Types[] = {
			&FCharacterTattooClearCS::GetStaticType(), &FCharacterTattooAccumulateCS::GetStaticType(), &FCharacterTattooResolveCS::GetStaticType(),
			&FCharacterTattooCoverageVS::GetStaticType(), &FCharacterTattooCoveragePS::GetStaticType(), &FCharacterTattooTransferVS::GetStaticType(),
			&FCharacterTattooTransferPS::GetStaticType(), &FCharacterTattooDilateCS::GetStaticType(), &FCharacterTattooGatherCS::GetStaticType(),
			&FCharacterTattooGatherResolveCS::GetStaticType() };
		for (FShaderType* Type : Types)
		{
			if (!ShaderMap->HasShader(Type, /*PermutationId*/ 0))
			{
				return false;
			}
		}
		return true;
	}

	FIntRect GetTattooLayerPixelRect(const FVector2f& InCenter, const FVector2f& InSize, float InAngleRadians, int32 InResolution)
	{
		const float AbsCos = FMath::Abs(FMath::Cos(InAngleRadians));
		const float AbsSin = FMath::Abs(FMath::Sin(InAngleRadians));
		const float Rx = 0.5f * (AbsCos * InSize.X + AbsSin * InSize.Y);
		const float Ry = 0.5f * (AbsSin * InSize.X + AbsCos * InSize.Y);
		if (!FMath::IsFinite(Rx) || !FMath::IsFinite(Ry) || !FMath::IsFinite(InCenter.X) || !FMath::IsFinite(InCenter.Y) || InResolution <= 0)
		{
			return FIntRect();
		}

		// Pixel x has its centre at (x + 0.5) / Resolution; keep every centre within [Center - R, Center + R], plus one pixel.
		const double Res = InResolution;
		const int64 MinX = FMath::FloorToInt64((InCenter.X - Rx) * Res - 0.5) - 1;
		const int64 MaxX = FMath::CeilToInt64((InCenter.X + Rx) * Res - 0.5) + 2;
		const int64 MinY = FMath::FloorToInt64((InCenter.Y - Ry) * Res - 0.5) - 1;
		const int64 MaxY = FMath::CeilToInt64((InCenter.Y + Ry) * Res - 0.5) + 2;

		const FIntRect Rect(
			static_cast<int32>(FMath::Clamp<int64>(MinX, 0, InResolution)),
			static_cast<int32>(FMath::Clamp<int64>(MinY, 0, InResolution)),
			static_cast<int32>(FMath::Clamp<int64>(MaxX, 0, InResolution)),
			static_cast<int32>(FMath::Clamp<int64>(MaxY, 0, InResolution)));
		return Rect.Width() > 0 && Rect.Height() > 0 ? Rect : FIntRect();
	}

	void CreateTattooAccumulators(FRDGBuilder& GraphBuilder, int32 InResolution, const TCHAR* InName, FRDGTextureRef& OutAccum, FRDGTextureRef& OutMax)
	{
		const ETextureCreateFlags Flags = TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable;
		const FIntPoint Extent(InResolution, InResolution);
		OutAccum = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Extent, TattooAccumFormat, FClearValueBinding(FLinearColor::Transparent), Flags), InName);
		OutMax = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Extent, TattooMaxFormat, FClearValueBinding(FLinearColor::Transparent), Flags), InName);
	}

	FRDGTextureRef CreateTattooIdMap(FRDGBuilder& GraphBuilder, int32 InResolution, const TCHAR* InName)
	{
		const ETextureCreateFlags Flags = TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable;
		return GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(FIntPoint(InResolution, InResolution), TattooIdFormat, FClearValueBinding::None, Flags), InName);
	}

	void AddTattooClearPass(FRDGBuilder& GraphBuilder, FRDGTextureRef InAccum, FRDGTextureRef InMax)
	{
		check(InAccum);
		AddTattooClearPass(GraphBuilder, InAccum, InMax, TattooPasses::FullRect(InAccum->Desc.Extent));
	}

	void AddTattooClearPass(FRDGBuilder& GraphBuilder, FRDGTextureRef InAccum, FRDGTextureRef InMax, const FIntRect& InRect)
	{
		check(InAccum && InMax);
		const FIntRect Rect = TattooPasses::ClipRect(InRect, InAccum->Desc.Extent);
		if (TattooPasses::IsEmptyRect(Rect))
		{
			return;
		}
		const TShaderMapRef<FCharacterTattooClearCS> ComputeShader(TattooPasses::GetShaderMap());

		FCharacterTattooClearCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooClearCS::FParameters>();
		PassParameters->RectMin = TattooPasses::ToUint(Rect.Min);
		PassParameters->RectSize = TattooPasses::ToUint(Rect.Size());
		PassParameters->RWAccum = GraphBuilder.CreateUAV(InAccum);
		PassParameters->RWMax = GraphBuilder.CreateUAV(InMax);

		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooClear %dx%d", Rect.Width(), Rect.Height()), ComputeShader, PassParameters,
			FComputeShaderUtils::GetGroupCount(Rect.Size(), TattooPasses::ThreadGroupSize));
	}

	void AddTattooAccumulatePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InAccum, FRDGTextureRef InMax, const FIntRect& InRect,
		TConstArrayView<FTattooLayerPassParams> InLayers)
	{
		check(InAccum && InMax);
		check(InLayers.Num() <= MaxTattooLayersPerPass);
		const FIntRect Clipped = TattooPasses::ClipRect(InRect, InAccum->Desc.Extent);
		if (InLayers.IsEmpty() || TattooPasses::IsEmptyRect(Clipped))
		{
			return;
		}

		const TShaderMapRef<FCharacterTattooAccumulateCS> ComputeShader(TattooPasses::GetShaderMap());
		FCharacterTattooAccumulateCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooAccumulateCS::FParameters>();
		PassParameters->RWAccum = GraphBuilder.CreateUAV(InAccum);
		PassParameters->RWMax = GraphBuilder.CreateUAV(InMax);
		PassParameters->RectMin = TattooPasses::ToUint(Clipped.Min);
		PassParameters->RectSize = TattooPasses::ToUint(Clipped.Size());
		PassParameters->InvResolution = FVector2f(1.0f / InAccum->Desc.Extent.X, 1.0f / InAccum->Desc.Extent.Y);
		PassParameters->NumLayers = static_cast<uint32>(InLayers.Num());

		FRHITexture* Artwork[MaxTattooLayersPerPass];
		for (int32 Index = 0; Index < MaxTattooLayersPerPass; ++Index)
		{
			if (InLayers.IsValidIndex(Index))
			{
				const FTattooLayerPassParams& Layer = InLayers[Index];
				check(Layer.Artwork);
				PassParameters->LayerCenterSize[Index] = FVector4f(Layer.Center.X, Layer.Center.Y, Layer.Size.X, Layer.Size.Y);
				PassParameters->LayerAngleOpacity[Index] = FVector4f(FMath::Cos(Layer.AngleRadians), FMath::Sin(Layer.AngleRadians), Layer.Opacity, 0.0f);
				Artwork[Index] = Layer.Artwork;
			}
			else
			{
				// Unused slots are never sampled (the shader loops to NumLayers) but must be bound.
				PassParameters->LayerCenterSize[Index] = FVector4f(0.5f, 0.5f, 1.0f, 1.0f);
				PassParameters->LayerAngleOpacity[Index] = FVector4f(1.0f, 0.0f, 0.0f, 0.0f);
				Artwork[Index] = GBlackTexture->TextureRHI;
			}
		}
		PassParameters->Artwork0 = Artwork[0];
		PassParameters->Artwork1 = Artwork[1];
		PassParameters->Artwork2 = Artwork[2];
		PassParameters->Artwork3 = Artwork[3];
		PassParameters->Artwork4 = Artwork[4];
		PassParameters->Artwork5 = Artwork[5];
		PassParameters->Artwork6 = Artwork[6];
		PassParameters->Artwork7 = Artwork[7];
		PassParameters->ArtworkSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();

		FComputeShaderUtils::AddPass(GraphBuilder,
			RDG_EVENT_NAME("TattooAccumulate %d layers %dx%d", InLayers.Num(), Clipped.Width(), Clipped.Height()),
			ComputeShader, PassParameters, FComputeShaderUtils::GetGroupCount(Clipped.Size(), TattooPasses::ThreadGroupSize));
	}

	void AddTattooResolvePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InAccum, FRDGTextureRef InMax, FRDGTextureRef InColor, FRDGTextureRef InAlpha)
	{
		AddTattooResolvePass(GraphBuilder, InAccum, InMax, InColor, InAlpha, FIntRect(0, 0, MAX_int32, MAX_int32));
	}

	void AddTattooResolvePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InAccum, FRDGTextureRef InMax, FRDGTextureRef InColor, FRDGTextureRef InAlpha, const FIntRect& InRect,
		bool bInColorSRGB)
	{
		check(InAccum && InMax && InColor && InAlpha);
		const FIntPoint Extent(
			FMath::Min3(InAccum->Desc.Extent.X, InColor->Desc.Extent.X, InAlpha->Desc.Extent.X),
			FMath::Min3(InAccum->Desc.Extent.Y, InColor->Desc.Extent.Y, InAlpha->Desc.Extent.Y));
		const FIntRect Rect = TattooPasses::ClipRect(InRect, Extent);
		if (TattooPasses::IsEmptyRect(Rect))
		{
			return;
		}
		const TShaderMapRef<FCharacterTattooResolveCS> ComputeShader(TattooPasses::GetShaderMap());

		FCharacterTattooResolveCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooResolveCS::FParameters>();
		PassParameters->RectMin = TattooPasses::ToUint(Rect.Min);
		PassParameters->RectSize = TattooPasses::ToUint(Rect.Size());
		PassParameters->Accum = InAccum;
		PassParameters->MaxTexture = InMax;
		PassParameters->RWColor = GraphBuilder.CreateUAV(InColor);
		PassParameters->RWAlpha = GraphBuilder.CreateUAV(InAlpha);
		PassParameters->ColorSRGB = bInColorSRGB ? 1u : 0u;

		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooResolve %dx%d", Rect.Width(), Rect.Height()), ComputeShader, PassParameters,
			FComputeShaderUtils::GetGroupCount(Rect.Size(), TattooPasses::ThreadGroupSize));
	}

	void AddTattooCoveragePass(FRDGBuilder& GraphBuilder, FRDGBufferRef InCorners, int32 InNumTriangles, bool bInUseSourceUV, FRDGTextureRef InIds)
	{
		check(InCorners && InIds);
		const int32 Resolution = TattooPasses::GetResolution(InIds);
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(InIds), 0u);
		if (InNumTriangles <= 0)
		{
			return;
		}

		FCharacterTattooCoverageParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooCoverageParameters>();
		PassParameters->Resolution = static_cast<uint32>(Resolution);
		PassParameters->bUseSourceUV = bInUseSourceUV ? 1u : 0u;
		PassParameters->Corners = GraphBuilder.CreateSRV(InCorners);
		PassParameters->RenderTargets[0] = FRenderTargetBinding(InIds, ERenderTargetLoadAction::ELoad);

		TattooPasses::AddTriangleRasterPass<FCharacterTattooCoverageVS, FCharacterTattooCoveragePS>(GraphBuilder,
			RDG_EVENT_NAME("TattooCoverage %s %d tris %dx%d", bInUseSourceUV ? TEXT("source") : TEXT("target"), InNumTriangles, Resolution, Resolution),
			PassParameters, InNumTriangles, Resolution);
	}

	FRDGTextureRef AddTattooDilatePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InIds, int32 InSteps)
	{
		check(InIds);
		InSteps = FMath::Clamp(InSteps, 0, MaxTattooGutterPixels);
		if (InSteps == 0)
		{
			return InIds;
		}

		const int32 Resolution = TattooPasses::GetResolution(InIds);
		const TShaderMapRef<FCharacterTattooDilateCS> ComputeShader(TattooPasses::GetShaderMap());
		const FRDGTextureRef Ping = CreateTattooIdMap(GraphBuilder, Resolution, TEXT("TattooBuilder.Ids.Dilate"));
		const FRDGTextureRef Pong = InSteps > 1 ? CreateTattooIdMap(GraphBuilder, Resolution, TEXT("TattooBuilder.Ids.Dilate")) : nullptr;

		FRDGTextureRef Input = InIds;
		for (int32 Step = 0; Step < InSteps; ++Step)
		{
			const FRDGTextureRef Output = (Step % 2 == 0) ? Ping : Pong;
			FCharacterTattooDilateCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooDilateCS::FParameters>();
			PassParameters->Resolution = static_cast<uint32>(Resolution);
			PassParameters->InIds = Input;
			PassParameters->RWIds = GraphBuilder.CreateUAV(Output);
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooDilate step %d/%d", Step + 1, InSteps), ComputeShader, PassParameters,
				FComputeShaderUtils::GetGroupCount(FIntPoint(Resolution, Resolution), TattooPasses::ThreadGroupSize));
			Input = Output;
		}
		return Input;
	}

	void AddTattooGatherPass(FRDGBuilder& GraphBuilder, FRDGTextureRef InIds, FRDGTextureRef InSourceAccum, FRDGTextureRef InSourceMax,
		FRDGTextureRef OutAccum, FRDGTextureRef OutMax)
	{
		check(InIds);
		AddTattooGatherPass(GraphBuilder, InIds, InSourceAccum, InSourceMax, OutAccum, OutMax, TattooPasses::FullRect(InIds->Desc.Extent));
	}

	void AddTattooGatherPass(FRDGBuilder& GraphBuilder, FRDGTextureRef InIds, FRDGTextureRef InSourceAccum, FRDGTextureRef InSourceMax,
		FRDGTextureRef OutAccum, FRDGTextureRef OutMax, const FIntRect& InRect)
	{
		check(InIds && InSourceAccum && InSourceMax && OutAccum && OutMax);
		const int32 Resolution = TattooPasses::GetResolution(InIds);
		const FIntRect Rect = TattooPasses::ClipRect(InRect, InIds->Desc.Extent);
		if (TattooPasses::IsEmptyRect(Rect))
		{
			return;
		}
		const TShaderMapRef<FCharacterTattooGatherCS> ComputeShader(TattooPasses::GetShaderMap());

		FCharacterTattooGatherCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooGatherCS::FParameters>();
		PassParameters->Resolution = static_cast<uint32>(Resolution);
		PassParameters->RectMin = TattooPasses::ToUint(Rect.Min);
		PassParameters->RectSize = TattooPasses::ToUint(Rect.Size());
		PassParameters->Ids = InIds;
		PassParameters->GatherAccum = InSourceAccum;
		PassParameters->GatherMax = InSourceMax;
		PassParameters->RWAccum = GraphBuilder.CreateUAV(OutAccum);
		PassParameters->RWMax = GraphBuilder.CreateUAV(OutMax);

		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooGather %dx%d", Rect.Width(), Rect.Height()), ComputeShader, PassParameters,
			FComputeShaderUtils::GetGroupCount(Rect.Size(), TattooPasses::ThreadGroupSize));
	}

	void AddTattooGatherResolvePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InIds, FRDGTextureRef InSourceAccum, FRDGTextureRef InSourceMax,
		FRDGTextureRef InColor, FRDGTextureRef InAlpha, const FIntRect& InRect, bool bInColorSRGB)
	{
		check(InIds && InSourceAccum && InSourceMax && InColor && InAlpha);
		check(InColor->Desc.Extent == InIds->Desc.Extent && InAlpha->Desc.Extent == InIds->Desc.Extent);
		const int32 Resolution = TattooPasses::GetResolution(InIds);
		const FIntRect Rect = TattooPasses::ClipRect(InRect, InIds->Desc.Extent);
		if (TattooPasses::IsEmptyRect(Rect))
		{
			return;
		}
		const TShaderMapRef<FCharacterTattooGatherResolveCS> ComputeShader(TattooPasses::GetShaderMap());

		FCharacterTattooGatherResolveCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooGatherResolveCS::FParameters>();
		PassParameters->Resolution = static_cast<uint32>(Resolution);
		PassParameters->RectMin = TattooPasses::ToUint(Rect.Min);
		PassParameters->RectSize = TattooPasses::ToUint(Rect.Size());
		PassParameters->Ids = InIds;
		PassParameters->GatherAccum = InSourceAccum;
		PassParameters->GatherMax = InSourceMax;
		PassParameters->RWColor = GraphBuilder.CreateUAV(InColor);
		PassParameters->RWAlpha = GraphBuilder.CreateUAV(InAlpha);
		PassParameters->ColorSRGB = bInColorSRGB ? 1u : 0u;

		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooGatherResolve %dx%d", Rect.Width(), Rect.Height()), ComputeShader, PassParameters,
			FComputeShaderUtils::GetGroupCount(Rect.Size(), TattooPasses::ThreadGroupSize));
	}

	void AddTattooTransferPass(FRDGBuilder& GraphBuilder, FRDGBufferRef InCorners, int32 InNumTriangles, FRDGTextureRef InSourceAccum,
		FRDGTextureRef InSourceMax, FRDGTextureRef OutAccum, FRDGTextureRef OutMax)
	{
		check(InCorners && InSourceAccum && InSourceMax && OutAccum && OutMax);
		const int32 Resolution = TattooPasses::GetResolution(OutAccum);
		if (InNumTriangles <= 0)
		{
			AddClearRenderTargetPass(GraphBuilder, OutAccum, FLinearColor::Transparent);
			AddClearRenderTargetPass(GraphBuilder, OutMax, FLinearColor::Transparent);
			return;
		}

		FCharacterTattooTransferParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooTransferParameters>();
		PassParameters->Resolution = static_cast<uint32>(Resolution);
		PassParameters->SourceInvResolution = FVector2f(1.0f / InSourceAccum->Desc.Extent.X, 1.0f / InSourceAccum->Desc.Extent.Y);
		PassParameters->Corners = GraphBuilder.CreateSRV(InCorners);
		PassParameters->SourceAccum = InSourceAccum;
		PassParameters->SourceMax = InSourceMax;
		PassParameters->SourceSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->RenderTargets[0] = FRenderTargetBinding(OutAccum, ERenderTargetLoadAction::EClear);
		PassParameters->RenderTargets[1] = FRenderTargetBinding(OutMax, ERenderTargetLoadAction::EClear);

		TattooPasses::AddTriangleRasterPass<FCharacterTattooTransferVS, FCharacterTattooTransferPS>(GraphBuilder,
			RDG_EVENT_NAME("TattooTransfer %d tris %dx%d", InNumTriangles, Resolution, Resolution), PassParameters, InNumTriangles, Resolution);
	}

	void AddTattooTransferPass(FRDGBuilder& GraphBuilder, FRDGBufferRef InCorners, int32 InNumTriangles, FRDGTextureRef InSourceAccum,
		FRDGTextureRef InSourceMax, FRDGTextureRef OutAccum, FRDGTextureRef OutMax, const FIntRect& InRect)
	{
		check(InCorners && InSourceAccum && InSourceMax && OutAccum && OutMax);
		const int32 Resolution = TattooPasses::GetResolution(OutAccum);
		const FIntRect Rect = TattooPasses::ClipRect(InRect, OutAccum->Desc.Extent);
		if (Rect == TattooPasses::FullRect(OutAccum->Desc.Extent))
		{
			AddTattooTransferPass(GraphBuilder, InCorners, InNumTriangles, InSourceAccum, InSourceMax, OutAccum, OutMax);
			return;
		}
		if (TattooPasses::IsEmptyRect(Rect))
		{
			return;
		}
		// Clear the rect, then rasterise every triangle scissored to it on top (load), as the full pass does over the whole map.
		AddTattooClearPass(GraphBuilder, OutAccum, OutMax, Rect);
		if (InNumTriangles <= 0)
		{
			return;
		}
		FCharacterTattooTransferParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooTransferParameters>();
		PassParameters->Resolution = static_cast<uint32>(Resolution);
		PassParameters->SourceInvResolution = FVector2f(1.0f / InSourceAccum->Desc.Extent.X, 1.0f / InSourceAccum->Desc.Extent.Y);
		PassParameters->Corners = GraphBuilder.CreateSRV(InCorners);
		PassParameters->SourceAccum = InSourceAccum;
		PassParameters->SourceMax = InSourceMax;
		PassParameters->SourceSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->RenderTargets[0] = FRenderTargetBinding(OutAccum, ERenderTargetLoadAction::ELoad);
		PassParameters->RenderTargets[1] = FRenderTargetBinding(OutMax, ERenderTargetLoadAction::ELoad);

		TattooPasses::AddTriangleRasterPass<FCharacterTattooTransferVS, FCharacterTattooTransferPS>(GraphBuilder,
			RDG_EVENT_NAME("TattooTransfer %d tris rect %dx%d", InNumTriangles, Rect.Width(), Rect.Height()), PassParameters, InNumTriangles, Resolution, Rect);
	}
}
