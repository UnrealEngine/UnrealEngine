// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSlateCanvasDrawerFunctions.h"
#include "BatchedElements.h"
#include "DoodleLog.h"
#include "DoodleSlateSceneDrawParams.h"
#include "Geometry/DoodleGeoScene.h"
#include "CommonRenderResources.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "Math/Vector2D.h"
#include "Misc/Zip.h"
#include "RHIGlobals.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "ScreenPass.h"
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

FVector4f MakeVertexPosition(FVector2f InVertex, const FSlateSceneDrawParams& InDrawParams)
{
	const FVector2f Position = InVertex * InDrawParams.GeometryScale + InDrawParams.GeometryOffset;
	return FVector4f(Position.X, Position.Y, 0.f, 1.f);
}

int32 GetMaxBatchVertexCount()
{
	// Mirrors the value of FBatchedElements::MaxMeshVerticesAllowed.
	// TODO: add call from FBatchedElements to avoid relying on a mirror that could diverge later.
	return FMath::Min<int32>(MAX_uint16, GDrawUPVertexCheckCount / static_cast<int32>(sizeof(FSimpleElementVertex)));
}

int32 GetMaxBatchIndexCount()
{
	// @see FBatchedElements::AddTriangleExtensive
	// TODO: add call from FBatchedElements to avoid relying on a mirror that could diverge later.
	// -1 as the element's admission test is exclusive, -3 for the zero-area triangle that opens it
	return GDrawUPIndexCheckCount / static_cast<int32>(sizeof(int32)) - 1 - 3;
}

int32 GetPrimitiveVertexEnd(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex)
{
	const TConstArrayView<int32> VertexStarts = InGeometryScene.PrimitiveVertexStarts;
	return VertexStarts.IsValidIndex(InPrimitiveIndex + 1)
		? VertexStarts[InPrimitiveIndex + 1]
		: InGeometryScene.Vertices.Num();
}

int32 GetPrimitiveTriangleEnd(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex)
{
	const TConstArrayView<int32> TriangleStarts = InGeometryScene.PrimitiveTriangleStarts;
	return TriangleStarts.IsValidIndex(InPrimitiveIndex + 1)
		? TriangleStarts[InPrimitiveIndex + 1]
		: InGeometryScene.Triangles.Num();
}

void WarnLargePrimitive(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex, bool& bInOutWarnedLargePrimitive)
{
	if (bInOutWarnedLargePrimitive)
	{
		return;
	}
	bInOutWarnedLargePrimitive = true;

	const int32 VertexStart = InGeometryScene.PrimitiveVertexStarts[InPrimitiveIndex];
	const int32 TriangleStart = InGeometryScene.PrimitiveTriangleStarts[InPrimitiveIndex];

	UE_LOGF(LogDoodle, Warning
		, "Doodle primitive at index %d needs %d vertices and %d indices, over the maximum %d vertices and %d indices a draw batch can address. It may draw over primitives in front of it."
		, InPrimitiveIndex
		, GetPrimitiveVertexEnd(InGeometryScene, InPrimitiveIndex) - VertexStart
		, (GetPrimitiveTriangleEnd(InGeometryScene, InPrimitiveIndex) - TriangleStart) * 3
		, GetMaxBatchVertexCount()
		, GetMaxBatchIndexCount());
}

/** Returns whether the primitive at the given index has both a vertex and a triangle range in the geometry scene. */
bool IsValidPrimitiveIndex(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex)
{
	return InGeometryScene.PrimitiveVertexStarts.IsValidIndex(InPrimitiveIndex)
		&& InGeometryScene.PrimitiveTriangleStarts.IsValidIndex(InPrimitiveIndex);
}
} // Anonymous namespace
} // Private

uint16 GetMSAASampleCount()
{
	return 1 << FMath::Clamp(Private::SlateElementsMSAAQuality, 0, 3);
}

bool IsDebugWireframeEnabled()
{
	return Private::bSlateElementsDebugWireframe;
}

FRenderTarget* CreateCanvasRenderTarget(FRDGBuilder& InGraphBuilder, FRDGTexture* InTexture, FIntRect InRect)
{
	return InGraphBuilder.AllocObject<Private::FSlateElementsCanvasRenderTarget>(InTexture, InRect);
}

