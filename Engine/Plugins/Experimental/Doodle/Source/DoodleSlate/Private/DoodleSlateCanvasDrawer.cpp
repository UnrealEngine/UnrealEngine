// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSlateCanvasDrawer.h"
#include "BatchedElements.h"
#include "CanvasTypes.h"
#include "CommonRenderResources.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DoodleLog.h"
#include "DoodleViewFunctions.h"
#include "Geometry/DoodleGeo.h"
#include "Geometry/DoodleGeoScene.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "Misc/EnumerateRange.h"
#include "Misc/Zip.h"
#include "RHIGlobals.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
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
FAutoConsoleVariableRef CVarSlateElementsMSAASampleCount(TEXT("Doodle.Slate.MSAASampleCount")
	, SlateElementsMSAAQuality
	, TEXT("MSAA sample quality for Doodle Slate Elements. Values can be in the range [0, 3] where 0 disables MSAA and 3 is the highest quality MSAA.")
	, ECVF_RenderThreadSafe);

/** Rounds the requested MSAA sample count down to a supported power-of-two in [1, 8]. */
uint16 GetMSAASampleCount()
{
	return 1 << FMath::Clamp(SlateElementsMSAAQuality, 0, 3);
}

/** Minimal FRenderTarget that points an FCanvas at the RDG output texture for the current draw pass. */
class FSlateElementsCanvasRenderTarget : public FRenderTarget
{
public:
	explicit FSlateElementsCanvasRenderTarget(FRDGTexture* InTexture, FIntRect InRect)
		: RDGTexture(InTexture)
		, SizeXY(InRect.Size())
	{
	}

	FIntPoint GetSizeXY() const override
	{
		return SizeXY;
	}
	FRDGTexture* GetRenderTargetTexture(FRDGBuilder&) const override
	{
		return RDGTexture;
	}

private:
	FRDGTexture* RDGTexture = nullptr;
	FIntPoint SizeXY;
};

class FDoodleOutlinePS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDoodleOutlinePS);
	SHADER_USE_PARAMETER_STRUCT(FDoodleOutlinePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, MaskTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, MaskSampler)
		SHADER_PARAMETER(FLinearColor, OutlineColor)
		SHADER_PARAMETER(int32, OutlineThickness)
		SHADER_PARAMETER(FVector2f, TexelSize)
		SHADER_PARAMETER(float, DisplayGamma)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FDoodleOutlinePS, "/Plugin/Doodle/Private/DoodleOutline.usf", "MainPS", SF_Pixel);

FVector4f MakeVertexPosition(FVector2f InVertex, const FSlateSceneDrawParams& InDrawParams)
{
	const FVector2f Position = InVertex * InDrawParams.GeometryScale + InDrawParams.GeometryOffset;
	return FVector4f(Position.X, Position.Y, 0.f, 1.f);
}

/**
 * Mirrors the value of FBatchedElements::MaxMeshVerticesAllowed.
 * TODO: add call from FBatchedElements to avoid relying on a mirror that could diverge later.
 */
int32 GetMaxBatchVertexCount()
{
	return FMath::Min<int32>(MAX_uint16, GDrawUPVertexCheckCount / static_cast<int32>(sizeof(FSimpleElementVertex)));
}

/**
 * Returns the maximum number of indices a run may spend.
 * @see FBatchedElements::AddTriangleExtensive
 * TODO: add call from FBatchedElements to avoid relying on a mirror that could diverge later.
 */
int32 GetMaxBatchIndexCount()
{
	// -1 as the element's admission test is exclusive, -3 for the zero-area triangle that opens it
	return GDrawUPIndexCheckCount / static_cast<int32>(sizeof(int32)) - 1 - 3;
}

/** Returns the end range of vertices the primitive at the given index occupies in the geometry scene. */
int32 GetPrimitiveVertexEnd(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex)
{
	const TConstArrayView<int32> VertexStarts = InGeometryScene.PrimitiveVertexStarts;
	return VertexStarts.IsValidIndex(InPrimitiveIndex + 1)
		? VertexStarts[InPrimitiveIndex + 1]
		: InGeometryScene.Vertices.Num();
}

/** Returns the end range of triangles the primitive at the given index occupies in the geometry scene. */
int32 GetPrimitiveTriangleEnd(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex)
{
	const TConstArrayView<int32> TriangleStarts = InGeometryScene.PrimitiveTriangleStarts;
	return TriangleStarts.IsValidIndex(InPrimitiveIndex + 1)
		? TriangleStarts[InPrimitiveIndex + 1]
		: InGeometryScene.Triangles.Num();
}

