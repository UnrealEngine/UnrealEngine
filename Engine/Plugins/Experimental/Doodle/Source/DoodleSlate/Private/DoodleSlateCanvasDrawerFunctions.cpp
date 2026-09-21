// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSlateCanvasDrawerFunctions.h"
#include "BatchedElements.h"
#include "CanvasTypes.h"
#include "CommonRenderResources.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DoodleSlateSceneDrawParams.h"
#include "DynamicRHI.h"
#include "Geometry/DoodleGeoScene.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "HDRHelper.h"
#include "Math/Vector2D.h"
#include "MeshPassProcessor.h"
#include "Misc/Zip.h"
#include "PipelineStateCache.h"
#include "RHIGlobals.h"
#include "RHIResourceUtils.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"
#include "TextureResource.h"
#include "UnrealClient.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

bool bSlateElementsDebugWireframe = false;
FAutoConsoleVariableRef CVarSlateElementsDrawWireframe(TEXT("Doodle.Slate.DebugWireframe")
	, bSlateElementsDebugWireframe
	, TEXT("Debug draws a wireframe in the slate canvas instead of the shapes")
	, ECVF_RenderThreadSafe);

int32 SlateElementsMSAAQuality = 2;
FAutoConsoleVariableRef CVarSlateElementsMSAAQuality(TEXT("Doodle.Slate.MSAA.Quality")
	, SlateElementsMSAAQuality
	, TEXT("MSAA sample quality for Doodle Slate Elements. Values can be in the range [0, 3] where 0 disables MSAA and 3 is the highest quality MSAA.")
	, ECVF_RenderThreadSafe);

bool ShouldCompileShader(const FGlobalShaderPermutationParameters& InParameters)
{
	return IsFeatureLevelSupported(InParameters.Platform, ERHIFeatureLevel::SM5)
		&& !IsConsolePlatform(InParameters.Platform)
		&& !IsMobilePlatform(InParameters.Platform);
}

class FDoodleMSAAResolveColorPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleMSAAResolveColorPS);
	SHADER_USE_PARAMETER_STRUCT(FDoodleMSAAResolveColorPS, FGlobalShader);

	class FSampleCount : SHADER_PERMUTATION_SPARSE_INT("DOODLE_MSAA_SAMPLE_COUNT", 2, 4, 8);
	using FPermutationDomain = TShaderPermutationDomain<FSampleCount>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS<float4>, ColorTextureMS)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileShader(Parameters);
	}
};
IMPLEMENT_GLOBAL_SHADER(FDoodleMSAAResolveColorPS, "/Plugin/Doodle/Private/DoodleMSAAResolve.usf", "ResolveColorPS", SF_Pixel);

class FDoodleMSAAResolveMaskPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleMSAAResolveMaskPS);
	SHADER_USE_PARAMETER_STRUCT(FDoodleMSAAResolveMaskPS, FGlobalShader);

	class FSampleCount : SHADER_PERMUTATION_SPARSE_INT("DOODLE_MSAA_SAMPLE_COUNT", 2, 4, 8);
	using FPermutationDomain = TShaderPermutationDomain<FSampleCount>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS<float>, MaskTextureMS)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileShader(Parameters);
	}
};
IMPLEMENT_GLOBAL_SHADER(FDoodleMSAAResolveMaskPS, "/Plugin/Doodle/Private/DoodleMSAAResolve.usf", "ResolveMaskPS", SF_Pixel);

BEGIN_SHADER_PARAMETER_STRUCT(FDoodleGeometryParameters,)
	SHADER_PARAMETER(FMatrix44f, CanvasTransform)
	SHADER_PARAMETER(FLinearColor, ColorScale)
	SHADER_PARAMETER(FLinearColor, ColorOffset)
	SHADER_PARAMETER(float, Gamma)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

