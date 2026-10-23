// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSlateCanvasDrawerFunctions.h"
#include "Algo/IsSorted.h"
#include "BatchedElements.h"
#include "CanvasTypes.h"
#include "CommonRenderResources.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DoodleSlateSceneDrawParams.h"
#include "DynamicRHI.h"
#include "Geometry/DoodleGeoScene.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "MeshPassProcessor.h"
#include "Misc/Zip.h"
#include "PipelineStateCache.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RHIResourceUtils.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"

DEFINE_GPU_STAT(DoodleCanvas);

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
		SHADER_PARAMETER(float, Opacity)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileShader(Parameters);
	}
};
IMPLEMENT_GLOBAL_SHADER(FDoodleMSAAResolveColorPS, "/Plugin/Doodle/Private/DoodleMSAAResolve.usf", "ResolveColorPS", SF_Pixel);

class FDoodleCompositeColorPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleCompositeColorPS);
	SHADER_USE_PARAMETER_STRUCT(FDoodleCompositeColorPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ColorTexture)
		SHADER_PARAMETER(float, Opacity)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileShader(Parameters);
	}
};
IMPLEMENT_GLOBAL_SHADER(FDoodleCompositeColorPS, "/Plugin/Doodle/Private/DoodleMSAAResolve.usf", "CompositeColorPS", SF_Pixel);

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
	SHADER_PARAMETER_SRV(Buffer<float2>, PrimitiveTransforms)
	SHADER_PARAMETER(float, DisplayGamma)
	SHADER_PARAMETER(float, PrimitiveDepthStep)
	SHADER_PARAMETER(uint32, EraseSampleCount)
	SHADER_PARAMETER(uint32, ErasePrimitiveCount)
	SHADER_PARAMETER_SRV(Buffer<float4>, PrimitiveEraseFields)
	SHADER_PARAMETER_SRV(Buffer<uint>, PrimitiveEraseTileStarts)
	SHADER_PARAMETER_SRV(Buffer<int>, EraseTileSlots)
	SHADER_PARAMETER_SRV(Buffer<int>, EraseTileValues)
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

	/** Whether the draw erases its primitives */
	class FErase : SHADER_PERMUTATION_BOOL("DOODLE_ERASE");

	/** Whether the draw ignores the vertex colors for solid white */
	class FSolidColor : SHADER_PERMUTATION_BOOL("DOODLE_SOLID_COLOR");

	using FPermutationDomain = TShaderPermutationDomain<FErase, FSolidColor>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileShader(Parameters);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("DOODLE_ERASE_TILE_SIZE"), FGeometryEraseField::TileSize);
	}
};
IMPLEMENT_GLOBAL_SHADER(FDoodleGeometryPS, "/Plugin/Doodle/Private/DoodleGeometry.usf", "MainPS", SF_Pixel);

/** Uploads the given array into a typed buffer for shaders to read */
template<typename InElementType>
FShaderResourceViewRHIRef CreateTypedBufferView(FRHICommandListBase& InRHICmdList, const TCHAR* InName, TConstArrayView<InElementType> InElements, EPixelFormat InFormat)
{
	constexpr EBufferUsageFlags BufferUsage = EBufferUsageFlags::Static | EBufferUsageFlags::ShaderResource;

	const FBufferRHIRef Buffer = RHIResourceUtils::CreateVertexBufferFromArray(InRHICmdList, InName, BufferUsage, InElements);

	return InRHICmdList.CreateShaderResourceView(Buffer
		, FRHIViewDesc::CreateBufferSRV()
			.SetType(FRHIViewDesc::EBufferType::Typed)
			.SetFormat(InFormat));
}

/** Copies the given range starts, followed by the given end */
TArray<uint32> MakeShaderRangeStarts(TConstArrayView<int32> InStarts, int32 InEnd)
{
	TArray<uint32> Starts;
	Starts.Reserve(InStarts.Num() + 1);
	for (const int32 Start : InStarts)
	{
		Starts.Add(static_cast<uint32>(Start));
	}
	Starts.Add(static_cast<uint32>(InEnd));
	return Starts;
}