/**
 * Returns whether the primitive at the given index has both a vertex and a triangle range in the geometry scene.
 * Only selections need this, as they carry indices from the game thread that can outlive the scene they were taken from.
 * Drawing walks the scene's own primitives, which are in range by construction.
 */
bool IsValidPrimitiveIndex(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex)
{
	return InGeometryScene.PrimitiveVertexStarts.IsValidIndex(InPrimitiveIndex)
		&& InGeometryScene.PrimitiveTriangleStarts.IsValidIndex(InPrimitiveIndex);
}

} // Anonymous namespace
} // Private

bool FSlateSceneDrawParams::Equals(const FSlateSceneDrawParams& InOther) const
{
	constexpr float Tolerance = UE_KINDA_SMALL_NUMBER;

	return CanvasRect == InOther.CanvasRect
		&& ClippingRect == InOther.ClippingRect
		&& Viewport.Equals(InOther.Viewport, Tolerance)
		&& FMath::IsNearlyEqual(DPIScale, InOther.DPIScale, Tolerance)
		&& FMath::IsNearlyEqual(GeometryScale, InOther.GeometryScale, Tolerance)
		&& GeometryOffset.Equals(InOther.GeometryOffset, Tolerance)
		&& SelectionOutlineColor.Equals(InOther.SelectionOutlineColor, Tolerance)
		&& FMath::IsNearlyEqual(SelectionOutlineThickness, InOther.SelectionOutlineThickness, Tolerance)
		&& bDrawSelectionOutline == InOther.bDrawSelectionOutline
		&& SizeMode == InOther.SizeMode;
}

FSlateCanvasDrawer::FSlateCanvasDrawer()
	: GeometryScene(MakeShared<FGeometryScene>())
{
}

void FSlateCanvasDrawer::SetDrawParams_RenderThread(FSlateSceneDrawParams InDrawParams)
{
	DrawParams = MoveTemp(InDrawParams);
}

void FSlateCanvasDrawer::SetGeometryScene_RenderThread(TSharedRef<const FGeometryScene> InGeometryScene)
{
	// Guard against unexpected re-entry when using the GeometryScene. bGeometrySceneGuard is expected to always return false here.
	if (!ensureMsgf(!bGeometrySceneGuard, TEXT("Tried to set GeometryScene while it is being processed by another function in this drawer")))
	{
		return;
	}

	// Drawing bounds both range arrays with a single primitive count, so ranges that disagree would be indexed out of bounds
	if (!ensureMsgf(InGeometryScene->PrimitiveVertexStarts.Num() == InGeometryScene->PrimitiveTriangleStarts.Num()
		, TEXT("Tried to set a GeometryScene with %d vertex ranges against %d triangle ranges")
		, InGeometryScene->PrimitiveVertexStarts.Num()
		, InGeometryScene->PrimitiveTriangleStarts.Num()))
	{
		return;
	}

	GeometryScene = MoveTemp(InGeometryScene);
}

void FSlateCanvasDrawer::SetSelectedPrimitives_RenderThread(TArray<int32> InSelectedPrimitives)
{
	SelectedPrimitives = MoveTemp(InSelectedPrimitives);
}