class FDoodleGeometryVS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleGeometryVS);
	using FParameters = FDoodleGeometryParameters;
	SHADER_USE_PARAMETER_STRUCT(FDoodleGeometryVS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileShader(Parameters);
	}
};
IMPLEMENT_GLOBAL_SHADER(FDoodleGeometryVS, "/Plugin/Doodle/Private/DoodleGeometry.usf", "MainVS", SF_Vertex);

class FDoodleGeometryPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleGeometryPS);
	using FParameters = FDoodleGeometryParameters;
	SHADER_USE_PARAMETER_STRUCT(FDoodleGeometryPS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileShader(Parameters);
	}
};
IMPLEMENT_GLOBAL_SHADER(FDoodleGeometryPS, "/Plugin/Doodle/Private/DoodleGeometry.usf", "MainPS", SF_Pixel);

class FGeometryVertexDeclaration : public FRenderResource
{
public:
	//~ Begin FRenderResource
	virtual void InitRHI(FRHICommandListBase& RHICmdList) override
	{
		FVertexDeclarationElementList Elements;
		Elements.Add(FVertexElement(/*StreamIndex*/0, /*Offset*/0, VET_Float2, /*AttributeIndex*/0, sizeof(FVector2f)));
		Elements.Add(FVertexElement(/*StreamIndex*/1, /*Offset*/0, VET_Float4, /*AttributeIndex*/1, sizeof(FLinearColor)));
		VertexDeclarationRHI = PipelineStateCache::GetOrCreateVertexDeclaration(Elements);
	}
	virtual void ReleaseRHI() override
	{
		VertexDeclarationRHI.SafeRelease();
	}
	//~ End FRenderResource

	FVertexDeclarationRHIRef VertexDeclarationRHI;
};
TGlobalResource<FGeometryVertexDeclaration> GGeometryVertexDeclaration;

FMatrix44f MakeCanvasTransform(const FSlateSceneDrawParams& InDrawParams)
{
	const FMatrix GeometryToCanvas = FScaleMatrix(InDrawParams.GeometryScale)
		* FTranslationMatrix(FVector(InDrawParams.GeometryOffset.X, InDrawParams.GeometryOffset.Y, 0.f));

	const FMatrix CanvasToClip = FScaleMatrix(InDrawParams.DPIScale)
		* FCanvas::CalcBaseTransform2D(InDrawParams.CanvasRect.Width(), InDrawParams.CanvasRect.Height());

	return FMatrix44f(GeometryToCanvas * CanvasToClip);
}

FVector4f MakeVertexPosition(FVector2f InVertex, const FSlateSceneDrawParams& InDrawParams)
{
	const FVector2f Position = InVertex * InDrawParams.GeometryScale + InDrawParams.GeometryOffset;
	return FVector4f(Position.X, Position.Y, 0.f, 1.f);
}

int32 GetPrimitiveVertexCount(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex)
{
	const TConstArrayView<int32> VertexStarts = InGeometryScene.PrimitiveVertexStarts;
	const int32 VertexEnd = VertexStarts.IsValidIndex(InPrimitiveIndex + 1)
		? VertexStarts[InPrimitiveIndex + 1]
		: InGeometryScene.Vertices.Num();

	return VertexEnd - VertexStarts[InPrimitiveIndex];
}

int32 GetPrimitiveTriangleEnd(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex)
{
	const TConstArrayView<int32> TriangleStarts = InGeometryScene.PrimitiveTriangleStarts;
	return TriangleStarts.IsValidIndex(InPrimitiveIndex + 1)
		? TriangleStarts[InPrimitiveIndex + 1]
		: InGeometryScene.Triangles.Num();
}