class FGeometryVertexDeclaration : public FRenderResource
{
public:
	//~ Begin FRenderResource
	virtual void InitRHI(FRHICommandListBase& RHICmdList) override
	{
		FVertexDeclarationElementList Elements;
		Elements.Add(FVertexElement(/*StreamIndex*/0, /*Offset*/0, VET_Float2, /*AttributeIndex*/0, sizeof(FVector2f)));
		Elements.Add(FVertexElement(/*StreamIndex*/1, /*Offset*/0, VET_Float4, /*AttributeIndex*/1, sizeof(FLinearColor)));
		Elements.Add(FVertexElement(/*StreamIndex*/2, /*Offset*/0, VET_UInt, /*AttributeIndex*/2, sizeof(uint32)));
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

/** Gets the primitive of each vertex of the scene */
TArray<uint32> MakeVertexPrimitiveIndices(const FGeometryScene& InGeometryScene)
{
	const TConstArrayView<int32> VertexStarts = InGeometryScene.PrimitiveVertexStarts;
	const int32 VertexCount = InGeometryScene.Vertices.Num();

	TArray<uint32> PrimitiveIndices;
	PrimitiveIndices.SetNumZeroed(VertexCount);

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < VertexStarts.Num(); ++PrimitiveIndex)
	{
		const int32 VertexStart = FMath::Clamp(VertexStarts[PrimitiveIndex], 0, VertexCount);
		const int32 VertexEnd = VertexStarts.IsValidIndex(PrimitiveIndex + 1) ? FMath::Clamp(VertexStarts[PrimitiveIndex + 1], VertexStart, VertexCount) : VertexCount;

		for (int32 VertexIndex = VertexStart; VertexIndex < VertexEnd; ++VertexIndex)
		{
			PrimitiveIndices[VertexIndex] = static_cast<uint32>(PrimitiveIndex);
		}
	}

	return PrimitiveIndices;
}

/** Creates a depth stencil the size of the target */
FRDGTexture* CreateDepthStencil(FRDGBuilder& InGraphBuilder, FRDGTexture* InTargetTexture, uint16 InSampleCount, const TCHAR* InName)
{
	const FRDGTextureDesc DepthStencilDesc = FRDGTextureDesc::Create2D(InTargetTexture->Desc.Extent
		, PF_DepthStencil
		, FClearValueBinding::DepthZero
		, TexCreate_DepthStencilTargetable
		, /*NumMips*/1
		, InSampleCount);

	return InGraphBuilder.CreateTexture(DepthStencilDesc, InName);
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

FRHIBlendState* GetSceneBlendState()
{
	return TStaticBlendState<CW_RGBA, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
}

FRHIDepthStencilState* GetPrimitiveDepthStencilState()
{
	constexpr bool bEnableDepthWrite = true;
	return TStaticDepthStencilState<bEnableDepthWrite, CF_Greater>::GetRHI();
}

FRDGTexture* CreateSceneColor(FRDGBuilder& InGraphBuilder, FRDGTexture* InOutputTexture, uint16 InSampleCount)
{
	const FRDGTextureDesc SceneColorDesc = FRDGTextureDesc::Create2D(InOutputTexture->Desc.Extent
		, PF_FloatRGBA
		, FClearValueBinding::Transparent
		, TexCreate_RenderTargetable | TexCreate_ShaderResource
		, /*NumMips*/1
		, InSampleCount);

	FRDGTexture* const SceneColor = InGraphBuilder.CreateTexture(SceneColorDesc, InSampleCount > 1 ? TEXT("DoodleColorMS") : TEXT("DoodleColor"));

	FRDGTextureClearInfo ClearInfo;
	ClearInfo.ClearColor = FLinearColor::Transparent;
	AddClearRenderTargetPass(InGraphBuilder, SceneColor, ClearInfo);

	return SceneColor;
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
	return InMSAASampleCount > 1
		? Private::CreateDepthStencil(InGraphBuilder, InTargetTexture, InMSAASampleCount, TEXT("DoodleMSAACoverageStencil"))
		: nullptr;
}

FRDGTexture* CreatePrimitiveDepth(FRDGBuilder& InGraphBuilder, FRDGTexture* InTargetTexture, uint16 InSampleCount)
{
	return Private::CreateDepthStencil(InGraphBuilder, InTargetTexture, InSampleCount, TEXT("DoodlePrimitiveDepth"));
}

void AddBatchedElementsPass_RenderThread(FRDGBuilder& InGraphBuilder
	, FRDGEventName&& InPassName
	, FBatchedElements* InBatchedElements
	, FRDGTexture* InTargetTexture
	, const FMeshPassProcessorRenderState& InRenderState
	, const FSceneView* InView
	, const FSlateSceneDrawParams& InDrawParams
	, float InDisplayGamma)
{
	FRenderTargetParameters* const PassParams = InGraphBuilder.AllocParameters<FRenderTargetParameters>();
	PassParams->RenderTargets[0] = FRenderTargetBinding(InTargetTexture, ERenderTargetLoadAction::ELoad);

	InGraphBuilder.AddPass(MoveTemp(InPassName), PassParams, ERDGPassFlags::Raster,
		[InBatchedElements, InView, InRenderState, CanvasRect = InDrawParams.CanvasRect, ClippingRect = InDrawParams.ClippingRect, InDisplayGamma](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(CanvasRect.Min.X, CanvasRect.Min.Y, 0.f, CanvasRect.Max.X, CanvasRect.Max.Y, 1.f);
			RHICmdList.SetScissorRect(/*bEnable*/true, ClippingRect.Min.X, ClippingRect.Min.Y, ClippingRect.Max.X, ClippingRect.Max.Y);

			// FBatchedElements takes the inverse of the display gamma
			InBatchedElements->Draw(RHICmdList, InRenderState, *InView, /*bHitTesting*/false, 1.f / InDisplayGamma);
		});
}

void AddMSAACompositePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneColorMSAA, FRDGTexture* InOutputTexture, const FSlateSceneDrawParams& InDrawParams, float InOpacity)
{
	Private::FDoodleMSAAResolveColorPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<Private::FDoodleMSAAResolveColorPS::FSampleCount>(InSceneColorMSAA->Desc.NumSamples);

	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	TShaderMapRef<FScreenPassVS> VertexShader(GlobalShaderMap);
	TShaderMapRef<Private::FDoodleMSAAResolveColorPS> PixelShader(GlobalShaderMap, PermutationVector);

	Private::FDoodleMSAAResolveColorPS::FParameters* const Parameters = InGraphBuilder.AllocParameters<Private::FDoodleMSAAResolveColorPS::FParameters>();
	Parameters->ColorTextureMS = InSceneColorMSAA;
	Parameters->Opacity = InOpacity;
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

void AddCompositePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneColor, FRDGTexture* InOutputTexture, const FSlateSceneDrawParams& InDrawParams, float InOpacity)
{
	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	TShaderMapRef<FScreenPassVS> VertexShader(GlobalShaderMap);
	TShaderMapRef<Private::FDoodleCompositeColorPS> PixelShader(GlobalShaderMap);

	Private::FDoodleCompositeColorPS::FParameters* const Parameters = InGraphBuilder.AllocParameters<Private::FDoodleCompositeColorPS::FParameters>();
	Parameters->ColorTexture = InSceneColor;
	Parameters->Opacity = InOpacity;
	Parameters->RenderTargets[0] = FRenderTargetBinding(InOutputTexture, ERenderTargetLoadAction::ELoad);

	const FScreenPassTextureViewport InputViewport(InSceneColor->Desc.Extent, InDrawParams.ClippingRect);
	const FScreenPassTextureViewport OutputViewport(InOutputTexture->Desc.Extent, InDrawParams.ClippingRect);

	FRHIBlendState* const PremultipliedAlpha = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();

	AddDrawScreenPass(InGraphBuilder
		, RDG_EVENT_NAME("DoodleComposite")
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

void AddPrimitivesWireframe_RenderThread(FBatchedElements* InBatchedElements, const FGeometryScene& InGeometryScene, TConstArrayView<FTransform2f> InPrimitiveTransforms, const FSlateSceneDrawParams& InDrawParams)
{
	InBatchedElements->AddReserveLines(InGeometryScene.Triangles.Num() * 3); // 3 lines per triangle

	constexpr FLinearColor WireframeColor(0.5f, 0.5f, 0.5f, 1.f);

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < InPrimitiveTransforms.Num() && Private::IsValidPrimitiveIndex(InGeometryScene, PrimitiveIndex); ++PrimitiveIndex)
	{
		const FTransform2f& Transform = InPrimitiveTransforms[PrimitiveIndex];

		auto GetPoint = [&InDrawParams, &InGeometryScene, &Transform](int32 InIndex)
			{
				const FVector4f Position = Private::MakeVertexPosition(Transform.TransformPoint(InGeometryScene.Vertices[InIndex]), InDrawParams);
				return FVector(Position.X, Position.Y, 0.f);
			};

		const int32 TriangleStart = InGeometryScene.PrimitiveTriangleStarts[PrimitiveIndex];
		const int32 TriangleEnd = Private::GetPrimitiveTriangleEnd(InGeometryScene, PrimitiveIndex);

		for (const FGeometryScene::FTriangle& Triangle : TConstArrayView<FGeometryScene::FTriangle>(InGeometryScene.Triangles).Slice(TriangleStart, TriangleEnd - TriangleStart))
		{
			InBatchedElements->AddLine(GetPoint(Triangle.A), GetPoint(Triangle.B), WireframeColor, FHitProxyId());
			InBatchedElements->AddLine(GetPoint(Triangle.B), GetPoint(Triangle.C), WireframeColor, FHitProxyId());
			InBatchedElements->AddLine(GetPoint(Triangle.C), GetPoint(Triangle.A), WireframeColor, FHitProxyId());
		}
	}
}

FGeometrySceneBuffers CreateGeometrySceneBuffers(FRHICommandListBase& InRHICmdList, const FGeometryScene& InGeometryScene)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::CreateGeometrySceneBuffers);

