// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/CharacterTattooBuilderStampPasses.h"

#include "CharacterEditToolsShaderPaths.h"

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

#include "TattooBuilder/CharacterTattooBuilderPasses.h"

namespace UE::CharacterEditTools::Shaders
{
	namespace TattooStampPasses
	{
		static constexpr int32 ThreadGroupSize = 8;
		/** Cap of the depth pushback in depth-buffer units (0.05 normalized projector depth). */
		static constexpr float MaxSlopeBias = 0.025f;

		static bool ShouldCompile(const FGlobalShaderPermutationParameters& InParameters)
		{
			return IsFeatureLevelSupported(InParameters.Platform, ERHIFeatureLevel::SM5);
		}

		static void SetDefines(FShaderCompilerEnvironment& OutEnvironment)
		{
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
			OutEnvironment.SetDefine(TEXT("TATTOO_STAMP_FACING_FEATHER"), TattooStampFacingFeather);
		}
	}

#define TATTOO_STAMP_SHADER_BODY() \
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters) \
	{ \
		return TattooStampPasses::ShouldCompile(Parameters); \
	} \
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment) \
	{ \
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment); \
		TattooStampPasses::SetDefines(OutEnvironment); \
		ModifyStampEnvironment(OutEnvironment); \
	}

	/** Patch raster (StampPatchVS.usf, StampPatchPS.usf). */
	BEGIN_SHADER_PARAMETER_STRUCT(FCharacterTattooStampPatchParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, PatchVertices)
		SHADER_PARAMETER_TEXTURE(Texture2D, Artwork)
		SHADER_PARAMETER_SAMPLER(SamplerState, ArtworkSampler)
		SHADER_PARAMETER(float, Opacity)
		SHADER_PARAMETER(float, MinFacing)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	class FCharacterTattooStampPatchVS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooStampPatchVS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooStampPatchVS, FGlobalShader);
		using FParameters = FCharacterTattooStampPatchParameters;
		static void ModifyStampEnvironment(FShaderCompilerEnvironment&)
		{
		}
		TATTOO_STAMP_SHADER_BODY()
	};

	class FCharacterTattooStampPatchPS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooStampPatchPS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooStampPatchPS, FGlobalShader);
		using FParameters = FCharacterTattooStampPatchParameters;
		static void ModifyStampEnvironment(FShaderCompilerEnvironment& OutEnvironment)
		{
			OutEnvironment.SetRenderTargetOutputFormat(0, TattooAccumFormat);
			OutEnvironment.SetRenderTargetOutputFormat(1, TattooMaxFormat);
		}
		TATTOO_STAMP_SHADER_BODY()
	};

	/** Projector depth (MainStampDepthVS/PS). */
	BEGIN_SHADER_PARAMETER_STRUCT(FCharacterTattooStampDepthParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, OccluderPositions)
		SHADER_PARAMETER(FVector4f, ProjectorU)
		SHADER_PARAMETER(FVector4f, ProjectorV)
		SHADER_PARAMETER(FVector4f, ProjectorDepth)
		SHADER_PARAMETER(FVector3f, ProjectorNormal)
		SHADER_PARAMETER(float, MaxSlopeBias)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	class FCharacterTattooStampDepthVS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooStampDepthVS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooStampDepthVS, FGlobalShader);
		using FParameters = FCharacterTattooStampDepthParameters;
		static void ModifyStampEnvironment(FShaderCompilerEnvironment&)
		{
		}
		TATTOO_STAMP_SHADER_BODY()
	};

	class FCharacterTattooStampDepthPS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooStampDepthPS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooStampDepthPS, FGlobalShader);
		using FParameters = FCharacterTattooStampDepthParameters;
		static void ModifyStampEnvironment(FShaderCompilerEnvironment&)
		{
		}
		TATTOO_STAMP_SHADER_BODY()
	};

	/** Projector receiver raster (MainStampProjectorVS/PS). */
	BEGIN_SHADER_PARAMETER_STRUCT(FCharacterTattooStampProjectorParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, SurfaceVertices)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SurfaceIndices)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, TriangleList)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, DepthMap)
		SHADER_PARAMETER(uint32, DepthResolution)
		SHADER_PARAMETER(float, DepthBias)
		SHADER_PARAMETER(FVector4f, ProjectorU)
		SHADER_PARAMETER(FVector4f, ProjectorV)
		SHADER_PARAMETER(FVector4f, ProjectorDepth)
		SHADER_PARAMETER(FVector3f, ProjectorNormal)
		SHADER_PARAMETER_TEXTURE(Texture2D, Artwork)
		SHADER_PARAMETER_SAMPLER(SamplerState, ArtworkSampler)
		SHADER_PARAMETER(float, Opacity)
		SHADER_PARAMETER(float, MinFacing)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	class FCharacterTattooStampProjectorVS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooStampProjectorVS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooStampProjectorVS, FGlobalShader);
		using FParameters = FCharacterTattooStampProjectorParameters;
		static void ModifyStampEnvironment(FShaderCompilerEnvironment&)
		{
		}
		TATTOO_STAMP_SHADER_BODY()
	};

	class FCharacterTattooStampProjectorPS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooStampProjectorPS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooStampProjectorPS, FGlobalShader);
		using FParameters = FCharacterTattooStampProjectorParameters;
		static void ModifyStampEnvironment(FShaderCompilerEnvironment& OutEnvironment)
		{
			OutEnvironment.SetRenderTargetOutputFormat(0, TattooAccumFormat);
			OutEnvironment.SetRenderTargetOutputFormat(1, TattooMaxFormat);
		}
		TATTOO_STAMP_SHADER_BODY()
	};

	/** Weighted merge of a contribution (MainMergeCS). */
	class FCharacterTattooMergeCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooMergeCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooMergeCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(FUintVector2, RectSize)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, ContributionAccum)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, ContributionMax)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWAccum)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWMax)
		END_SHADER_PARAMETER_STRUCT()

		static void ModifyStampEnvironment(FShaderCompilerEnvironment& OutEnvironment)
		{
			// Reads RWAccum (TattooAccumFormat): IsTattooBuilderShadersAvailable checks the RHI supports typed UAV loads of it.
			OutEnvironment.CompilerFlags.Add(CFLAG_AllowTypedUAVLoads);
		}
		TATTOO_STAMP_SHADER_BODY()
	};

	/** Resolve into targets of another size (MainResolveScaledCS). */
	class FCharacterTattooResolveScaledCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooResolveScaledCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooResolveScaledCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(FUintVector2, TargetExtent)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, Accum)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, MaxTexture)
			SHADER_PARAMETER_SAMPLER(SamplerState, AccumSampler)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWColor)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWAlpha)
			SHADER_PARAMETER(uint32, ColorSRGB)
		END_SHADER_PARAMETER_STRUCT()

		static void ModifyStampEnvironment(FShaderCompilerEnvironment&)
		{
		}
		TATTOO_STAMP_SHADER_BODY()
	};