FRDGTextureMSAA CreateSceneColorMSAA(FRDGBuilder& InGraphBuilder, FRDGTexture* InOutputTexture, uint16 InMSAASampleCount)
{
	const FRDGTextureDesc TextureMSAADesc = FRDGTextureDesc::Create2D(InOutputTexture->Desc.Extent
		, PF_FloatRGBA
		, FClearValueBinding::Transparent
		, TexCreate_RenderTargetable | TexCreate_ShaderResource
		, /*NumMips*/1
		, InMSAASampleCount);

	const FRDGTextureMSAA SceneColorMSAA = CreateTextureMSAA(InGraphBuilder, TextureMSAADesc, TEXT("DoodleColorMS"), TEXT("DoodleColorResolve"), TexCreate_None);

	FRDGTextureClearInfo ClearInfo;
	ClearInfo.ClearColor = FLinearColor::Transparent;
	AddClearRenderTargetPass(InGraphBuilder, SceneColorMSAA.Target, ClearInfo);

	return SceneColorMSAA;
}

void AddMSAACompositePasses_RenderThread(FRDGBuilder& InGraphBuilder, const FRDGTextureMSAA& InSceneColorMSAA, FRDGTexture* InOutputTexture, const FSlateSceneDrawParams& InDrawParams)
{
	// Resolve MSAA pass (only if the textures are actually different)
	if (InSceneColorMSAA.IsSeparate())
	{
		FRenderTargetParameters* const ResolveParams = InGraphBuilder.AllocParameters<FRenderTargetParameters>();
		ResolveParams->RenderTargets[0] = FRenderTargetBinding(InSceneColorMSAA.Target, InSceneColorMSAA.Resolve, ERenderTargetLoadAction::ELoad);
		ResolveParams->RenderTargets.ResolveRect = FResolveRect(InDrawParams.ClippingRect);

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
	Parameters->InputTexture = InSceneColorMSAA.Resolve;
	Parameters->InputSampler = TStaticSamplerState<SF_Point>::GetRHI();
	Parameters->RenderTargets[0] = FRenderTargetBinding(InOutputTexture, ERenderTargetLoadAction::ELoad);

	const FScreenPassTextureViewport InputViewport(InSceneColorMSAA.Resolve->Desc.Extent, InDrawParams.ClippingRect);
	const FScreenPassTextureViewport OutputViewport(InOutputTexture->Desc.Extent, InDrawParams.ClippingRect);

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

void WarnIfPrimitiveExceedsBatch(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex, bool& bInOutWarnedLargePrimitive)
{
	const int32 VertexCount = Private::GetPrimitiveVertexEnd(InGeometryScene, InPrimitiveIndex) - InGeometryScene.PrimitiveVertexStarts[InPrimitiveIndex];
	const int32 IndexCount = (Private::GetPrimitiveTriangleEnd(InGeometryScene, InPrimitiveIndex) - InGeometryScene.PrimitiveTriangleStarts[InPrimitiveIndex]) * 3;

	if (VertexCount > Private::GetMaxBatchVertexCount() || IndexCount > Private::GetMaxBatchIndexCount())
	{
		Private::WarnLargePrimitive(InGeometryScene, InPrimitiveIndex, bInOutWarnedLargePrimitive);
	}
}

int32 GetBatchPrimitiveCount(const FGeometryScene& InGeometryScene, int32 InFirstPrimitive, bool& bInOutWarnedLargePrimitive)
{
	const TConstArrayView<int32> VertexStarts = InGeometryScene.PrimitiveVertexStarts;
	const int32 MaxVertexCount = Private::GetMaxBatchVertexCount();
	const int32 MaxIndexCount = Private::GetMaxBatchIndexCount();

	const int32 BatchVertexStart = VertexStarts[InFirstPrimitive];
	const int32 BatchTriangleStart = InGeometryScene.PrimitiveTriangleStarts[InFirstPrimitive];

	int32 BatchPrimitiveCount = 0;
	for (int32 PrimitiveIndex = InFirstPrimitive; PrimitiveIndex < VertexStarts.Num(); ++PrimitiveIndex)
	{
		const int32 VertexCount = Private::GetPrimitiveVertexEnd(InGeometryScene, PrimitiveIndex) - BatchVertexStart;
		const int32 IndexCount = (Private::GetPrimitiveTriangleEnd(InGeometryScene, PrimitiveIndex) - BatchTriangleStart) * 3;

		if (VertexCount > MaxVertexCount || IndexCount > MaxIndexCount)
		{
			break;
		}
		++BatchPrimitiveCount;
	}

	if (BatchPrimitiveCount == 0)
	{
		Private::WarnLargePrimitive(InGeometryScene, InFirstPrimitive, bInOutWarnedLargePrimitive);
		BatchPrimitiveCount = 1;
	}

	return BatchPrimitiveCount;
}

void AddPrimitives_RenderThread(FBatchedElements* InBatchedElements, const FGeometryScene& InGeometryScene, const FSlateSceneDrawParams& InDrawParams, ESimpleElementBlendMode InBlendMode, int32 InFirstPrimitive, int32 InPrimitiveCount)
{
	const int32 LastPrimitive = InFirstPrimitive + InPrimitiveCount - 1;

	const int32 VertexStart = InGeometryScene.PrimitiveVertexStarts[InFirstPrimitive];
	const int32 VertexEnd = Private::GetPrimitiveVertexEnd(InGeometryScene, LastPrimitive);

	const int32 TriangleStart = InGeometryScene.PrimitiveTriangleStarts[InFirstPrimitive];
	const int32 TriangleEnd = Private::GetPrimitiveTriangleEnd(InGeometryScene, LastPrimitive);

	if (TriangleEnd == TriangleStart)
	{
		return;
	}

	const int32 BatchVertexCount = VertexEnd - VertexStart;
	InBatchedElements->AddReserveVertices(BatchVertexCount);

	for (int32 PrimitiveIndex = InFirstPrimitive; PrimitiveIndex <= LastPrimitive; ++PrimitiveIndex)
	{
		const int32 PrimitiveVertexStart = InGeometryScene.PrimitiveVertexStarts[PrimitiveIndex];
		const int32 PrimitiveVertexEnd = Private::GetPrimitiveVertexEnd(InGeometryScene, PrimitiveIndex);
		const int32 FillVertexStart = InGeometryScene.PrimitiveFillVertexStarts[PrimitiveIndex];
		const FVertexColors& VertexColors = InGeometryScene.PrimitiveVertexColors[PrimitiveIndex];

		for (int32 VertexIndex = PrimitiveVertexStart; VertexIndex < PrimitiveVertexEnd; ++VertexIndex)
		{
			const FLinearColor& Color = VertexIndex < FillVertexStart ? VertexColors.Stroke : VertexColors.Fill;
			InBatchedElements->AddVertexf(Private::MakeVertexPosition(InGeometryScene.Vertices[VertexIndex], InDrawParams), FVector2f::ZeroVector, Color, FHitProxyId());
		}
	}

	const int32 BatchTriangleCount = TriangleEnd - TriangleStart;

	// Batched mesh elements only take vertices at or above the lowest index of the triangle that opened them and draw in the order they were opened.
	// A triangle reaching below that index adds a second mesh element that then draws over every other primitive added to the first mesh element and causes an additional draw call.
	// This is fixed by opening a zero-area triangle on vertex 0.
	InBatchedElements->AddTriangle(0, 0, 0, GWhiteTexture, InBlendMode);

	// Reserving only happens for mesh elements that already exist, so done after adding the first triangle.
	// Despite the name, this reserves triangle indices (3x the triangle count) instead of triangles.
	InBatchedElements->AddReserveTriangles(BatchTriangleCount * 3, GWhiteTexture, InBlendMode);

	for (const FGeometryScene::FTriangle& Triangle : TConstArrayView<FGeometryScene::FTriangle>(InGeometryScene.Triangles).Slice(TriangleStart, BatchTriangleCount))
	{
		InBatchedElements->AddTriangle(Triangle.A - VertexStart
			, Triangle.B - VertexStart
			, Triangle.C - VertexStart
			, GWhiteTexture
			, InBlendMode);
	}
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

int32 GetBatchSelectedCount(const FGeometryScene& InGeometryScene, TConstArrayView<int32> InSelectedPrimitives, int32 InFirstSelected, bool& bInOutWarnedLargePrimitive)
{
	const int32 MaxVertexCount = Private::GetMaxBatchVertexCount();
	const int32 MaxIndexCount = Private::GetMaxBatchIndexCount();

	int32 BatchVertexCount = 0;
	int32 BatchIndexCount = 0;
	int32 BatchSelectedCount = 0;

	for (int32 SelectedIndex = InFirstSelected; SelectedIndex < InSelectedPrimitives.Num(); ++SelectedIndex)
	{
		const int32 PrimitiveIndex = InSelectedPrimitives[SelectedIndex];
		if (Private::IsValidPrimitiveIndex(InGeometryScene, PrimitiveIndex))
		{
			const int32 VertexCount = Private::GetPrimitiveVertexEnd(InGeometryScene, PrimitiveIndex) - InGeometryScene.PrimitiveVertexStarts[PrimitiveIndex];
			const int32 IndexCount = (Private::GetPrimitiveTriangleEnd(InGeometryScene, PrimitiveIndex) - InGeometryScene.PrimitiveTriangleStarts[PrimitiveIndex]) * 3;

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
		Private::WarnLargePrimitive(InGeometryScene, InSelectedPrimitives[InFirstSelected], bInOutWarnedLargePrimitive);
		BatchSelectedCount = 1;
	}

	return BatchSelectedCount;
}

void AddSelectedPrimitives_RenderThread(FBatchedElements* InBatchedElements, const FGeometryScene& InGeometryScene, const FSlateSceneDrawParams& InDrawParams, TConstArrayView<int32> InSelectedPrimitives, int32 InFirstSelected, int32 InSelectedCount)
{
	const TConstArrayView<int32> TriangleStarts = InGeometryScene.PrimitiveTriangleStarts;
	const TConstArrayView<int32> BatchSelected = InSelectedPrimitives.Slice(InFirstSelected, InSelectedCount);

	// Only the selected primitives are uploaded, so their vertices land packed together here rather than where they sit in the scene
	int32 VertexCount = 0;
	int32 TriangleCount = 0;

	for (const int32 PrimitiveIndex : BatchSelected)
	{
		if (Private::IsValidPrimitiveIndex(InGeometryScene, PrimitiveIndex))
		{
			VertexCount += Private::GetPrimitiveVertexEnd(InGeometryScene, PrimitiveIndex) - InGeometryScene.PrimitiveVertexStarts[PrimitiveIndex];
			TriangleCount += Private::GetPrimitiveTriangleEnd(InGeometryScene, PrimitiveIndex) - TriangleStarts[PrimitiveIndex];
		}
	}

	if (TriangleCount <= 0)
	{
		return;
	}

	InBatchedElements->AddReserveVertices(VertexCount);

	for (const int32 PrimitiveIndex : BatchSelected)
	{
		if (Private::IsValidPrimitiveIndex(InGeometryScene, PrimitiveIndex))
		{
			const int32 VertexStart = InGeometryScene.PrimitiveVertexStarts[PrimitiveIndex];
			const int32 VertexEnd = Private::GetPrimitiveVertexEnd(InGeometryScene, PrimitiveIndex);

			for (const FVector2f& Vertex : TConstArrayView<FVector2f>(InGeometryScene.Vertices).Slice(VertexStart, VertexEnd - VertexStart))
			{
				InBatchedElements->AddVertexf(Private::MakeVertexPosition(Vertex, InDrawParams), FVector2f::ZeroVector, FLinearColor::White, FHitProxyId());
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
		if (Private::IsValidPrimitiveIndex(InGeometryScene, PrimitiveIndex))
		{
			const int32 VertexStart = InGeometryScene.PrimitiveVertexStarts[PrimitiveIndex];
			const int32 VertexOffset = BatchVertexStart - VertexStart;
			BatchVertexStart += Private::GetPrimitiveVertexEnd(InGeometryScene, PrimitiveIndex) - VertexStart;

			const int32 TriangleStart = TriangleStarts[PrimitiveIndex];
			const int32 TriangleEnd = Private::GetPrimitiveTriangleEnd(InGeometryScene, PrimitiveIndex);

			for (const FGeometryScene::FTriangle& Triangle : TConstArrayView<FGeometryScene::FTriangle>(InGeometryScene.Triangles).Slice(TriangleStart, TriangleEnd - TriangleStart))
			{
				InBatchedElements->AddTriangle(Triangle.A + VertexOffset, Triangle.B + VertexOffset, Triangle.C + VertexOffset, GWhiteTexture, SE_BLEND_Opaque);
			}
		}
	}
}

} // UE::Doodle