	if (InGeometryScene.Vertices.IsEmpty() || InGeometryScene.Triangles.IsEmpty())
	{
		return {};
	}

	if (!ensureMsgf(InGeometryScene.VertexColors.Num() >= InGeometryScene.Vertices.Num()
		, TEXT("Tried to upload %d Doodle vertices against only %d vertex colors")
		, InGeometryScene.Vertices.Num()
		, InGeometryScene.VertexColors.Num()))
	{
		return {};
	}

	FGeometrySceneBuffers Buffers;
	Buffers.Positions = RHIResourceUtils::CreateVertexBufferFromArray(InRHICmdList, TEXT("DoodleGeometryPositions"), EBufferUsageFlags::Static, MakeConstArrayView(InGeometryScene.Vertices));
	Buffers.Colors = RHIResourceUtils::CreateVertexBufferFromArray(InRHICmdList, TEXT("DoodleGeometryColors"), EBufferUsageFlags::Static, MakeConstArrayView(InGeometryScene.VertexColors));
	Buffers.PrimitiveIndices = RHIResourceUtils::CreateVertexBufferFromArray(InRHICmdList, TEXT("DoodleGeometryPrimitiveIndices"), EBufferUsageFlags::Static, MakeConstArrayView(Private::MakeVertexPrimitiveIndices(InGeometryScene)));
	Buffers.Indices = RHIResourceUtils::CreateIndexBufferFromArray(InRHICmdList, TEXT("DoodleGeometryIndices"), EBufferUsageFlags::Static, Private::ViewTrianglesAsIndices(InGeometryScene.Triangles));
	Buffers.NumVertices = static_cast<uint32>(InGeometryScene.Vertices.Num());
	return Buffers;
}