TConstArrayView<int32> ViewTrianglesAsIndices(TConstArrayView<FGeometryScene::FTriangle> InTriangles)
{
	static_assert(std::is_standard_layout_v<FGeometryScene::FTriangle>, "FGeometryScene::FTriangle has to be standard layout.");
	static_assert(sizeof(FGeometryScene::FTriangle) == 3 * sizeof(int32), "FGeometryScene::FTriangle has to be exactly three int32 indices");
	static_assert(alignof(FGeometryScene::FTriangle) == alignof(int32), "FGeometryScene::FTriangle cannot be over-aligned against its indices");
	return TConstArrayView<int32>(reinterpret_cast<const int32*>(InTriangles.GetData()), InTriangles.Num() * 3);
}

bool IsValidPrimitiveIndex(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex)
{
	return InGeometryScene.PrimitiveVertexStarts.IsValidIndex(InPrimitiveIndex)
		&& InGeometryScene.PrimitiveTriangleStarts.IsValidIndex(InPrimitiveIndex);
}

} // Anonymous namespace
} // Private

uint16 GetMSAASampleCount()
{
	const uint16 RequestedSampleCount = 1 << FMath::Clamp(Private::SlateElementsMSAAQuality, 0, 3);
	const uint16 PlatformMaxSampleCount = GDynamicRHI ? FMath::Max(GDynamicRHI->RHIGetPlatformTextureMaxSampleCount(), (uint16)1) : 1;
	return FMath::Min(RequestedSampleCount, PlatformMaxSampleCount);
}

bool IsDebugWireframeEnabled()
{
	return Private::bSlateElementsDebugWireframe;
}

float GetDisplayGamma()
{
	class : public FRenderTarget
	{
	public:
		FIntPoint GetSizeXY() const override
		{
			return FIntPoint::ZeroValue;
		}
	} RenderTarget;

	return RenderTarget.GetDisplayGamma();
}

FRHIBlendState* GetSceneBlendState(bool bInWriteAlpha)
{
	// See: FBatchedElements.cpp SetBlendState
	static const TConsoleVariableData<int32>* const CVarHDRCompositeMode = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.HDR.UI.CompositeMode"));
	const bool bCompositeUI = GRHISupportsHDROutput
		&& CVarHDRCompositeMode
		&& CVarHDRCompositeMode->GetValueOnRenderThread() != 0
		&& IsHDREnabled();

	if (bInWriteAlpha || bCompositeUI)
	{
		return TStaticBlendState<CW_RGBA, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
	}

	return TStaticBlendState<CW_RGB, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha, BO_Add, BF_Zero, BF_One>::GetRHI();
}

FRDGTexture* CreateSceneColorMSAA(FRDGBuilder& InGraphBuilder, FRDGTexture* InOutputTexture, uint16 InMSAASampleCount)
{
	const FRDGTextureDesc TextureMSAADesc = FRDGTextureDesc::Create2D(InOutputTexture->Desc.Extent
		, PF_FloatRGBA
		, FClearValueBinding::Transparent
		, TexCreate_RenderTargetable | TexCreate_ShaderResource
		, /*NumMips*/1
		, InMSAASampleCount);

	FRDGTexture* const SceneColorMSAA = InGraphBuilder.CreateTexture(TextureMSAADesc, TEXT("DoodleColorMS"));

	FRDGTextureClearInfo ClearInfo;
	ClearInfo.ClearColor = FLinearColor::Transparent;
	AddClearRenderTargetPass(InGraphBuilder, SceneColorMSAA, ClearInfo);

	return SceneColorMSAA;
}

FSceneView* CreateProxySceneView(FRDGBuilder& InGraphBuilder, const FSlateSceneDrawParams& InDrawParams)
{
	const FIntRect CanvasRect = InDrawParams.CanvasRect;
	const FIntRect ProxyViewRect(0, 0, CanvasRect.Width(), CanvasRect.Height());
	const FMatrix ViewProjection = FScaleMatrix(InDrawParams.DPIScale) * FCanvas::CalcBaseTransform2D(CanvasRect.Width(), CanvasRect.Height());
	return InGraphBuilder.AllocObject<FSceneView>(FBatchedElements::CreateProxySceneView(ViewProjection, ProxyViewRect, GMaxRHIShaderPlatform));
}