#undef TATTOO_STAMP_SHADER_BODY

	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooStampPatchVS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "StampPatchVS.usf", "MainStampPatchVS", SF_Vertex);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooStampPatchPS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "StampPatchPS.usf", "MainStampPatchPS", SF_Pixel);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooStampDepthVS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "StampDepthVS.usf", "MainStampDepthVS", SF_Vertex);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooStampDepthPS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "StampDepthPS.usf", "MainStampDepthPS", SF_Pixel);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooStampProjectorVS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "StampProjectorVS.usf", "MainStampProjectorVS", SF_Vertex);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooStampProjectorPS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "StampProjectorPS.usf", "MainStampProjectorPS", SF_Pixel);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooMergeCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "StampMergeCS.usf", "MainMergeCS", SF_Compute);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooResolveScaledCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "StampResolveScaledCS.usf", "MainResolveScaledCS", SF_Compute);

	namespace TattooStampPasses
	{
		static FGlobalShaderMap* GetShaderMap()
		{
			return GetGlobalShaderMap(GMaxRHIShaderPlatform);
		}

		/** "Over" into Accum (premultiplied output) and max into Max. */
		static FRHIBlendState* GetStampBlendState()
		{
			return TStaticBlendState<
				CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha,
				CW_RED, BO_Max, BF_One, BF_One, BO_Max, BF_One, BF_One>::GetRHI();
		}

		template <typename VSType, typename PSType, typename ParametersType>
		static void AddRasterPass(FRDGBuilder& GraphBuilder, FRDGEventName&& InEventName, ParametersType* InPassParameters, int32 InNumTriangles,
			FIntPoint InExtent, FRHIBlendState* InBlendState, FRHIDepthStencilState* InDepthStencilState)
		{
			const TShaderMapRef<VSType> VertexShader(GetShaderMap());
			const TShaderMapRef<PSType> PixelShader(GetShaderMap());
			GraphBuilder.AddPass(MoveTemp(InEventName), InPassParameters, ERDGPassFlags::Raster,
				[VertexShader, PixelShader, InPassParameters, InNumTriangles, InExtent, InBlendState, InDepthStencilState](FRDGAsyncTask, FRHICommandList& InRHICmdList)
				{
					InRHICmdList.SetViewport(0.0f, 0.0f, 0.0f, static_cast<float>(InExtent.X), static_cast<float>(InExtent.Y), 1.0f);

					FGraphicsPipelineStateInitializer GraphicsPSOInit;
					InRHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
					GraphicsPSOInit.BlendState = InBlendState;
					GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
					GraphicsPSOInit.DepthStencilState = InDepthStencilState;
					GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
					GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
					GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
					GraphicsPSOInit.PrimitiveType = PT_TriangleList;
					SetGraphicsPipelineState(InRHICmdList, GraphicsPSOInit, 0);

					SetShaderParameters(InRHICmdList, VertexShader, VertexShader.GetVertexShader(), *InPassParameters);
					SetShaderParameters(InRHICmdList, PixelShader, PixelShader.GetPixelShader(), *InPassParameters);

					InRHICmdList.SetStreamSource(0, nullptr, 0);
					InRHICmdList.DrawPrimitive(0, InNumTriangles, 1);
				});
		}

		template <typename ParametersType>
		static void SetProjector(ParametersType* InPassParameters, const FTattooStampProjectorTransform& InProjector)
		{
			InPassParameters->ProjectorU = InProjector.U;
			InPassParameters->ProjectorV = InProjector.V;
			InPassParameters->ProjectorDepth = InProjector.Depth;
			InPassParameters->ProjectorNormal = InProjector.Normal;
		}
	}

	bool IsTattooStampShadersAvailable()
	{
		if (!IsTattooBuilderShadersAvailable())
		{
			return false;
		}
		const FGlobalShaderMap* ShaderMap = TattooStampPasses::GetShaderMap();
		FShaderType* const Types[] = {
			&FCharacterTattooStampPatchVS::GetStaticType(), &FCharacterTattooStampPatchPS::GetStaticType(), &FCharacterTattooStampDepthVS::GetStaticType(),
			&FCharacterTattooStampDepthPS::GetStaticType(), &FCharacterTattooStampProjectorVS::GetStaticType(), &FCharacterTattooStampProjectorPS::GetStaticType(),
			&FCharacterTattooMergeCS::GetStaticType(), &FCharacterTattooResolveScaledCS::GetStaticType() };
		for (FShaderType* Type : Types)
		{
			if (!ShaderMap || !ShaderMap->HasShader(Type, /*PermutationId*/ 0))
			{
				return false;
			}
		}
		return true;
	}

	void AddTattooStampPatchPass(FRDGBuilder& GraphBuilder, FRDGBufferRef InPatchVertices, int32 InNumTriangles, const FTattooStampPassParams& InParams,
		FRDGTextureRef InAccum, FRDGTextureRef InMax)
	{
		check(InAccum && InMax);
		if (!InPatchVertices || InNumTriangles <= 0 || !InParams.Artwork)
		{
			return;
		}
		FCharacterTattooStampPatchParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooStampPatchParameters>();
		PassParameters->PatchVertices = GraphBuilder.CreateSRV(InPatchVertices);
		PassParameters->Artwork = InParams.Artwork;
		PassParameters->ArtworkSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->Opacity = InParams.Opacity;
		PassParameters->MinFacing = InParams.MinFacing;
		PassParameters->RenderTargets[0] = FRenderTargetBinding(InAccum, ERenderTargetLoadAction::ELoad);
		PassParameters->RenderTargets[1] = FRenderTargetBinding(InMax, ERenderTargetLoadAction::ELoad);

		TattooStampPasses::AddRasterPass<FCharacterTattooStampPatchVS, FCharacterTattooStampPatchPS>(GraphBuilder,
			RDG_EVENT_NAME("TattooStampPatch %d tris", InNumTriangles), PassParameters, InNumTriangles, InAccum->Desc.Extent,
			TattooStampPasses::GetStampBlendState(), TStaticDepthStencilState<false, CF_Always>::GetRHI());
	}

	FRDGTextureRef AddTattooStampDepthPass(FRDGBuilder& GraphBuilder, FRDGBufferRef InOccluderPositions, int32 InNumTriangles,
		const FTattooStampProjectorTransform& InProjector, int32 InDepthResolution)
	{
		InDepthResolution = FMath::Clamp(InDepthResolution, 16, 8192);
		const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(FIntPoint(InDepthResolution, InDepthResolution), TattooStampDepthFormat, FClearValueBinding::DepthZero,
			TexCreate_DepthStencilTargetable | TexCreate_ShaderResource);
		const FRDGTextureRef Depth = GraphBuilder.CreateTexture(Desc, TEXT("TattooBuilder.StampDepth"));

		FCharacterTattooStampDepthParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooStampDepthParameters>();
		TattooStampPasses::SetProjector(PassParameters, InProjector);
		PassParameters->MaxSlopeBias = TattooStampPasses::MaxSlopeBias;
		PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(Depth, ERenderTargetLoadAction::EClear, ERenderTargetLoadAction::ENoAction,
			FExclusiveDepthStencil::DepthWrite_StencilNop);
		if (!InOccluderPositions || InNumTriangles <= 0)
		{
			// Nothing occludes: clear only (a pass without draws still clears through the load action).
			PassParameters->OccluderPositions = nullptr;
			GraphBuilder.AddPass(RDG_EVENT_NAME("TattooStampDepth clear"), PassParameters, ERDGPassFlags::Raster,
				[](FRDGAsyncTask, FRHICommandList&)
				{
				});
			return Depth;
		}
		PassParameters->OccluderPositions = GraphBuilder.CreateSRV(InOccluderPositions);

		TattooStampPasses::AddRasterPass<FCharacterTattooStampDepthVS, FCharacterTattooStampDepthPS>(GraphBuilder,
			RDG_EVENT_NAME("TattooStampDepth %d tris %dx%d", InNumTriangles, InDepthResolution, InDepthResolution), PassParameters, InNumTriangles,
			FIntPoint(InDepthResolution, InDepthResolution), TStaticBlendState<>::GetRHI(), TStaticDepthStencilState<true, CF_GreaterEqual>::GetRHI());
		return Depth;
	}

	void AddTattooStampProjectorPass(FRDGBuilder& GraphBuilder, FRDGBufferRef InSurfaceVertices, FRDGBufferRef InSurfaceIndices, FRDGBufferRef InTriangleList,
		int32 InNumTriangles, FRDGTextureRef InDepthMap, const FTattooStampProjectorTransform& InProjector, float InBias, const FTattooStampPassParams& InParams,
		FRDGTextureRef InAccum, FRDGTextureRef InMax)
	{
		check(InAccum && InMax);
		if (!InSurfaceVertices || !InSurfaceIndices || !InTriangleList || !InDepthMap || InNumTriangles <= 0 || !InParams.Artwork)
		{
			return;
		}
		FCharacterTattooStampProjectorParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooStampProjectorParameters>();
		PassParameters->SurfaceVertices = GraphBuilder.CreateSRV(InSurfaceVertices);
		PassParameters->SurfaceIndices = GraphBuilder.CreateSRV(InSurfaceIndices);
		PassParameters->TriangleList = GraphBuilder.CreateSRV(InTriangleList);
		PassParameters->DepthMap = InDepthMap;
		PassParameters->DepthResolution = static_cast<uint32>(InDepthMap->Desc.Extent.X);
		PassParameters->DepthBias = InBias;
		TattooStampPasses::SetProjector(PassParameters, InProjector);
		PassParameters->Artwork = InParams.Artwork;
		PassParameters->ArtworkSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->Opacity = InParams.Opacity;
		PassParameters->MinFacing = InParams.MinFacing;
		PassParameters->RenderTargets[0] = FRenderTargetBinding(InAccum, ERenderTargetLoadAction::ELoad);
		PassParameters->RenderTargets[1] = FRenderTargetBinding(InMax, ERenderTargetLoadAction::ELoad);

		TattooStampPasses::AddRasterPass<FCharacterTattooStampProjectorVS, FCharacterTattooStampProjectorPS>(GraphBuilder,
			RDG_EVENT_NAME("TattooStampProjector %d tris", InNumTriangles), PassParameters, InNumTriangles, InAccum->Desc.Extent,
			TattooStampPasses::GetStampBlendState(), TStaticDepthStencilState<false, CF_Always>::GetRHI());
	}

	void AddTattooMergePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InContributionAccum, FRDGTextureRef InContributionMax, FRDGTextureRef InAccum, FRDGTextureRef InMax)
	{
		check(InContributionAccum && InContributionMax && InAccum && InMax);
		const FIntPoint Extent(FMath::Min(InAccum->Desc.Extent.X, InContributionAccum->Desc.Extent.X), FMath::Min(InAccum->Desc.Extent.Y, InContributionAccum->Desc.Extent.Y));
		const TShaderMapRef<FCharacterTattooMergeCS> ComputeShader(TattooStampPasses::GetShaderMap());
		FCharacterTattooMergeCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooMergeCS::FParameters>();
		PassParameters->RectSize = FUintVector2(static_cast<uint32>(Extent.X), static_cast<uint32>(Extent.Y));
		PassParameters->ContributionAccum = InContributionAccum;
		PassParameters->ContributionMax = InContributionMax;
		PassParameters->RWAccum = GraphBuilder.CreateUAV(InAccum);
		PassParameters->RWMax = GraphBuilder.CreateUAV(InMax);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooMerge %dx%d", Extent.X, Extent.Y), ComputeShader, PassParameters,
			FComputeShaderUtils::GetGroupCount(Extent, TattooStampPasses::ThreadGroupSize));
	}

	void AddTattooResolveScaledPass(FRDGBuilder& GraphBuilder, FRDGTextureRef InAccum, FRDGTextureRef InMax, FRDGTextureRef InColor, FRDGTextureRef InAlpha, bool bInColorSRGB)
	{
		check(InAccum && InMax && InColor && InAlpha);
		checkf(InColor->Desc.Extent == InAlpha->Desc.Extent, TEXT("TattooResolveScaled: Color and Alpha must have the same size."));
		const FIntPoint Extent = InColor->Desc.Extent;
		const TShaderMapRef<FCharacterTattooResolveScaledCS> ComputeShader(TattooStampPasses::GetShaderMap());
		FCharacterTattooResolveScaledCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooResolveScaledCS::FParameters>();
		PassParameters->TargetExtent = FUintVector2(static_cast<uint32>(Extent.X), static_cast<uint32>(Extent.Y));
		PassParameters->Accum = InAccum;
		PassParameters->MaxTexture = InMax;
		PassParameters->AccumSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		PassParameters->RWColor = GraphBuilder.CreateUAV(InColor);
		PassParameters->RWAlpha = GraphBuilder.CreateUAV(InAlpha);
		PassParameters->ColorSRGB = bInColorSRGB ? 1u : 0u;
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooResolveScaled %dx%d -> %dx%d", InAccum->Desc.Extent.X, InAccum->Desc.Extent.Y, Extent.X, Extent.Y),
			ComputeShader, PassParameters, FComputeShaderUtils::GetGroupCount(Extent, TattooStampPasses::ThreadGroupSize));
	}
}