FGeometryEraseBuffers CreateGeometryEraseBuffers(FRHICommandListBase& InRHICmdList, const FGeometrySceneErase& InGeometryErase)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::CreateGeometryEraseBuffers);

	if (InGeometryErase.TileSlots.IsEmpty())
	{
		return {};
	}

	// Erase field of each primitive. xy is the point at the corner of the first tile, z is one over the spacing, and w is the width in tiles.
	TArray<FVector4f> PrimitiveFields;
	PrimitiveFields.Reserve(InGeometryErase.PrimitiveFields.Num());
	for (const FGeometryEraseField& Field : InGeometryErase.PrimitiveFields)
	{
		PrimitiveFields.Emplace(Field.Origin.X, Field.Origin.Y, Field.Spacing > 0.f ? 1.f / Field.Spacing : 0.f, static_cast<float>(Field.Width));
	}

	// A buffer can't be empty. There are no values when every tile is fully erased.
	constexpr int8 NoTileValue = 0;
	const TConstArrayView<int8> TileValues = InGeometryErase.TileValues.IsEmpty() ? MakeConstArrayView(&NoTileValue, 1) : MakeConstArrayView(InGeometryErase.TileValues);

	const TArray<uint32> PrimitiveTileStarts = Private::MakeShaderRangeStarts(InGeometryErase.PrimitiveTileStarts, InGeometryErase.TileSlots.Num());

	FGeometryEraseBuffers Buffers;
	Buffers.PrimitiveFields = Private::CreateTypedBufferView(InRHICmdList, TEXT("DoodlePrimitiveEraseFields"), MakeConstArrayView(PrimitiveFields), PF_A32B32G32R32F);
	Buffers.PrimitiveTileStarts = Private::CreateTypedBufferView(InRHICmdList, TEXT("DoodlePrimitiveEraseTileStarts"), MakeConstArrayView(PrimitiveTileStarts), PF_R32_UINT);
	Buffers.TileSlots = Private::CreateTypedBufferView(InRHICmdList, TEXT("DoodleEraseTileSlots"), MakeConstArrayView(InGeometryErase.TileSlots), PF_R32_SINT);
	Buffers.TileValues = Private::CreateTypedBufferView(InRHICmdList, TEXT("DoodleEraseTileValues"), TileValues, PF_R8_SINT);
	Buffers.PrimitiveCount = static_cast<uint32>(InGeometryErase.PrimitiveFields.Num());
	return Buffers;
}