FRDGTexture* CreateMSAACoverageStencil(FRDGBuilder& InGraphBuilder, FRDGTexture* InTargetTexture, uint16 InMSAASampleCount)
{
	if (InMSAASampleCount <= 1)
	{
		return nullptr;
	}

	const FRDGTextureDesc StencilDesc = FRDGTextureDesc::Create2D(InTargetTexture->Desc.Extent
		, PF_DepthStencil
		, FClearValueBinding::DepthZero
		, TexCreate_DepthStencilTargetable
		, /*NumMips*/1
		, InMSAASampleCount);

	return InGraphBuilder.CreateTexture(StencilDesc, TEXT("DoodleMSAACoverageStencil"));
}

void AddBatchedElementsPass_RenderThread(FRDGBuilder& InGraphBuilder
	, FRDGEventName&& InPassName
	, FBatchedElements* InBatchedElements
	, FRDGTexture* InTargetTexture
	, FRDGTexture* InStencilTexture
	, const FMeshPassProcessorRenderState& InRenderState
	, const FSceneView* InView
	, const FSlateSceneDrawParams& InDrawParams
	, float InGamma)
{
	FRenderTargetParameters* const PassParams = InGraphBuilder.AllocParameters<FRenderTargetParameters>();
	PassParams->RenderTargets[0] = FRenderTargetBinding(InTargetTexture, ERenderTargetLoadAction::ELoad);

	if (InStencilTexture)
	{
		PassParams->RenderTargets.DepthStencil = FDepthStencilBinding(InStencilTexture
			, ERenderTargetLoadAction::ENoAction
			, ERenderTargetLoadAction::EClear
			, FExclusiveDepthStencil::DepthNop_StencilWrite);
	}

	InGraphBuilder.AddPass(MoveTemp(InPassName), PassParams, ERDGPassFlags::Raster,
		[InBatchedElements, InView, InRenderState, CanvasRect = InDrawParams.CanvasRect, ClippingRect = InDrawParams.ClippingRect, InGamma](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(CanvasRect.Min.X, CanvasRect.Min.Y, 0.f, CanvasRect.Max.X, CanvasRect.Max.Y, 1.f);
			RHICmdList.SetScissorRect(/*bEnable*/true, ClippingRect.Min.X, ClippingRect.Min.Y, ClippingRect.Max.X, ClippingRect.Max.Y);

			InBatchedElements->Draw(RHICmdList, InRenderState, *InView, /*bHitTesting*/false, InGamma);
		});
}

void AddMSAACompositePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneColorMSAA, FRDGTexture* InOutputTexture, const FSlateSceneDrawParams& InDrawParams)
{
	Private::FDoodleMSAAResolveColorPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<Private::FDoodleMSAAResolveColorPS::FSampleCount>(InSceneColorMSAA->Desc.NumSamples);

	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	TShaderMapRef<FScreenPassVS> VertexShader(GlobalShaderMap);
	TShaderMapRef<Private::FDoodleMSAAResolveColorPS> PixelShader(GlobalShaderMap, PermutationVector);

	Private::FDoodleMSAAResolveColorPS::FParameters* const Parameters = InGraphBuilder.AllocParameters<Private::FDoodleMSAAResolveColorPS::FParameters>();
	Parameters->ColorTextureMS = InSceneColorMSAA;
	Parameters->RenderTargets[0] = FRenderTargetBinding(InOutputTexture, ERenderTargetLoadAction::ELoad);

	const FScreenPassTextureViewport InputViewport(InSceneColorMSAA->Desc.Extent, InDrawParams.ClippingRect);
	const FScreenPassTextureViewport OutputViewport(InOutputTexture->Desc.Extent, InDrawParams.ClippingRect);

	FRHIBlendState* const PremultipliedAlpha = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();

	AddDrawScreenPass(InGraphBuilder
		, RDG_EVENT_NAME("DoodleMSAAComposite")
		, FScreenPassViewInfo()
		, OutputViewport
		, InputViewport
		, VertexShader
		, PixelShader
		, PremultipliedAlpha
		, Parameters);
}

FRDGTexture* AddMSAAMaskResolvePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InMaskMSAA, const FSlateSceneDrawParams& InDrawParams)
{
	const FRDGTextureDesc ResolveDesc = FRDGTextureDesc::Create2D(InMaskMSAA->Desc.Extent
		, InMaskMSAA->Desc.Format
		, FClearValueBinding::Black
		, TexCreate_RenderTargetable | TexCreate_ShaderResource);

	FRDGTexture* const MaskResolve = InGraphBuilder.CreateTexture(ResolveDesc, TEXT("DoodleSelectionMaskResolve"));
	AddClearRenderTargetPass(InGraphBuilder, MaskResolve);

	Private::FDoodleMSAAResolveMaskPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<Private::FDoodleMSAAResolveMaskPS::FSampleCount>(InMaskMSAA->Desc.NumSamples);

	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	TShaderMapRef<FScreenPassVS> VertexShader(GlobalShaderMap);
	TShaderMapRef<Private::FDoodleMSAAResolveMaskPS> PixelShader(GlobalShaderMap, PermutationVector);

	Private::FDoodleMSAAResolveMaskPS::FParameters* const Parameters = InGraphBuilder.AllocParameters<Private::FDoodleMSAAResolveMaskPS::FParameters>();
	Parameters->MaskTextureMS = InMaskMSAA;
	Parameters->RenderTargets[0] = FRenderTargetBinding(MaskResolve, ERenderTargetLoadAction::ELoad);

	const FScreenPassTextureViewport InputViewport(InMaskMSAA->Desc.Extent, InDrawParams.ClippingRect);
	const FScreenPassTextureViewport OutputViewport(ResolveDesc.Extent, InDrawParams.ClippingRect);

	AddDrawScreenPass(InGraphBuilder
		, RDG_EVENT_NAME("DoodleSelectionMaskMSAAResolve")
		, FScreenPassViewInfo()
		, OutputViewport
		, InputViewport
		, VertexShader
		, PixelShader
		, TStaticBlendState<>::GetRHI()
		, Parameters);

	return MaskResolve;
}

void AddPrimitivesWireframe_RenderThread(FBatchedElements* InBatchedElements, const FGeometryScene& InGeometryScene, const FSlateSceneDrawParams& InDrawParams)
{
	InBatchedElements->AddReserveLines(InGeometryScene.Triangles.Num() * 3); // 3 lines per triangle

	auto GetPoint = [&InDrawParams, &InGeometryScene](int32 InIndex)
		{
			const FVector4f Position = Private::MakeVertexPosition(InGeometryScene.Vertices[InIndex], InDrawParams);
			return FVector(Position.X, Position.Y, 0.f);
		};

	constexpr FLinearColor WireframeColor(0.5f, 0.5f, 0.5f, 1.f);

	for (const FGeometryScene::FTriangle& Triangle : InGeometryScene.Triangles)
	{
		InBatchedElements->AddLine(GetPoint(Triangle.A), GetPoint(Triangle.B), WireframeColor, FHitProxyId());
		InBatchedElements->AddLine(GetPoint(Triangle.B), GetPoint(Triangle.C), WireframeColor, FHitProxyId());
		InBatchedElements->AddLine(GetPoint(Triangle.C), GetPoint(Triangle.A), WireframeColor, FHitProxyId());
	}
}

TConstArrayView<int32> GetSceneIndices(const FGeometryScene& InGeometryScene)
{
	return Private::ViewTrianglesAsIndices(InGeometryScene.Triangles);
}