void FSlateCanvasDrawer::Draw_RenderThread(FRDGBuilder& InGraphBuilder, const FDrawPassInputs& InInputs)
{
	if (!InInputs.OutputTexture || DrawParams.CanvasRect.Area() <= 0 || GeometryScene->Vertices.IsEmpty())
	{
		return;
	}

	const uint16 MSAASampleCount = Private::GetMSAASampleCount();
	const bool bDebugWireframe   = Private::bSlateElementsDebugWireframe;

	const bool bUseMSAA = MSAASampleCount > 1 && !bDebugWireframe && RHISupportsMSAA(GMaxRHIShaderPlatform);

	FRDGTextureMSAA SceneColorMSAA;
	FRDGTexture* SceneColorTexture = InInputs.OutputTexture;
	if (bUseMSAA)
	{
		const FRDGTextureDesc TextureMSAADesc = FRDGTextureDesc::Create2D(InInputs.OutputTexture->Desc.Extent
			, PF_FloatRGBA
			, FClearValueBinding::Transparent
			, TexCreate_RenderTargetable | TexCreate_ShaderResource
			, /*NumMips*/1
			, MSAASampleCount);

		SceneColorMSAA = CreateTextureMSAA(InGraphBuilder, TextureMSAADesc, TEXT("DoodleColorMS"), TEXT("DoodleColorResolve"), TexCreate_None);
		SceneColorTexture = SceneColorMSAA.Target;

		FRDGTextureClearInfo ClearInfo;
		ClearInfo.ClearColor = FLinearColor::Transparent;
		AddClearRenderTargetPass(InGraphBuilder, SceneColorMSAA.Target, ClearInfo);
	}

	Private::FSlateElementsCanvasRenderTarget* const RenderTarget = InGraphBuilder.AllocObject<Private::FSlateElementsCanvasRenderTarget>(SceneColorTexture, DrawParams.CanvasRect);

	FCanvas* const Canvas = InGraphBuilder.AllocObject<FCanvas>(RenderTarget, /*HitProxyConsumer*/nullptr, FGameTime(), GMaxRHIShaderPlatform, /*DPIScale*/DrawParams.DPIScale);

	Canvas->SetRenderTargetRect(DrawParams.CanvasRect);
	Canvas->SetRenderTargetScissorRect(DrawParams.ClippingRect);

	if (bDebugWireframe)
	{
		AddPrimitivesWireframe_RenderThread(Canvas->GetBatchedElements(FCanvas::ET_Line));
		Canvas->Flush_RenderThread(InGraphBuilder, true);
	}
	else
	{
		// A batch can address a limited number vertices, so the scene is drawn as runs of primitives that fit one batch.
		// Flushing between runs restarts the batch vertex indices, which is what keeps the draw order.
		const ESimpleElementBlendMode BlendMode = bUseMSAA ? SE_BLEND_AlphaBlend : SE_BLEND_Translucent;
		const int32 PrimitiveCount = GeometryScene->PrimitiveVertexStarts.Num();

		for (int32 FirstPrimitive = 0; FirstPrimitive < PrimitiveCount; )
		{
			const int32 BatchPrimitiveCount = GetBatchPrimitiveCount(FirstPrimitive);

			AddPrimitives_RenderThread(Canvas->GetBatchedElements(FCanvas::ET_Triangle), BlendMode, FirstPrimitive, BatchPrimitiveCount);
			Canvas->Flush_RenderThread(InGraphBuilder, true);

			FirstPrimitive += BatchPrimitiveCount;
		}
	}

	AddSelectionOutlinePass_RenderThread(InGraphBuilder, SceneColorTexture, bUseMSAA ? MSAASampleCount : 1);

	if (bUseMSAA)
	{
		// Resolve MSAA pass (only if the textures are actually different)
		if (SceneColorMSAA.IsSeparate())
		{
			FRenderTargetParameters* const ResolveParams = InGraphBuilder.AllocParameters<FRenderTargetParameters>();
			ResolveParams->RenderTargets[0] = FRenderTargetBinding(SceneColorMSAA.Target, SceneColorMSAA.Resolve, ERenderTargetLoadAction::ELoad);
			ResolveParams->RenderTargets.ResolveRect = FResolveRect(DrawParams.ClippingRect);

			InGraphBuilder.AddPass(RDG_EVENT_NAME("DoodleMSAAResolve"), ResolveParams, ERDGPassFlags::Raster,
				[](FRDGAsyncTask, FRHICommandList&)
				{
				});
		}

		FRHIBlendState* const PremultipliedAlpha = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();

		FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

		TShaderMapRef<FScreenPassVS> VertexShader(GlobalShaderMap);
		TShaderMapRef<FCopyRectPS> PixelShader(GlobalShaderMap);

		FCopyRectPS::FParameters* const Parameters = InGraphBuilder.AllocParameters<FCopyRectPS::FParameters>();
		Parameters->InputTexture = SceneColorMSAA.Resolve;
		Parameters->InputSampler = TStaticSamplerState<SF_Point>::GetRHI();
		Parameters->RenderTargets[0] = FRenderTargetBinding(InInputs.OutputTexture, ERenderTargetLoadAction::ELoad);

		const FScreenPassTextureViewport InputViewport(SceneColorMSAA.Resolve->Desc.Extent, DrawParams.ClippingRect);
		const FScreenPassTextureViewport OutputViewport(InInputs.OutputTexture->Desc.Extent, DrawParams.ClippingRect);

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
}

void FSlateCanvasDrawer::AddPrimitivesWireframe_RenderThread(FBatchedElements* InBatchedElements)
{
	TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
	const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

	InBatchedElements->AddReserveLines(GeometrySceneRef.Triangles.Num() * 3); // 3 lines per triangle

	auto GetPoint = [&DrawParams=DrawParams, &GeometrySceneRef](int32 InIndex)
		{
			const FVector4f Position = Private::MakeVertexPosition(GeometrySceneRef.Vertices[InIndex], DrawParams);
			return FVector(Position.X, Position.Y, 0.f);
		};

	constexpr FLinearColor WireframeColor(0.5f, 0.5f, 0.5f, 1.f);

	for (const FGeometryScene::FTriangle& Triangle : GeometrySceneRef.Triangles)
	{
		InBatchedElements->AddLine(GetPoint(Triangle.A), GetPoint(Triangle.B), WireframeColor, FHitProxyId());
		InBatchedElements->AddLine(GetPoint(Triangle.B), GetPoint(Triangle.C), WireframeColor, FHitProxyId());
		InBatchedElements->AddLine(GetPoint(Triangle.C), GetPoint(Triangle.A), WireframeColor, FHitProxyId());
	}
}

int32 FSlateCanvasDrawer::GetBatchPrimitiveCount(int32 InFirstPrimitive)
{
	TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
	const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

	const TConstArrayView<int32> VertexStarts = GeometrySceneRef.PrimitiveVertexStarts;
	const int32 MaxVertexCount = Private::GetMaxBatchVertexCount();
	const int32 MaxIndexCount = Private::GetMaxBatchIndexCount();

	const int32 BatchVertexStart = VertexStarts[InFirstPrimitive];
	const int32 BatchTriangleStart = GeometrySceneRef.PrimitiveTriangleStarts[InFirstPrimitive];

	int32 BatchPrimitiveCount = 0;
	for (int32 PrimitiveIndex = InFirstPrimitive; PrimitiveIndex < VertexStarts.Num(); ++PrimitiveIndex)
	{
		const int32 VertexCount = Private::GetPrimitiveVertexEnd(GeometrySceneRef, PrimitiveIndex) - BatchVertexStart;
		const int32 IndexCount = (Private::GetPrimitiveTriangleEnd(GeometrySceneRef, PrimitiveIndex) - BatchTriangleStart) * 3;

		if (VertexCount > MaxVertexCount || IndexCount > MaxIndexCount)
		{
			break;
		}
		++BatchPrimitiveCount;
	}

	if (BatchPrimitiveCount == 0)
	{
		WarnLargePrimitive(InFirstPrimitive);
		BatchPrimitiveCount = 1;
	}

	return BatchPrimitiveCount;
}

void FSlateCanvasDrawer::WarnLargePrimitive(int32 InPrimitiveIndex)
{
	if (bWarnedLargePrimitive)
	{
		return;
	}
	bWarnedLargePrimitive = true;

	TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
	const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

	const int32 VertexStart = GeometrySceneRef.PrimitiveVertexStarts[InPrimitiveIndex];
	const int32 TriangleStart = GeometrySceneRef.PrimitiveTriangleStarts[InPrimitiveIndex];

	UE_LOGF(LogDoodle, Warning
		, "Doodle primitive at index %d needs %d vertices and %d indices, over the maximum %d vertices and %d indices a draw batch can address. It may draw over primitives in front of it."
		, InPrimitiveIndex
		, Private::GetPrimitiveVertexEnd(GeometrySceneRef, InPrimitiveIndex) - VertexStart
		, (Private::GetPrimitiveTriangleEnd(GeometrySceneRef, InPrimitiveIndex) - TriangleStart) * 3
		, Private::GetMaxBatchVertexCount()
		, Private::GetMaxBatchIndexCount());
}

void FSlateCanvasDrawer::AddPrimitives_RenderThread(FBatchedElements* InBatchedElements, ESimpleElementBlendMode InBlendMode, int32 InFirstPrimitive, int32 InPrimitiveCount)
{
	TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
	const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

	const int32 LastPrimitive = InFirstPrimitive + InPrimitiveCount - 1;

	const int32 VertexStart = GeometrySceneRef.PrimitiveVertexStarts[InFirstPrimitive];
	const int32 VertexEnd = Private::GetPrimitiveVertexEnd(GeometrySceneRef, LastPrimitive);

	const int32 TriangleStart = GeometrySceneRef.PrimitiveTriangleStarts[InFirstPrimitive];
	const int32 TriangleEnd = Private::GetPrimitiveTriangleEnd(GeometrySceneRef, LastPrimitive);

	if (TriangleEnd == TriangleStart)
	{
		return;
	}

	const int32 BatchVertexCount = VertexEnd - VertexStart;
	InBatchedElements->AddReserveVertices(BatchVertexCount);

	for (const auto& [Vertex, Color] : UE::Zip(
		TConstArrayView<FVector2f>(GeometrySceneRef.Vertices).Slice(VertexStart, BatchVertexCount),
		TConstArrayView<FLinearColor>(GeometrySceneRef.VertexColors).Slice(VertexStart, BatchVertexCount)))
	{
		InBatchedElements->AddVertexf(Private::MakeVertexPosition(Vertex, DrawParams), FVector2f::ZeroVector, Color, FHitProxyId());
	}

	const int32 BatchTriangleCount = TriangleEnd - TriangleStart;

	// Batched mesh elements only take vertices at or above the lowest index of the triangle that opened them and draw in the order they were opened.
	// A triangle reaching below that index adds a second mesh element that then draws over every other primitive added to the first mesh element and causes an additional draw call.
	// This is fixed by opening a zero-area triangle on vertex 0.
	InBatchedElements->AddTriangle(0, 0, 0, GWhiteTexture, InBlendMode);

	// Reserving only happens for mesh elements that already exist, so done after adding the first triangle.
	// Despite the name, this reserves triangle indices (3x the triangle count) instead of triangles.
	InBatchedElements->AddReserveTriangles(BatchTriangleCount * 3, GWhiteTexture, InBlendMode);

	for (const FGeometryScene::FTriangle& Triangle : TConstArrayView<FGeometryScene::FTriangle>(GeometrySceneRef.Triangles).Slice(TriangleStart, BatchTriangleCount))
	{
		InBatchedElements->AddTriangle(Triangle.A - VertexStart
			, Triangle.B - VertexStart
			, Triangle.C - VertexStart
			, GWhiteTexture
			, InBlendMode);
	}
}

int32 FSlateCanvasDrawer::GetBatchSelectedCount(int32 InFirstSelected)
{
	TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
	const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

	const int32 MaxVertexCount = Private::GetMaxBatchVertexCount();
	const int32 MaxIndexCount = Private::GetMaxBatchIndexCount();

	int32 BatchVertexCount = 0;
	int32 BatchIndexCount = 0;
	int32 BatchSelectedCount = 0;

	for (int32 SelectedIndex = InFirstSelected; SelectedIndex < SelectedPrimitives.Num(); ++SelectedIndex)
	{
		const int32 PrimitiveIndex = SelectedPrimitives[SelectedIndex];
		if (Private::IsValidPrimitiveIndex(GeometrySceneRef, PrimitiveIndex))
		{
			const int32 VertexCount = Private::GetPrimitiveVertexEnd(GeometrySceneRef, PrimitiveIndex) - GeometrySceneRef.PrimitiveVertexStarts[PrimitiveIndex];
			const int32 IndexCount = (Private::GetPrimitiveTriangleEnd(GeometrySceneRef, PrimitiveIndex) - GeometrySceneRef.PrimitiveTriangleStarts[PrimitiveIndex]) * 3;

			if (BatchVertexCount + VertexCount > MaxVertexCount || BatchIndexCount + IndexCount > MaxIndexCount)
			{
				break;
			}
			BatchVertexCount += VertexCount;
			BatchIndexCount += IndexCount;
		}
		++BatchSelectedCount;
	}

	// Only an oversized primitive leaves the run empty, since an invalid one still advances it
	if (BatchSelectedCount == 0)
	{
		WarnLargePrimitive(SelectedPrimitives[InFirstSelected]);
		BatchSelectedCount = 1;
	}

	return BatchSelectedCount;
}

void FSlateCanvasDrawer::AddSelectedPrimitives_RenderThread(FBatchedElements* InBatchedElements, int32 InFirstSelected, int32 InSelectedCount)
{
	TGuardValue<bool> GeometrySceneGuard(bGeometrySceneGuard, true);
	const FGeometryScene& GeometrySceneRef = GeometryScene.Get();

	const TConstArrayView<int32> TriangleStarts = GeometrySceneRef.PrimitiveTriangleStarts;
	const TConstArrayView<int32> BatchSelected = TConstArrayView<int32>(SelectedPrimitives).Slice(InFirstSelected, InSelectedCount);

	// Only the selected primitives are uploaded, so their vertices land packed together here rather than where they sit in the scene
	int32 VertexCount = 0;
	int32 TriangleCount = 0;

	for (const int32 PrimitiveIndex : BatchSelected)
	{
		if (Private::IsValidPrimitiveIndex(GeometrySceneRef, PrimitiveIndex))
		{
			VertexCount += Private::GetPrimitiveVertexEnd(GeometrySceneRef, PrimitiveIndex) - GeometrySceneRef.PrimitiveVertexStarts[PrimitiveIndex];
			TriangleCount += Private::GetPrimitiveTriangleEnd(GeometrySceneRef, PrimitiveIndex) - TriangleStarts[PrimitiveIndex];
		}
	}

	if (TriangleCount <= 0)
	{
		return;
	}

	InBatchedElements->AddReserveVertices(VertexCount);

	for (const int32 PrimitiveIndex : BatchSelected)
	{
		if (Private::IsValidPrimitiveIndex(GeometrySceneRef, PrimitiveIndex))
		{
			const int32 VertexStart = GeometrySceneRef.PrimitiveVertexStarts[PrimitiveIndex];
			const int32 VertexEnd = Private::GetPrimitiveVertexEnd(GeometrySceneRef, PrimitiveIndex);

			for (const FVector2f& Vertex : TConstArrayView<FVector2f>(GeometrySceneRef.Vertices).Slice(VertexStart, VertexEnd - VertexStart))
			{
				InBatchedElements->AddVertexf(Private::MakeVertexPosition(Vertex, DrawParams), FVector2f::ZeroVector, FLinearColor::White, FHitProxyId());
			}
		}
	}

	// Opening the mesh element on vertex 0 keeps any later triangle from reaching below its lowest index and adding a second one.
	// Draw order carries no meaning in an opaque mask, but the extra draw call a second element costs still does.
	InBatchedElements->AddTriangle(0, 0, 0, GWhiteTexture, SE_BLEND_Opaque);

	// Reserving only happens for mesh elements that already exist, so done after adding the first triangle.
	// Despite the name, this reserves triangle indices (3x the triangle count) instead of triangles.
	InBatchedElements->AddReserveTriangles(TriangleCount * 3, GWhiteTexture, SE_BLEND_Opaque);

	// Walks the same primitives in the same order the vertices went up in, so this tracks where each one landed in the batch
	int32 BatchVertexStart = 0;
	for (const int32 PrimitiveIndex : BatchSelected)
	{
		if (Private::IsValidPrimitiveIndex(GeometrySceneRef, PrimitiveIndex))
		{
			const int32 VertexStart = GeometrySceneRef.PrimitiveVertexStarts[PrimitiveIndex];
			const int32 VertexOffset = BatchVertexStart - VertexStart;
			BatchVertexStart += Private::GetPrimitiveVertexEnd(GeometrySceneRef, PrimitiveIndex) - VertexStart;

			const int32 TriangleStart = TriangleStarts[PrimitiveIndex];
			const int32 TriangleEnd = Private::GetPrimitiveTriangleEnd(GeometrySceneRef, PrimitiveIndex);

			for (const FGeometryScene::FTriangle& Triangle : TConstArrayView<FGeometryScene::FTriangle>(GeometrySceneRef.Triangles).Slice(TriangleStart, TriangleEnd - TriangleStart))
			{
				InBatchedElements->AddTriangle(Triangle.A + VertexOffset, Triangle.B + VertexOffset, Triangle.C + VertexOffset, GWhiteTexture, SE_BLEND_Opaque);
			}
		}
	}
}

void FSlateCanvasDrawer::AddSelectionOutlinePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InOutputTexture, uint16 InMSAASampleCount)
{
	if (SelectedPrimitives.IsEmpty() || !DrawParams.bDrawSelectionOutline)
	{
		return;
	}

	const FIntPoint Extent = InOutputTexture->Desc.Extent;

	const FRDGTextureDesc MaskDesc = FRDGTextureDesc::Create2D(Extent
		, PF_R8
		, FClearValueBinding::Black
		, TexCreate_RenderTargetable | TexCreate_ShaderResource
		, /*NumMips*/1
		, InMSAASampleCount);

	const FRDGTextureMSAA SelectionMaskMSAA = InMSAASampleCount > 1
		? CreateTextureMSAA(InGraphBuilder, MaskDesc, TEXT("DoodleSelectionMaskMS"), TEXT("DoodleSelectionMaskResolve"), TexCreate_None)
		: FRDGTextureMSAA(InGraphBuilder.CreateTexture(MaskDesc, TEXT("DoodleSelectionMask")));

	AddClearRenderTargetPass(InGraphBuilder, SelectionMaskMSAA.Target);

	Private::FSlateElementsCanvasRenderTarget* const RenderTarget = InGraphBuilder.AllocObject<Private::FSlateElementsCanvasRenderTarget>(SelectionMaskMSAA.Target, DrawParams.CanvasRect);

	FCanvas* const Canvas = InGraphBuilder.AllocObject<FCanvas>(RenderTarget, /*HitProxyConsumer*/nullptr, FGameTime(), GMaxRHIShaderPlatform, /*DPIScale*/DrawParams.DPIScale);
	Canvas->SetRenderTargetRect(DrawParams.CanvasRect);
	Canvas->SetRenderTargetScissorRect(DrawParams.ClippingRect);

	// Drawn as runs that each fit one batch, in the same way the scene is
	for (int32 FirstSelected = 0; FirstSelected < SelectedPrimitives.Num();)
	{
		const int32 BatchSelectedCount = GetBatchSelectedCount(FirstSelected);

		AddSelectedPrimitives_RenderThread(Canvas->GetBatchedElements(FCanvas::ET_Triangle), FirstSelected, BatchSelectedCount);
		Canvas->Flush_RenderThread(InGraphBuilder, true);

		FirstSelected += BatchSelectedCount;
	}

	// Resolve MSAA pass (only if the textures are actually different)
	if (SelectionMaskMSAA.IsSeparate())
	{
		FRenderTargetParameters* const ResolveParams = InGraphBuilder.AllocParameters<FRenderTargetParameters>();
		ResolveParams->RenderTargets[0] = FRenderTargetBinding(SelectionMaskMSAA.Target, SelectionMaskMSAA.Resolve, ERenderTargetLoadAction::ELoad);
		ResolveParams->RenderTargets.ResolveRect = FResolveRect(DrawParams.ClippingRect);

		InGraphBuilder.AddPass(RDG_EVENT_NAME("DoodleSelectionMaskMSAAResolve"), ResolveParams, ERDGPassFlags::Raster,
			[](FRDGAsyncTask, FRHICommandList&)
			{
			});
	}

	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	const TShaderMapRef<FScreenPassVS> VertexShader(GlobalShaderMap);
	const TShaderMapRef<Private::FDoodleOutlinePS> PixelShader(GlobalShaderMap);

	Private::FDoodleOutlinePS::FParameters* const Parameters = InGraphBuilder.AllocParameters<Private::FDoodleOutlinePS::FParameters>();
	Parameters->MaskTexture      = SelectionMaskMSAA.Resolve;
	Parameters->MaskSampler      = TStaticSamplerState<SF_Bilinear>::GetRHI();
	Parameters->TexelSize        = FVector2f::UnitVector / FVector2f(Extent);
	Parameters->OutlineColor     = DrawParams.SelectionOutlineColor;
	Parameters->OutlineThickness = DrawParams.SelectionOutlineThickness;
	Parameters->DisplayGamma     = RenderTarget->GetDisplayGamma();
	Parameters->RenderTargets[0] = FRenderTargetBinding(InOutputTexture, ERenderTargetLoadAction::ELoad);

	FRHIBlendState* const PremultipliedAlpha = TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_InverseSourceAlpha, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();

	const FScreenPassTextureViewport MaskViewport(Extent, DrawParams.ClippingRect);
	const FScreenPassTextureViewport OutputViewport(Extent, DrawParams.ClippingRect);

	AddDrawScreenPass(InGraphBuilder
		, RDG_EVENT_NAME("DoodleSelectionOutline")
		, FScreenPassViewInfo()
		, OutputViewport
		, MaskViewport
		, VertexShader
		, PixelShader
		, PremultipliedAlpha
		, Parameters);
}

} // UE::Doodle