FShaderResourceViewRHIRef CreatePrimitiveTransformsBuffer(FRHICommandListBase& InRHICmdList, TConstArrayView<FTransform2f> InPrimitiveTransforms)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::CreatePrimitiveTransformsBuffer);

	if (InPrimitiveTransforms.IsEmpty())
	{
		return {};
	}

	// Laid out as DoodleGeometry.usf reads PrimitiveTransforms, which only has a translation per primitive
	TArray<FVector2f> PackedTransforms;
	PackedTransforms.Reserve(InPrimitiveTransforms.Num());

	for (const FTransform2f& Transform : InPrimitiveTransforms)
	{
		ensureMsgf(Transform.GetMatrix().IsIdentity(), TEXT("Doodle primitive transforms are uploaded as translations only. Upload their matrix too, and read it in DoodleGeometry.usf."));
		PackedTransforms.Emplace(Transform.GetTranslation());
	}

	const FBufferRHIRef Buffer = RHIResourceUtils::CreateVertexBufferFromArray(InRHICmdList
		, TEXT("DoodlePrimitiveTransforms")
		, EBufferUsageFlags::Static | EBufferUsageFlags::ShaderResource
		, MakeConstArrayView(PackedTransforms));

	return InRHICmdList.CreateShaderResourceView(Buffer
		, FRHIViewDesc::CreateBufferSRV()
			.SetType(FRHIViewDesc::EBufferType::Typed)
			.SetFormat(PF_G32R32F));
}