TConstArrayView<int32> GetPrimitiveIndices(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex)
{
	const int32 TriangleStart = InGeometryScene.PrimitiveTriangleStarts[InPrimitiveIndex];
	const int32 TriangleEnd = Private::GetPrimitiveTriangleEnd(InGeometryScene, InPrimitiveIndex);

	return Private::ViewTrianglesAsIndices(TConstArrayView<FGeometryScene::FTriangle>(InGeometryScene.Triangles).Slice(TriangleStart, TriangleEnd - TriangleStart));
}

FGeometryDraw BuildGeometryDraw(FRDGBuilder& InGraphBuilder, const FGeometryScene& InGeometryScene, TConstArrayView<int32> InPrimitiveIndices)
{
	int32 VertexCount = 0;
	int32 IndexCount = 0;
	for (const int32 PrimitiveIndex : InPrimitiveIndices)
	{
		if (Private::IsValidPrimitiveIndex(InGeometryScene, PrimitiveIndex))
		{
			VertexCount += Private::GetPrimitiveVertexCount(InGeometryScene, PrimitiveIndex);
			IndexCount += GetPrimitiveIndices(InGeometryScene, PrimitiveIndex).Num();
		}
	}

	if (VertexCount <= 0 || IndexCount <= 0)
	{
		return {};
	}

	FVector2f* const Vertices = InGraphBuilder.AllocPODArray<FVector2f>(VertexCount);
	FLinearColor* const Colors = InGraphBuilder.AllocPODArray<FLinearColor>(VertexCount);
	int32* const Indices = InGraphBuilder.AllocPODArray<int32>(IndexCount);

	int32 VertexOffset = 0;
	int32 IndexOffset = 0;
	for (const int32 PrimitiveIndex : InPrimitiveIndices)
	{
		if (!Private::IsValidPrimitiveIndex(InGeometryScene, PrimitiveIndex))
		{
			continue;
		}

		const int32 VertexStart = InGeometryScene.PrimitiveVertexStarts[PrimitiveIndex];
		const int32 PrimitiveVertexCount = Private::GetPrimitiveVertexCount(InGeometryScene, PrimitiveIndex);

		FMemory::Memcpy(Vertices + VertexOffset, InGeometryScene.Vertices.GetData() + VertexStart, PrimitiveVertexCount * sizeof(FVector2f));
		FMemory::Memcpy(Colors + VertexOffset, InGeometryScene.VertexColors.GetData() + VertexStart, PrimitiveVertexCount * sizeof(FLinearColor));

		// Scene indices address the scene's vertices, so they shift by how far this primitive moved when it was packed
		const int32 PackedShift = VertexOffset - VertexStart;
		for (const int32 Index : GetPrimitiveIndices(InGeometryScene, PrimitiveIndex))
		{
			Indices[IndexOffset++] = Index + PackedShift;
		}

		VertexOffset += PrimitiveVertexCount;
	}

	FGeometryDraw Draw;
	Draw.Vertices = TConstArrayView<FVector2f>(Vertices, VertexCount);
	Draw.Colors = TConstArrayView<FLinearColor>(Colors, VertexCount);
	Draw.Indices = TConstArrayView<int32>(Indices, IndexCount);

	return Draw;
}

void AddGeometryPass_RenderThread(FRDGBuilder& InGraphBuilder
	, FRDGEventName&& InPassName
	, const FGeometryDraw& InDraw
	, FRDGTexture* InTargetTexture
	, FRDGTexture* InStencilTexture
	, const FGeometryRenderState& InRenderState
	, const FSlateSceneDrawParams& InDrawParams
	, float InGamma)
{
	if (InDraw.Indices.IsEmpty() || InDraw.Vertices.IsEmpty())
	{
		return;
	}

	// The indices address both streams, so a shorter color stream would have the GPU fetch past its end
	if (!ensureMsgf(InDraw.Colors.Num() >= InDraw.Vertices.Num()
		, TEXT("Tried to draw %d Doodle vertices against only %d vertex colors")
		, InDraw.Vertices.Num()
		, InDraw.Colors.Num()))
	{
		return;
	}

	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	const TShaderMapRef<Private::FDoodleGeometryVS> VertexShader(GlobalShaderMap);
	const TShaderMapRef<Private::FDoodleGeometryPS> PixelShader(GlobalShaderMap);

	Private::FDoodleGeometryParameters* const PassParams = InGraphBuilder.AllocParameters<Private::FDoodleGeometryParameters>();
	PassParams->CanvasTransform = Private::MakeCanvasTransform(InDrawParams);
	PassParams->ColorScale = InDraw.ColorScale;
	PassParams->ColorOffset = InDraw.ColorOffset;
	PassParams->Gamma = InGamma;
	PassParams->RenderTargets[0] = FRenderTargetBinding(InTargetTexture, ERenderTargetLoadAction::ELoad);

	if (InStencilTexture)
	{
		PassParams->RenderTargets.DepthStencil = FDepthStencilBinding(InStencilTexture
			, ERenderTargetLoadAction::ENoAction
			, ERenderTargetLoadAction::EClear
			, FExclusiveDepthStencil::DepthNop_StencilWrite);
	}

	InGraphBuilder.AddPass(MoveTemp(InPassName), PassParams, ERDGPassFlags::Raster,
		[PassParams, VertexShader, PixelShader, InDraw, InRenderState, CanvasRect = InDrawParams.CanvasRect, ClippingRect = InDrawParams.ClippingRect](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			const FBufferRHIRef PositionBuffer = RHIResourceUtils::CreateVertexBufferFromArray(RHICmdList, TEXT("DoodleGeometryPositions"), EBufferUsageFlags::Volatile, InDraw.Vertices);
			const FBufferRHIRef ColorBuffer = RHIResourceUtils::CreateVertexBufferFromArray(RHICmdList, TEXT("DoodleGeometryColors"), EBufferUsageFlags::Volatile, InDraw.Colors);
			const FBufferRHIRef IndexBuffer = RHIResourceUtils::CreateIndexBufferFromArray(RHICmdList, TEXT("DoodleGeometryIndices"), EBufferUsageFlags::Volatile, InDraw.Indices);

			RHICmdList.SetViewport(CanvasRect.Min.X, CanvasRect.Min.Y, 0.f, CanvasRect.Max.X, CanvasRect.Max.Y, 1.f);
			RHICmdList.SetScissorRect(/*bEnable*/true, ClippingRect.Min.X, ClippingRect.Min.Y, ClippingRect.Max.X, ClippingRect.Max.Y);

			FGraphicsPipelineStateInitializer PSOInit;
			RHICmdList.ApplyCachedRenderTargets(PSOInit);
			PSOInit.BlendState = InRenderState.BlendState;
			PSOInit.DepthStencilState = InRenderState.DepthStencilState;
			PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			PSOInit.PrimitiveType = PT_TriangleList;
			PSOInit.BoundShaderState.VertexDeclarationRHI = Private::GGeometryVertexDeclaration.VertexDeclarationRHI;
			PSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			PSOInit.BoundShaderState.PixelShaderRHI  = PixelShader.GetPixelShader();

			SetGraphicsPipelineState(RHICmdList, PSOInit, InRenderState.StencilRef);

			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), *PassParams);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *PassParams);

			RHICmdList.SetStreamSource(/*StreamIndex*/0, PositionBuffer, /*Offset*/0);
			RHICmdList.SetStreamSource(/*StreamIndex*/1, ColorBuffer, /*Offset*/0);

			RHICmdList.DrawIndexedPrimitive(IndexBuffer
				, /*BaseVertexIndex*/0
				, /*FirstInstance*/0
				, InDraw.Vertices.Num()
				, /*StartIndex*/0
				, InDraw.Indices.Num() / 3
				, /*NumInstances*/1);
		});
}

} // UE::Doodle