TConstArrayView<FGeometryIndexRange> MakeSceneIndexRanges(FRDGBuilder& InGraphBuilder, const FGeometryScene& InGeometryScene)
{
	if (InGeometryScene.Triangles.IsEmpty())
	{
		return {};
	}

	FGeometryIndexRange* const Range = InGraphBuilder.AllocPOD<FGeometryIndexRange>();
	Range->StartIndex = 0;
	Range->NumPrimitives = static_cast<uint32>(InGeometryScene.Triangles.Num());
	return TConstArrayView<FGeometryIndexRange>(Range, 1);
}

TConstArrayView<FGeometryIndexRange> MakePrimitiveIndexRanges(FRDGBuilder& InGraphBuilder, const FGeometryScene& InGeometryScene, TConstArrayView<int32> InPrimitiveIndices)
{
	if (InPrimitiveIndices.IsEmpty())
	{
		return {};
	}

	// Sorted, so drawing by depth works and neighbors merge into one range
	TArray<int32> SortedIndices(InPrimitiveIndices);
	SortedIndices.Sort();

	FGeometryIndexRange* const Ranges = InGraphBuilder.AllocPODArray<FGeometryIndexRange>(SortedIndices.Num());
	int32 RangeCount = 0;

	for (const int32 PrimitiveIndex : SortedIndices)
	{
		if (!Private::IsValidPrimitiveIndex(InGeometryScene, PrimitiveIndex))
		{
			continue;
		}

		const int32 TriangleStart = InGeometryScene.PrimitiveTriangleStarts[PrimitiveIndex];
		const int32 TriangleCount = Private::GetPrimitiveTriangleEnd(InGeometryScene, PrimitiveIndex) - TriangleStart;
		if (TriangleCount <= 0)
		{
			continue;
		}

		const uint32 StartIndex = static_cast<uint32>(TriangleStart) * 3;

		// Primitives next to each other in the scene have their triangles next to each other, so they draw as one range
		if (RangeCount > 0)
		{
			FGeometryIndexRange& LastRange = Ranges[RangeCount - 1];
			if (LastRange.StartIndex + LastRange.NumPrimitives * 3 == StartIndex)
			{
				LastRange.NumPrimitives += static_cast<uint32>(TriangleCount);
				continue;
			}
		}

		Ranges[RangeCount++] = FGeometryIndexRange
			{
				.StartIndex = StartIndex,
				.NumPrimitives = static_cast<uint32>(TriangleCount),
			};
	}

	return TConstArrayView<FGeometryIndexRange>(Ranges, RangeCount);
}

void AddGeometryPass_RenderThread(FRDGBuilder& InGraphBuilder
	, FRDGEventName&& InPassName
	, const FGeometryDraw& InDraw
	, FRDGTexture* InTargetTexture
	, FRDGTexture* InDepthStencilTexture
	, const FGeometryRenderState& InRenderState
	, const FSlateSceneDrawParams& InDrawParams
	, float InDisplayGamma)
{
	if (!InDraw.Buffers.IsValid() || !InDraw.PrimitiveTransforms.IsValid() || InDraw.Ranges.IsEmpty())
	{
		return;
	}

	const bool bWritesPrimitiveDepth = InRenderState.DepthPrimitiveCount > 0;
	ensureMsgf(!bWritesPrimitiveDepth || InDepthStencilTexture, TEXT("Doodle geometry pass ordering primitives by depth has no depth target bound"));
	ensureMsgf(!bWritesPrimitiveDepth || Algo::IsSortedBy(InDraw.Ranges, &FGeometryIndexRange::StartIndex), TEXT("Doodle geometry pass ordering primitives by depth has to draw its ranges in order"));

	constexpr int32 MaxDepthPrimitiveCount = 1 << 22;
	ensureMsgf(InRenderState.DepthPrimitiveCount < MaxDepthPrimitiveCount, TEXT("Doodle geometry pass orders by depth. There are %d, more than the %d a float can tell apart"), InRenderState.DepthPrimitiveCount, MaxDepthPrimitiveCount);

	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	Private::FDoodleGeometryPS::FPermutationDomain PixelShaderPermutation;
	PixelShaderPermutation.Set<Private::FDoodleGeometryPS::FErase>(InDraw.EraseBuffers.IsValid());
	PixelShaderPermutation.Set<Private::FDoodleGeometryPS::FSolidColor>(InDraw.bSolidColor);

	const TShaderMapRef<Private::FDoodleGeometryVS> VertexShader(GlobalShaderMap);
	const TShaderMapRef<Private::FDoodleGeometryPS> PixelShader(GlobalShaderMap, PixelShaderPermutation);

	Private::FDoodleGeometryParameters* const PassParams = InGraphBuilder.AllocParameters<Private::FDoodleGeometryParameters>();
	PassParams->CanvasTransform = Private::MakeCanvasTransform(InDrawParams);
	PassParams->PrimitiveTransforms = InDraw.PrimitiveTransforms.GetReference();
	PassParams->DisplayGamma = InDisplayGamma;
	PassParams->PrimitiveDepthStep = bWritesPrimitiveDepth ? 1.f / static_cast<float>(InRenderState.DepthPrimitiveCount + 1) : 0.f;
	PassParams->RenderTargets[0] = FRenderTargetBinding(InTargetTexture, ERenderTargetLoadAction::ELoad);

	// Null for draws without erase data, whose pixel shader permutation doesn't read them
	const FGeometryEraseBuffers& EraseBuffers = InDraw.EraseBuffers;
	PassParams->EraseSampleCount = InTargetTexture->Desc.NumSamples;
	PassParams->ErasePrimitiveCount = EraseBuffers.PrimitiveCount;
	PassParams->PrimitiveEraseFields = EraseBuffers.PrimitiveFields.GetReference();
	PassParams->PrimitiveEraseTileStarts = EraseBuffers.PrimitiveTileStarts.GetReference();
	PassParams->EraseTileSlots = EraseBuffers.TileSlots.GetReference();
	PassParams->EraseTileValues = EraseBuffers.TileValues.GetReference();

	if (InDepthStencilTexture)
	{
		// The primitive depths only order the primitives of this pass
		PassParams->RenderTargets.DepthStencil = FDepthStencilBinding(InDepthStencilTexture
			, bWritesPrimitiveDepth ? ERenderTargetLoadAction::EClear : ERenderTargetLoadAction::ENoAction
			, bWritesPrimitiveDepth ? ERenderTargetLoadAction::ENoAction : ERenderTargetLoadAction::EClear
			, bWritesPrimitiveDepth ? FExclusiveDepthStencil::DepthWrite_StencilNop : FExclusiveDepthStencil::DepthNop_StencilWrite);
	}

	InGraphBuilder.AddPass(MoveTemp(InPassName), PassParams, ERDGPassFlags::Raster,
		[PassParams, VertexShader, PixelShader, InDraw, InRenderState, CanvasRect = InDrawParams.CanvasRect, ClippingRect = InDrawParams.ClippingRect](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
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

			SetGraphicsPipelineState(RHICmdList, PSOInit, /*StencilRef*/0);

			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), *PassParams);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *PassParams);

			RHICmdList.SetStreamSource(/*StreamIndex*/0, InDraw.Buffers.Positions, /*Offset*/0);
			RHICmdList.SetStreamSource(/*StreamIndex*/1, InDraw.Buffers.Colors, /*Offset*/0);
			RHICmdList.SetStreamSource(/*StreamIndex*/2, InDraw.Buffers.PrimitiveIndices, /*Offset*/0);

			for (const FGeometryIndexRange& Range : InDraw.Ranges)
			{
				RHICmdList.DrawIndexedPrimitive(InDraw.Buffers.Indices
					, /*BaseVertexIndex*/0
					, /*FirstInstance*/0
					, InDraw.Buffers.NumVertices
					, Range.StartIndex
					, Range.NumPrimitives
					, /*NumInstances*/1);
			}
		});
}

} // UE::Doodle
