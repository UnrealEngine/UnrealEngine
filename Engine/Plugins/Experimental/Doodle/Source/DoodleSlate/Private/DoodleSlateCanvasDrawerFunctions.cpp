// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DoodleSlateCanvasDrawerFunctions.h"
#include "Algo/AnyOf.h"
#include "Algo/IsSorted.h"
#include "Async/ParallelFor.h"
#include "BatchedElements.h"
#include "CanvasTypes.h"
#include "CommonRenderResources.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DoodleSlateEraseMask.h"
#include "DoodleSlateSceneDrawParams.h"
#include "DoodleSlateStrokePreview.h"
#include "DynamicRHI.h"
#include "Erasers/DoodleEraserDesc.h"
#include "Geometry/DoodleGeoScene.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "HAL/UnrealMemory.h"
#include "Math/IntVector.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "MeshPassProcessor.h"
#include "Misc/Zip.h"
#include "PipelineStateCache.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RHIBufferInitializer.h"
#include "RHICommandList.h"
#include "RHIResourceUtils.h"
#include "RHIStaticStates.h"
#include "RenderGraphBuilder.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"
#include "Templates/Tuple.h"
#include "Templates/UniquePtr.h"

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
	class FEraseMask : SHADER_PERMUTATION_BOOL("DOODLE_ERASE_MASK");
	using FPermutationDomain = TShaderPermutationDomain<FSampleCount, FEraseMask>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS<float4>, ColorTextureMS)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float2>, EraseMaskTexture)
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

	class FEraseMask : SHADER_PERMUTATION_BOOL("DOODLE_ERASE_MASK");
	using FPermutationDomain = TShaderPermutationDomain<FEraseMask>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, ColorTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float2>, EraseMaskTexture)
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

BEGIN_SHADER_PARAMETER_STRUCT(FDoodleEraseMaskParameters,)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FEraseMaskPoint>, Points)
	SHADER_PARAMETER(FVector2f, PointScale)
	SHADER_PARAMETER(FVector2f, PointOffset)
	SHADER_PARAMETER(float, RadiusScale)
	SHADER_PARAMETER(FVector2f, InvExtent)
	SHADER_PARAMETER(float, Opacity)
	SHADER_PARAMETER(float, Hardness)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

/** Base class of the shaders that draw into the erase mask */
class FDoodleEraseMaskShader : public FGlobalShader
{
public:
	using FParameters = FDoodleEraseMaskParameters;

	FDoodleEraseMaskShader() = default;

	FDoodleEraseMaskShader(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FGlobalShader(Initializer)
	{
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileShader(Parameters);
	}
};

class FDoodleEraseMaskVS : public FDoodleEraseMaskShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleEraseMaskVS);
	SHADER_USE_PARAMETER_STRUCT(FDoodleEraseMaskVS, FDoodleEraseMaskShader);
};
IMPLEMENT_GLOBAL_SHADER(FDoodleEraseMaskVS, "/Plugin/Doodle/Private/DoodleEraseMask.usf", "MainVS", SF_Vertex);

class FDoodleEraseMaskPS : public FDoodleEraseMaskShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleEraseMaskPS);
	SHADER_USE_PARAMETER_STRUCT(FDoodleEraseMaskPS, FDoodleEraseMaskShader);
};
IMPLEMENT_GLOBAL_SHADER(FDoodleEraseMaskPS, "/Plugin/Doodle/Private/DoodleEraseMask.usf", "MainPS", SF_Pixel);

class FDoodleEraseMaskAreaVS : public FDoodleEraseMaskShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleEraseMaskAreaVS);
	SHADER_USE_PARAMETER_STRUCT(FDoodleEraseMaskAreaVS, FDoodleEraseMaskShader);
};
IMPLEMENT_GLOBAL_SHADER(FDoodleEraseMaskAreaVS, "/Plugin/Doodle/Private/DoodleEraseMask.usf", "AreaVS", SF_Vertex);

class FDoodleEraseMaskAreaPS : public FDoodleEraseMaskShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleEraseMaskAreaPS);
	SHADER_USE_PARAMETER_STRUCT(FDoodleEraseMaskAreaPS, FDoodleEraseMaskShader);
};
IMPLEMENT_GLOBAL_SHADER(FDoodleEraseMaskAreaPS, "/Plugin/Doodle/Private/DoodleEraseMask.usf", "AreaPS", SF_Pixel);

class FDoodleEraseMaskBoxVS : public FDoodleEraseMaskShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleEraseMaskBoxVS);
	SHADER_USE_PARAMETER_STRUCT(FDoodleEraseMaskBoxVS, FDoodleEraseMaskShader);
};
IMPLEMENT_GLOBAL_SHADER(FDoodleEraseMaskBoxVS, "/Plugin/Doodle/Private/DoodleEraseMask.usf", "BoxVS", SF_Vertex);

class FDoodleEraseMaskBoxPS : public FDoodleEraseMaskShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleEraseMaskBoxPS);
	SHADER_USE_PARAMETER_STRUCT(FDoodleEraseMaskBoxPS, FDoodleEraseMaskShader);
};
IMPLEMENT_GLOBAL_SHADER(FDoodleEraseMaskBoxPS, "/Plugin/Doodle/Private/DoodleEraseMask.usf", "BoxPS", SF_Pixel);

BEGIN_SHADER_PARAMETER_STRUCT(FDoodleStrokePreviewParameters,)
	SHADER_PARAMETER(FMatrix44f, CanvasTransform)
	SHADER_PARAMETER(float, DisplayGamma)
	SHADER_PARAMETER(FVector4f, StrokeColor)
	SHADER_PARAMETER(uint32, TargetSampleCount)
	SHADER_PARAMETER(float, TileSize)
	SHADER_PARAMETER(uint32, LastPointIndex)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, StrokePoints)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FStrokePreviewTile>, Tiles)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, TileSegments)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

class FDoodleStrokePreviewVS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleStrokePreviewVS);
	using FParameters = FDoodleStrokePreviewParameters;
	SHADER_USE_PARAMETER_STRUCT(FDoodleStrokePreviewVS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileShader(Parameters);
	}
};
IMPLEMENT_GLOBAL_SHADER(FDoodleStrokePreviewVS, "/Plugin/Doodle/Private/DoodleStrokePreview.usf", "MainVS", SF_Vertex);

class FDoodleStrokePreviewPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleStrokePreviewPS);
	using FParameters = FDoodleStrokePreviewParameters;
	SHADER_USE_PARAMETER_STRUCT(FDoodleStrokePreviewPS, FGlobalShader);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return ShouldCompileShader(Parameters);
	}
};
IMPLEMENT_GLOBAL_SHADER(FDoodleStrokePreviewPS, "/Plugin/Doodle/Private/DoodleStrokePreview.usf", "MainPS", SF_Pixel);

BEGIN_SHADER_PARAMETER_STRUCT(FDoodleGeometryParameters,)
	SHADER_PARAMETER(FMatrix44f, CanvasTransform)
	SHADER_PARAMETER_SRV(Buffer<float2>, PrimitiveTransforms)
	SHADER_PARAMETER(float, DisplayGamma)
	SHADER_PARAMETER(float, PrimitiveDepthStep)
	SHADER_PARAMETER(uint32, PrimitiveIndexOffset)
	SHADER_PARAMETER_SRV(Buffer<float4>, PrimitiveColors)
	SHADER_PARAMETER_SRV(Buffer<int>, PrimitiveFillVertexStarts)
	SHADER_PARAMETER(uint32, EraseSampleCount)
	SHADER_PARAMETER(uint32, ErasePrimitiveCount)
	SHADER_PARAMETER(uint32, EraseSoftEnabled)
	SHADER_PARAMETER_SRV(Buffer<float4>, EraseGrids)
	SHADER_PARAMETER_SRV(Buffer<uint4>, EraseGridCells)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, EraseCellStarts)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, EraseEntries)
	SHADER_PARAMETER_SRV(StructuredBuffer<FErasePoint>, ErasePoints)
	SHADER_PARAMETER_SRV(StructuredBuffer<float2>, EraseStrokes)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float2>, EraseMaskTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, EraseMaskSampler)
	SHADER_PARAMETER(FVector2f, EraseMaskInvExtent)
	SHADER_PARAMETER_SRV(StructuredBuffer<float4>, StrokePoints)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint2>, StrokePointRangeLists)
	SHADER_PARAMETER_SRV(StructuredBuffer<uint>, ListedStrokePointRanges)
	SHADER_PARAMETER_SRV(StructuredBuffer<float>, ListedStrokePointRangeOpacities)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

class FDoodleGeometryVS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FDoodleGeometryVS);
	using FParameters = FDoodleGeometryParameters;
	SHADER_USE_PARAMETER_STRUCT(FDoodleGeometryVS, FGlobalShader);

	/** Indicates whether the drawn chunk has strokes with opacities */
	class FStrokeOpacity : SHADER_PERMUTATION_BOOL("DOODLE_STROKE_OPACITY");

	using FPermutationDomain = TShaderPermutationDomain<FStrokeOpacity>;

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

	/** Whether an erase mask hides parts of the primitives */
	class FEraseMask : SHADER_PERMUTATION_BOOL("DOODLE_ERASE_MASK");

	/** Indicates whether the drawn chunk has strokes with opacities */
	class FStrokeOpacity : SHADER_PERMUTATION_BOOL("DOODLE_STROKE_OPACITY");

	using FPermutationDomain = TShaderPermutationDomain<FErase, FSolidColor, FEraseMask, FStrokeOpacity>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		// A solid color draw ignores the stroke opacities, so it draws every chunk with the plain shaders
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (PermutationVector.Get<FSolidColor>() && PermutationVector.Get<FStrokeOpacity>())
		{
			return false;
		}
		return ShouldCompileShader(Parameters);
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

/** Uploads the given array into a structured buffer for shaders to read */
template<typename InElementType>
FShaderResourceViewRHIRef CreateStructuredBufferView(FRHICommandListBase& InRHICmdList, const TCHAR* InName, TConstArrayView<InElementType> InElements)
{
	constexpr EBufferUsageFlags BufferUsage = EBufferUsageFlags::StructuredBuffer | EBufferUsageFlags::Static | EBufferUsageFlags::ShaderResource;

	// A buffer can't be empty
	static const InElementType EmptyElement = InElementType();
	const TConstArrayView<InElementType> Elements = InElements.IsEmpty() ? MakeConstArrayView(&EmptyElement, 1) : InElements;

	const FBufferRHIRef Buffer = RHIResourceUtils::CreateBufferFromArray(InRHICmdList, InName, BufferUsage, Elements);

	return InRHICmdList.CreateShaderResourceView(Buffer
		, FRHIViewDesc::CreateBufferSRV()
			.SetType(FRHIViewDesc::EBufferType::Structured)
			.SetStride(sizeof(InElementType)));
}

class FGeometryVertexDeclarations : public FRenderResource
{
public:
	//~ Begin FRenderResource
	virtual void InitRHI(FRHICommandListBase& RHICmdList) override
	{
		FVertexDeclarationElementList Elements;
		Elements.Add(FVertexElement(/*StreamIndex*/0, /*Offset*/0, VET_Float2, /*AttributeIndex*/0, sizeof(FVector2f)));
		Elements.Add(FVertexElement(/*StreamIndex*/1, /*Offset*/0, VET_UInt, /*AttributeIndex*/1, sizeof(uint32)));
		VertexDeclarationRHI = PipelineStateCache::GetOrCreateVertexDeclaration(Elements);

		Elements.Add(FVertexElement(/*StreamIndex*/2, /*Offset*/0, VET_UInt, /*AttributeIndex*/2, sizeof(uint32)));
		StrokeOpacityVertexDeclarationRHI = PipelineStateCache::GetOrCreateVertexDeclaration(Elements);
	}
	virtual void ReleaseRHI() override
	{
		VertexDeclarationRHI.SafeRelease();
		StrokeOpacityVertexDeclarationRHI.SafeRelease();
	}
	//~ End FRenderResource

	/** Vertex layout of a chunk without stroke opacities */
	FVertexDeclarationRHIRef VertexDeclarationRHI;

	/** Vertex layout of a chunk with stroke opacities, which adds the stroke point ranges */
	FVertexDeclarationRHIRef StrokeOpacityVertexDeclarationRHI;
};
TGlobalResource<FGeometryVertexDeclarations> GGeometryVertexDeclarations;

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

/** Makes the description of a static vertex buffer holding the given number of elements, filled through an initializer */
template<typename InElementType>
FRHIBufferCreateDesc MakeVertexBufferDesc(const TCHAR* InName, int32 InCount)
{
	return FRHIBufferCreateDesc::CreateVertex<InElementType>(InName, static_cast<uint32>(InCount))
		.AddUsage(EBufferUsageFlags::Static)
		.DetermineInitialState()
		.SetInitActionInitializer();
}

/** Writable buffers of one chunk of a geometry scene, before they are finalized */
struct FChunkBufferInitializers
{
	TRHIBufferInitializer<FVector2f> Positions;
	TRHIBufferInitializer<uint32> PrimitiveIndices;
	TRHIBufferInitializer<int32> Indices;

	/** Stroke point range of each vertex. It is unset for a chunk without stroke opacities. */
	TOptional<TRHIBufferInitializer<uint32>> StrokePointRanges;
};

/** Makes the writable buffers of the given chunk */
TUniquePtr<FChunkBufferInitializers> MakeChunkBufferInitializers(FRHICommandListBase& InRHICmdList, const FGeometrySceneChunk& InChunk)
{
	const FRHIBufferCreateDesc IndicesDesc = FRHIBufferCreateDesc::CreateIndex<int32>(TEXT("DoodleGeometryIndices"), static_cast<uint32>(InChunk.Triangles.Num() * 3))
		.AddUsage(EBufferUsageFlags::Static)
		.DetermineInitialState()
		.SetInitActionInitializer();

	const int32 VertexCount = InChunk.Vertices.Num();

	TUniquePtr<FChunkBufferInitializers> Initializers = MakeUnique<FChunkBufferInitializers>(FChunkBufferInitializers
		{
			.Positions = InRHICmdList.CreateBufferInitializer(MakeVertexBufferDesc<FVector2f>(TEXT("DoodleGeometryPositions"), VertexCount)),
			.PrimitiveIndices = InRHICmdList.CreateBufferInitializer(MakeVertexBufferDesc<uint32>(TEXT("DoodleGeometryPrimitiveIndices"), VertexCount)),
			.Indices = InRHICmdList.CreateBufferInitializer(IndicesDesc),
		});

	if (!InChunk.VertexStrokePointRanges.IsEmpty())
	{
		Initializers->StrokePointRanges.Emplace(InRHICmdList.CreateBufferInitializer(MakeVertexBufferDesc<uint32>(TEXT("DoodleGeometryStrokePointRanges"), VertexCount)));
	}
	return Initializers;
}

/** Returns the stroke point range packed as the shader reads it */
uint32 PackStrokePointRange(const FGeometryStrokePointRange& InRange)
{
	// The first point or list goes in the upper 24 bits. The list flag goes in bit 7, and the number of points goes in the lower 7 bits.
	return (static_cast<uint32>(InRange.First) << 8) | (static_cast<uint32>(InRange.bIsList) << 7) | static_cast<uint32>(InRange.Count);
}

/** Writes the stroke point range of each vertex of the given chunk, packed as the shader reads it */
void FillStrokePointRanges(TRHIBufferInitializer<uint32>& InOutInitializer, const FGeometrySceneChunk& InChunk)
{
	const TArrayView<uint32> StrokePointRanges = InOutInitializer.GetWriteView();
	if (!ensure(StrokePointRanges.Num() == InChunk.VertexStrokePointRanges.Num()))
	{
		return;
	}

	for (int32 VertexIndex = 0; VertexIndex < StrokePointRanges.Num(); ++VertexIndex)
	{
		StrokePointRanges[VertexIndex] = PackStrokePointRange(InChunk.VertexStrokePointRanges[VertexIndex]);
	}
}

/** Uploads the ranges that the given chunk's lists of stroke point ranges hold, packed as the shader reads them */
FShaderResourceViewRHIRef CreateListedStrokePointRangesView(FRHICommandListBase& InRHICmdList, const FGeometrySceneChunk& InChunk)
{
	TArray<uint32> ListedStrokePointRanges;
	ListedStrokePointRanges.Reserve(InChunk.ListedStrokePointRanges.Num());
	for (const FGeometryStrokePointRange& Range : InChunk.ListedStrokePointRanges)
	{
		ListedStrokePointRanges.Add(PackStrokePointRange(Range));
	}
	return CreateStructuredBufferView(InRHICmdList, TEXT("DoodleGeometryListedStrokePointRanges"), MakeConstArrayView(ListedStrokePointRanges));
}

/** Writes the given chunk into its writable buffers */
void FillChunkBuffers(FChunkBufferInitializers& InOutInitializers, const FGeometrySceneChunk& InChunk)
{
	const TArrayView<FVector2f> Positions = InOutInitializers.Positions.GetWriteView();
	const TArrayView<uint32> PrimitiveIndices = InOutInitializers.PrimitiveIndices.GetWriteView();
	const TArrayView<int32> Indices = InOutInitializers.Indices.GetWriteView();

	const int32 VertexCount = InChunk.Vertices.Num();
	if (!ensure(Positions.Num() == VertexCount && PrimitiveIndices.Num() == VertexCount))
	{
		return;
	}

	if (InOutInitializers.StrokePointRanges.IsSet())
	{
		FillStrokePointRanges(*InOutInitializers.StrokePointRanges, InChunk);
	}

	FMemory::Memcpy(Positions.GetData(), InChunk.Vertices.GetData(), VertexCount * sizeof(FVector2f));

	for (int32 PrimitiveIndex = 0; PrimitiveIndex < InChunk.Num(); ++PrimitiveIndex)
	{
		// Clamped, so that bad vertex starts can't write outside the buffers
		const int32 VertexStart = FMath::Clamp(InChunk.PrimitiveVertexStarts[PrimitiveIndex], 0, VertexCount);
		const int32 VertexEnd = InChunk.PrimitiveVertexStarts.IsValidIndex(PrimitiveIndex + 1)
			? FMath::Clamp(InChunk.PrimitiveVertexStarts[PrimitiveIndex + 1], VertexStart, VertexCount)
			: VertexCount;

		for (int32 VertexIndex = VertexStart; VertexIndex < VertexEnd; ++VertexIndex)
		{
			PrimitiveIndices[VertexIndex] = static_cast<uint32>(PrimitiveIndex);
		}
	}

	for (int32 TriangleIndex = 0; TriangleIndex < InChunk.Triangles.Num(); ++TriangleIndex)
	{
		const FGeometryPrimitiveMesh::FTriangle& Triangle = InChunk.Triangles[TriangleIndex];
		Indices[TriangleIndex * 3 + 0] = Triangle.A;
		Indices[TriangleIndex * 3 + 1] = Triangle.B;
		Indices[TriangleIndex * 3 + 2] = Triangle.C;
	}
}

/** Uploads the stroke color, then the fill color, of each primitive of the given chunk */
FShaderResourceViewRHIRef CreatePrimitiveColorsView(FRHICommandListBase& InRHICmdList, const FGeometrySceneChunk& InChunk)
{
	TArray<FLinearColor> Colors;
	Colors.Reserve(InChunk.PrimitiveColors.Num() * 2);
	for (const FVertexColors& PrimitiveColors : InChunk.PrimitiveColors)
	{
		Colors.Add(PrimitiveColors.Stroke);
		Colors.Add(PrimitiveColors.Fill);
	}
	return CreateTypedBufferView(InRHICmdList, TEXT("DoodleGeometryPrimitiveColors"), MakeConstArrayView(Colors), PF_A32B32G32R32F);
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

/** Adds the raster pass that draws into the erase mask with the given shaders and parameters */
void AddEraseMaskDrawPass(FRDGBuilder& InGraphBuilder, TShaderRef<FDoodleEraseMaskShader> InVertexShader, TShaderRef<FDoodleEraseMaskShader> InPixelShader, FDoodleEraseMaskParameters* InPassParams, FIntPoint InExtent, uint32 InPrimitiveCount, uint32 InInstanceCount)
{
	InGraphBuilder.AddPass(RDG_EVENT_NAME("DoodleEraseMask"), InPassParams, ERDGPassFlags::Raster,
		[InPassParams, InVertexShader, InPixelShader, InExtent, InPrimitiveCount, InInstanceCount](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(0.f, 0.f, 0.f, static_cast<float>(InExtent.X), static_cast<float>(InExtent.Y), 1.f);

			FGraphicsPipelineStateInitializer PSOInit;
			RHICmdList.ApplyCachedRenderTargets(PSOInit);

			// The smallest value wins in both channels where shapes overlap. Red keeps the distance to the closest edge, and green keeps the most faded value.
			PSOInit.BlendState = TStaticBlendState<CW_RG, BO_Min, BF_One, BF_One>::GetRHI();
			PSOInit.DepthStencilState = TStaticDepthStencilState</*DepthWrite*/false, CF_Always>::GetRHI();
			PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			PSOInit.PrimitiveType = PT_TriangleList;
			PSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
			PSOInit.BoundShaderState.VertexShaderRHI = InVertexShader.GetVertexShader();
			PSOInit.BoundShaderState.PixelShaderRHI  = InPixelShader.GetPixelShader();

			SetGraphicsPipelineState(RHICmdList, PSOInit, /*StencilRef*/0);

			SetShaderParameters(RHICmdList, InVertexShader, InVertexShader.GetVertexShader(), *InPassParams);
			SetShaderParameters(RHICmdList, InPixelShader, InPixelShader.GetPixelShader(), *InPassParams);

			RHICmdList.DrawPrimitive(/*BaseVertexIndex*/0, InPrimitiveCount, InInstanceCount);
		});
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

void AddMSAACompositePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneColorMSAA, FRDGTexture* InOutputTexture, const FSlateSceneDrawParams& InDrawParams, float InOpacity, FRDGTexture* InEraseMask)
{
	Private::FDoodleMSAAResolveColorPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<Private::FDoodleMSAAResolveColorPS::FSampleCount>(InSceneColorMSAA->Desc.NumSamples);
	PermutationVector.Set<Private::FDoodleMSAAResolveColorPS::FEraseMask>(InEraseMask != nullptr);

	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	TShaderMapRef<FScreenPassVS> VertexShader(GlobalShaderMap);
	TShaderMapRef<Private::FDoodleMSAAResolveColorPS> PixelShader(GlobalShaderMap, PermutationVector);

	Private::FDoodleMSAAResolveColorPS::FParameters* const Parameters = InGraphBuilder.AllocParameters<Private::FDoodleMSAAResolveColorPS::FParameters>();
	Parameters->ColorTextureMS = InSceneColorMSAA;
	Parameters->EraseMaskTexture = InEraseMask;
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

void AddCompositePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneColor, FRDGTexture* InOutputTexture, const FSlateSceneDrawParams& InDrawParams, float InOpacity, FRDGTexture* InEraseMask)
{
	Private::FDoodleCompositeColorPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<Private::FDoodleCompositeColorPS::FEraseMask>(InEraseMask != nullptr);

	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	TShaderMapRef<FScreenPassVS> VertexShader(GlobalShaderMap);
	TShaderMapRef<Private::FDoodleCompositeColorPS> PixelShader(GlobalShaderMap, PermutationVector);

	Private::FDoodleCompositeColorPS::FParameters* const Parameters = InGraphBuilder.AllocParameters<Private::FDoodleCompositeColorPS::FParameters>();
	Parameters->ColorTexture = InSceneColor;
	Parameters->EraseMaskTexture = InEraseMask;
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

void AddEraseMaskPass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InMaskTexture, TConstArrayView<FSlateEraseMaskPoint> InTriangleCorners, TConstArrayView<FSlateEraseMaskPoint> InBoxes, TConstArrayView<TArray<FSlateEraseMaskPoint>> InBrushPaths, const FSlateEraseMaskPlacement& InPlacement, const FEraserStyle& InStyle)
{
	static_assert(sizeof(FSlateEraseMaskPoint) == 3 * sizeof(float), "FSlateEraseMaskPoint has to be laid out as DoodleEraseMask.usf reads it");

	const FIntPoint Extent = InMaskTexture->Desc.Extent;

	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	// The first pass clears the mask, and the passes after it draw over it
	ERenderTargetLoadAction LoadAction = ERenderTargetLoadAction::EClear;

	auto MakePassParams = [&InGraphBuilder, InMaskTexture, &InPlacement, &InStyle, Extent, &LoadAction](TConstArrayView<FSlateEraseMaskPoint> InPoints, const TCHAR* InBufferName)
		{
			FRDGBuffer* const PointBuffer = CreateStructuredBuffer(InGraphBuilder
				, InBufferName
				, sizeof(FSlateEraseMaskPoint)
				, InPoints.Num()
				, InPoints.GetData()
				, InPoints.NumBytes());

			Private::FDoodleEraseMaskParameters* const PassParams = InGraphBuilder.AllocParameters<Private::FDoodleEraseMaskParameters>();
			PassParams->Points = InGraphBuilder.CreateSRV(PointBuffer);
			PassParams->PointScale = InPlacement.PointScale;
			PassParams->PointOffset = InPlacement.PointOffset;
			PassParams->RadiusScale = InPlacement.RadiusScale;
			PassParams->InvExtent = FVector2f::UnitVector / FVector2f(Extent);
			PassParams->Opacity = InStyle.Tip.Opacity;
			PassParams->Hardness = InStyle.Tip.Hardness;
			PassParams->RenderTargets[0] = FRenderTargetBinding(InMaskTexture, LoadAction);

			LoadAction = ERenderTargetLoadAction::ELoad;
			return PassParams;
		};

	if (!InTriangleCorners.IsEmpty())
	{
		Private::AddEraseMaskDrawPass(InGraphBuilder
			, TShaderMapRef<Private::FDoodleEraseMaskAreaVS>(GlobalShaderMap)
			, TShaderMapRef<Private::FDoodleEraseMaskAreaPS>(GlobalShaderMap)
			, MakePassParams(InTriangleCorners, TEXT("DoodleEraseMaskPoints"))
			, Extent
			, /*PrimitiveCount*/static_cast<uint32>(InTriangleCorners.Num()) / 3
			, /*InstanceCount*/1);
	}

	// Each box has two points, and draws two triangles
	if (!InBoxes.IsEmpty())
	{
		Private::AddEraseMaskDrawPass(InGraphBuilder
			, TShaderMapRef<Private::FDoodleEraseMaskBoxVS>(GlobalShaderMap)
			, TShaderMapRef<Private::FDoodleEraseMaskBoxPS>(GlobalShaderMap)
			, MakePassParams(InBoxes, TEXT("DoodleEraseMaskBoxes"))
			, Extent
			, /*PrimitiveCount*/2
			, /*InstanceCount*/static_cast<uint32>(InBoxes.Num()) / 2);
	}

	for (const TArray<FSlateEraseMaskPoint>& BrushPath : InBrushPaths)
	{
		if (BrushPath.IsEmpty())
		{
			continue;
		}

		// Each point draws two triangles around the segment that ends at it
		Private::AddEraseMaskDrawPass(InGraphBuilder
			, TShaderMapRef<Private::FDoodleEraseMaskVS>(GlobalShaderMap)
			, TShaderMapRef<Private::FDoodleEraseMaskPS>(GlobalShaderMap)
			, MakePassParams(BrushPath, TEXT("DoodleEraseMaskBrushPath"))
			, Extent
			, /*PrimitiveCount*/2
			, /*InstanceCount*/static_cast<uint32>(BrushPath.Num()));
	}
}

void AddStrokePreviewPass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InTargetTexture, const FSlateStrokePreviewDraw& InDraw, const FSlateSceneDrawParams& InDrawParams, float InDisplayGamma)
{
	if (InDraw.Points.IsEmpty() || InDraw.Tiles.IsEmpty() || InDraw.TileSegments.IsEmpty())
	{
		return;
	}

	static_assert(sizeof(FSlateStrokePreviewPoint) == 4 * sizeof(float), "FSlateStrokePreviewPoint has to be laid out as DoodleStrokePreview.usf reads it");
	static_assert(sizeof(FSlateStrokePreviewTile) == 5 * sizeof(uint32), "FSlateStrokePreviewTile has to be laid out as DoodleStrokePreview.usf reads it");

	FRDGBuffer* const PointBuffer = CreateStructuredBuffer(InGraphBuilder
		, TEXT("DoodleStrokePreviewPoints")
		, sizeof(FSlateStrokePreviewPoint)
		, InDraw.Points.Num()
		, InDraw.Points.GetData()
		, InDraw.Points.NumBytes());

	FRDGBuffer* const TileBuffer = CreateStructuredBuffer(InGraphBuilder
		, TEXT("DoodleStrokePreviewTiles")
		, sizeof(FSlateStrokePreviewTile)
		, InDraw.Tiles.Num()
		, InDraw.Tiles.GetData()
		, InDraw.Tiles.NumBytes());

	FRDGBuffer* const TileSegmentBuffer = CreateStructuredBuffer(InGraphBuilder
		, TEXT("DoodleStrokePreviewTileSegments")
		, sizeof(uint32)
		, InDraw.TileSegments.Num()
		, InDraw.TileSegments.GetData()
		, InDraw.TileSegments.NumBytes());

	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	const TShaderMapRef<Private::FDoodleStrokePreviewVS> VertexShader(GlobalShaderMap);
	const TShaderMapRef<Private::FDoodleStrokePreviewPS> PixelShader(GlobalShaderMap);

	Private::FDoodleStrokePreviewParameters* const PassParams = InGraphBuilder.AllocParameters<Private::FDoodleStrokePreviewParameters>();
	PassParams->CanvasTransform = Private::MakeCanvasTransform(InDrawParams);
	PassParams->DisplayGamma = InDisplayGamma;
	PassParams->StrokeColor = FVector4f(InDraw.Color);
	PassParams->TargetSampleCount = InTargetTexture->Desc.NumSamples;
	PassParams->TileSize = InDraw.TileSize;
	PassParams->LastPointIndex = static_cast<uint32>(InDraw.Points.Num() - 1);
	PassParams->StrokePoints = InGraphBuilder.CreateSRV(PointBuffer);
	PassParams->Tiles = InGraphBuilder.CreateSRV(TileBuffer);
	PassParams->TileSegments = InGraphBuilder.CreateSRV(TileSegmentBuffer);
	PassParams->RenderTargets[0] = FRenderTargetBinding(InTargetTexture, ERenderTargetLoadAction::ELoad);

	// Metal hangs when it draws into a multisampled target with no depth stencil bound (UE-217933)
	if (FRDGTexture* const CoverageStencil = CreateMSAACoverageStencil(InGraphBuilder, InTargetTexture, InTargetTexture->Desc.NumSamples))
	{
		PassParams->RenderTargets.DepthStencil = FDepthStencilBinding(CoverageStencil
			, ERenderTargetLoadAction::ENoAction
			, ERenderTargetLoadAction::EClear
			, FExclusiveDepthStencil::DepthNop_StencilWrite);
	}

	const uint32 TileCount = static_cast<uint32>(InDraw.Tiles.Num());

	InGraphBuilder.AddPass(RDG_EVENT_NAME("DoodleStrokePreview"), PassParams, ERDGPassFlags::Raster,
		[PassParams, VertexShader, PixelShader, TileCount, CanvasRect = InDrawParams.CanvasRect, ClippingRect = InDrawParams.ClippingRect](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(CanvasRect.Min.X, CanvasRect.Min.Y, 0.f, CanvasRect.Max.X, CanvasRect.Max.Y, 1.f);
			RHICmdList.SetScissorRect(/*bEnable*/true, ClippingRect.Min.X, ClippingRect.Min.Y, ClippingRect.Max.X, ClippingRect.Max.Y);

			FGraphicsPipelineStateInitializer PSOInit;
			RHICmdList.ApplyCachedRenderTargets(PSOInit);
			PSOInit.BlendState = GetSceneBlendState();
			PSOInit.DepthStencilState = TStaticDepthStencilState</*DepthWrite*/false, CF_Always>::GetRHI();
			PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			PSOInit.PrimitiveType = PT_TriangleList;
			PSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
			PSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			PSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

			SetGraphicsPipelineState(RHICmdList, PSOInit, /*StencilRef*/0);

			SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), *PassParams);
			SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *PassParams);

			// Two triangles cover each tile
			RHICmdList.DrawPrimitive(/*BaseVertexIndex*/0, /*NumPrimitives*/2, /*NumInstances*/TileCount);
		});
}

void AddPrimitivesWireframe_RenderThread(FBatchedElements* InBatchedElements, const FGeometryScene& InGeometryScene, TConstArrayView<FTransform2f> InPrimitiveTransforms, const FSlateSceneDrawParams& InDrawParams)
{
	InBatchedElements->AddReserveLines(InGeometryScene.TriangleCount * 3); // 3 lines per triangle

	constexpr FLinearColor WireframeColor(0.5f, 0.5f, 0.5f, 1.f);

	for (int32 ChunkIndex = 0; ChunkIndex < InGeometryScene.Chunks.Num(); ++ChunkIndex)
	{
		const FGeometrySceneChunk& Chunk = *InGeometryScene.Chunks[ChunkIndex];
		const int32 PrimitiveStart = InGeometryScene.ChunkPrimitiveStarts[ChunkIndex];

		for (int32 ChunkPrimitiveIndex = 0; ChunkPrimitiveIndex < Chunk.Num(); ++ChunkPrimitiveIndex)
		{
			if (!InPrimitiveTransforms.IsValidIndex(PrimitiveStart + ChunkPrimitiveIndex))
			{
				return;
			}

			const FTransform2f& Transform = InPrimitiveTransforms[PrimitiveStart + ChunkPrimitiveIndex];

			auto GetPoint = [&InDrawParams, &Chunk, &Transform](int32 InIndex)
				{
					const FVector4f Position = Private::MakeVertexPosition(Transform.TransformPoint(Chunk.Vertices[InIndex]), InDrawParams);
					return FVector(Position.X, Position.Y, 0.f);
				};

			for (const FGeometryPrimitiveMesh::FTriangle& Triangle : Chunk.GetPrimitiveTriangles(ChunkPrimitiveIndex))
			{
				InBatchedElements->AddLine(GetPoint(Triangle.A), GetPoint(Triangle.B), WireframeColor, FHitProxyId());
				InBatchedElements->AddLine(GetPoint(Triangle.B), GetPoint(Triangle.C), WireframeColor, FHitProxyId());
				InBatchedElements->AddLine(GetPoint(Triangle.C), GetPoint(Triangle.A), WireframeColor, FHitProxyId());
			}
		}
	}
}

bool FGeometryChunkBuffers::IsValid() const
{
	return Positions.IsValid() && PrimitiveIndices.IsValid() && PrimitiveColors.IsValid() && PrimitiveFillVertexStarts.IsValid() && Indices.IsValid()
		&& StrokePointRanges.IsValid() == StrokePoints.IsValid()
		&& StrokePointRangeLists.IsValid() == StrokePoints.IsValid()
		&& ListedStrokePointRanges.IsValid() == StrokePoints.IsValid()
		&& ListedStrokePointRangeOpacities.IsValid() == StrokePoints.IsValid();
}

TArray<FGeometryChunkBuffers> CreateGeometryChunkBuffers(FRHICommandListBase& InRHICmdList, TConstArrayView<const FGeometrySceneChunk*> InChunks)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::CreateGeometryChunkBuffers);

	// The command list makes and finalizes the buffers on this thread. Only writing into them runs on other threads.
	TArray<TUniquePtr<Private::FChunkBufferInitializers>> Initializers;
	Initializers.Reserve(InChunks.Num());
	for (const FGeometrySceneChunk* Chunk : InChunks)
	{
		TUniquePtr<Private::FChunkBufferInitializers>& ChunkInitializers = Initializers.AddDefaulted_GetRef();
		if (Chunk && !Chunk->Triangles.IsEmpty())
		{
			ChunkInitializers = Private::MakeChunkBufferInitializers(InRHICmdList, *Chunk);
		}
	}

	// Chunks differ a lot in size, so the work is unbalanced
	ParallelFor(TEXT("UE::Doodle::CreateGeometryChunkBuffers"), InChunks.Num(), /*MinBatchSize*/1,
		[&Initializers, &InChunks](int32 InChunkIndex)
		{
			if (Initializers[InChunkIndex])
			{
				Private::FillChunkBuffers(*Initializers[InChunkIndex], *InChunks[InChunkIndex]);
			}
		}
		, EParallelForFlags::Unbalanced);

	TArray<FGeometryChunkBuffers> Buffers;
	Buffers.SetNum(InChunks.Num());
	for (int32 ChunkIndex = 0; ChunkIndex < InChunks.Num(); ++ChunkIndex)
	{
		if (Private::FChunkBufferInitializers* const ChunkInitializers = Initializers[ChunkIndex].Get())
		{
			FGeometryChunkBuffers& ChunkBuffers = Buffers[ChunkIndex];
			ChunkBuffers.Positions = ChunkInitializers->Positions.Finalize();
			ChunkBuffers.PrimitiveIndices = ChunkInitializers->PrimitiveIndices.Finalize();
			ChunkBuffers.PrimitiveColors = Private::CreatePrimitiveColorsView(InRHICmdList, *InChunks[ChunkIndex]);
			ChunkBuffers.PrimitiveFillVertexStarts = Private::CreateTypedBufferView(InRHICmdList, TEXT("DoodleGeometryPrimitiveFillVertexStarts"), MakeConstArrayView(InChunks[ChunkIndex]->PrimitiveFillVertexStarts), PF_R32_SINT);
			ChunkBuffers.Indices = ChunkInitializers->Indices.Finalize();
			if (ChunkInitializers->StrokePointRanges.IsSet())
			{
				static_assert(sizeof(FGeometryStrokePoint) == sizeof(FVector4f), "The geometry shader reads each stroke point as a float4");

				ChunkBuffers.StrokePointRanges = ChunkInitializers->StrokePointRanges->Finalize();
				ChunkBuffers.StrokePoints = Private::CreateStructuredBufferView<FGeometryStrokePoint>(InRHICmdList, TEXT("DoodleGeometryStrokePoints"), InChunks[ChunkIndex]->StrokePoints);

				static_assert(sizeof(FGeometryStrokePointRangeList) == sizeof(FUintVector2), "The geometry shader reads each list of stroke point ranges as a uint2");

				ChunkBuffers.StrokePointRangeLists = Private::CreateStructuredBufferView<FGeometryStrokePointRangeList>(InRHICmdList, TEXT("DoodleGeometryStrokePointRangeLists"), InChunks[ChunkIndex]->StrokePointRangeLists);
				ChunkBuffers.ListedStrokePointRanges = Private::CreateListedStrokePointRangesView(InRHICmdList, *InChunks[ChunkIndex]);
				ChunkBuffers.ListedStrokePointRangeOpacities = Private::CreateStructuredBufferView<float>(InRHICmdList, TEXT("DoodleGeometryListedStrokePointRangeOpacities"), InChunks[ChunkIndex]->ListedStrokePointRangeOpacities);
			}
			ChunkBuffers.NumVertices = static_cast<uint32>(InChunks[ChunkIndex]->Vertices.Num());
		}
	}
	return Buffers;
}

FGeometryEraseBuffers CreateGeometryEraseBuffers(FRHICommandListBase& InRHICmdList, const FGeometrySceneErase& InGeometryErase)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UE::Doodle::CreateGeometryEraseBuffers);

	const TConstArrayView<TSharedPtr<const FGeometryPrimitiveErase>> Primitives = InGeometryErase.Primitives;

	// The layout must match DoodleErase.ush. Each primitive has its grid, where its data starts, its size in cells and its flags.
	static_assert(sizeof(FGeometryErasePoint) == 4 * sizeof(float), "DoodleErase.ush reads FGeometryErasePoint as three floats and a stroke index");
	constexpr int32 MaxGridSize = 0xFFF;
	constexpr uint32 GridHeightShift = 12;
	constexpr uint32 GridTestsCoverage = 1u << 24;
	constexpr uint32 GridSoft = 1u << 25;

	// Flags in the cell starts and entries that let the shaders skip work. The entries keep their kind in the bits under the entry flags.
	constexpr uint32 CellSoft = 1u << 29;
	constexpr uint32 CellFullOpacity = 1u << 30;
	constexpr uint32 EntryHard = 1u << 30;
	constexpr uint32 EntryPartialOpacity = 1u << 31;
	static_assert((static_cast<uint32>(FGeometryPrimitiveErase::EntryKinds) & (EntryHard | EntryPartialOpacity)) == 0, "The entry flags must not overlap the entry kinds");

	// Each primitive's data goes to its own part of the buffers, so that the primitives are packed in parallel
	struct FBufferStarts
	{
		int32 CellStart = 0;
		int32 Entry = 0;
		int32 Point = 0;
		int32 Stroke = 0;
	};

	TArray<FBufferStarts> PrimitiveStarts;
	PrimitiveStarts.Reserve(Primitives.Num());
	TArray<int32> UploadedPrimitiveIndices;
	UploadedPrimitiveIndices.Reserve(Primitives.Num());
	FBufferStarts Counts;
	for (int32 PrimitiveIndex = 0; PrimitiveIndex < Primitives.Num(); ++PrimitiveIndex)
	{
		PrimitiveStarts.Add(Counts);

		const FGeometryPrimitiveErase* const Erase = Primitives[PrimitiveIndex].Get();
		if (!Erase || !ensureMsgf(Erase->Width <= MaxGridSize && Erase->Height <= MaxGridSize, TEXT("Erase grid of %d by %d cells is too large to upload"), Erase->Width, Erase->Height))
		{
			continue;
		}

		UploadedPrimitiveIndices.Add(PrimitiveIndex);
		Counts.CellStart += Erase->CellStarts.Num();
		Counts.Entry += Erase->Entries.Num();
		Counts.Point += Erase->Points.Num();
		Counts.Stroke += Erase->Strokes.Num();
	}

	// Without erase data, nothing is erased
	if (Counts.CellStart == 0)
	{
		return {};
	}

	TArray<FVector4f> Grids;
	TArray<FUintVector4> GridCells;
	TArray<uint32> CellStarts;
	TArray<uint32> Entries;
	TArray<FGeometryErasePoint> Points;
	TArray<FVector2f> Strokes;

	// A primitive that isn't uploaded keeps a zero grid with no flags
	Grids.SetNumZeroed(Primitives.Num());
	GridCells.SetNumZeroed(Primitives.Num());
	CellStarts.SetNum(Counts.CellStart);
	Entries.SetNum(Counts.Entry);
	Points.SetNum(Counts.Point);
	Strokes.SetNum(Counts.Stroke);

	ParallelFor(TEXT("UE::Doodle::CreateGeometryEraseBuffers"), UploadedPrimitiveIndices.Num(), /*MinBatchSize*/1,
		[&InGeometryErase, Primitives, &PrimitiveStarts, &UploadedPrimitiveIndices, &Grids, &GridCells, &CellStarts, &Entries, &Points, &Strokes](int32 InUploadIndex)
		{
			const int32 PrimitiveIndex = UploadedPrimitiveIndices[InUploadIndex];
			const FGeometryPrimitiveErase* const Erase = Primitives[PrimitiveIndex].Get();
			const FBufferStarts& Start = PrimitiveStarts[PrimitiveIndex];

			// Only geometry with erased parts needs the test at each sample
			const EGeometryEraseState PrimitiveState = InGeometryErase.PrimitiveEraseStates.IsValidIndex(PrimitiveIndex)
				? InGeometryErase.PrimitiveEraseStates[PrimitiveIndex]
				: EGeometryEraseState::Any;

			// An entry gets the flags of its stroke
			TArray<uint32, TInlineAllocator<16>> StrokeFlags;
			StrokeFlags.Reserve(Erase->Strokes.Num());
			for (const FEraserTip& Stroke : Erase->Strokes)
			{
				uint32 EntryFlags = 0;
				if (Stroke.Opacity < 1.f)
				{
					EntryFlags |= EntryPartialOpacity;
				}

				if (Stroke.IsHard())
				{
					EntryFlags |= EntryHard;
				}
				StrokeFlags.Add(EntryFlags);
			}

			// Only strokes at full opacity and erased cells hide samples
			const bool bHasFullOpacityStroke = Algo::AnyOf(StrokeFlags,
				[](uint32 InEntryFlags)
				{
					return (InEntryFlags & EntryPartialOpacity) == 0;
				});

			// A stroke is dropped once all the cells it reaches are erased, so the erased cells are checked too
			const bool bHasErasedCell = Algo::AnyOf(Erase->CellStarts,
				[](uint32 InCellStart)
				{
					return (InCellStart & FGeometryPrimitiveErase::ErasedCell) != 0;
				});

			// Only soft and partial strokes fade the geometry
			const bool bHasSoft = Algo::AnyOf(StrokeFlags,
				[](uint32 InEntryFlags)
				{
					return (InEntryFlags & EntryHard) == 0;
				});

			const bool bCanHideSamples = bHasFullOpacityStroke || bHasErasedCell;

			uint32 Flags = 0;
			if (PrimitiveState != EGeometryEraseState::Shown && bCanHideSamples)
			{
				Flags |= GridTestsCoverage;
			}

			if (bHasSoft)
			{
				Flags |= GridSoft;
			}

			Grids[PrimitiveIndex] = FVector4f(Erase->Origin.X, Erase->Origin.Y, 1.f / Erase->CellSize, 0.f);

			// The low 12 bits of w hold the width in cells. The next 12 bits hold the height. The grid flags are above them.
			GridCells[PrimitiveIndex] = FUintVector4(Start.CellStart, Start.Entry, Start.Point, static_cast<uint32>(Erase->Width) | (static_cast<uint32>(Erase->Height) << GridHeightShift) | Flags);

			// Cell starts and entries count from the primitive's own first entry and point, so they are copied as they are. Flags are added that say what their strokes do.
			auto GetEntryFlags =
				[Erase, &StrokeFlags](int32 InEntry)
				{
					return StrokeFlags[Erase->GetEntryStroke(InEntry)];
				};

			const int32 CellCount = Erase->Width * Erase->Height;
			for (int32 CellIndex = 0; CellIndex < CellCount; ++CellIndex)
			{
				uint32 CellFlags = 0;
				for (const int32 Entry : Erase->GetCellEntries(CellIndex))
				{
					const uint32 EntryFlags = GetEntryFlags(Entry);
					if ((EntryFlags & EntryPartialOpacity) == 0)
					{
						CellFlags |= CellFullOpacity;
					}

					if ((EntryFlags & EntryHard) == 0)
					{
						CellFlags |= CellSoft;
					}
				}
				CellStarts[Start.CellStart + CellIndex] = Erase->CellStarts[CellIndex] | CellFlags;
			}
			CellStarts[Start.CellStart + CellCount] = Erase->CellStarts[CellCount];

			// The stroke indices of the points and cover entries count from the primitive's first stroke. They are changed to count from the first stroke in the buffer.
			for (int32 Index = 0; Index < Erase->Entries.Num(); ++Index)
			{
				const int32 Entry = Erase->Entries[Index];
				const int32 BufferEntry = FGeometryPrimitiveErase::GetEntryKind(Entry) == FGeometryPrimitiveErase::CoverEntry
					? Entry + Start.Stroke
					: Entry;
				Entries[Start.Entry + Index] = static_cast<uint32>(BufferEntry) | GetEntryFlags(Entry);
			}

			for (int32 Index = 0; Index < Erase->Points.Num(); ++Index)
			{
				FGeometryErasePoint& Point = Points[Start.Point + Index];
				Point = Erase->Points[Index];
				Point.Stroke += Start.Stroke;
			}

			for (int32 Index = 0; Index < Erase->Strokes.Num(); ++Index)
			{
				const FEraserTip& Stroke = Erase->Strokes[Index];
				Strokes[Start.Stroke + Index] = FVector2f(Stroke.Opacity, Stroke.Hardness);
			}
		}
		, EParallelForFlags::Unbalanced);

	FGeometryEraseBuffers Buffers;
	Buffers.Grids = Private::CreateTypedBufferView(InRHICmdList, TEXT("DoodleEraseGrids"), MakeConstArrayView(Grids), PF_A32B32G32R32F);
	Buffers.GridCells = Private::CreateTypedBufferView(InRHICmdList, TEXT("DoodleEraseGridCells"), MakeConstArrayView(GridCells), PF_R32G32B32A32_UINT);
	Buffers.CellStarts = Private::CreateStructuredBufferView(InRHICmdList, TEXT("DoodleEraseCellStarts"), MakeConstArrayView(CellStarts));
	Buffers.Entries = Private::CreateStructuredBufferView(InRHICmdList, TEXT("DoodleEraseEntries"), MakeConstArrayView(Entries));
	Buffers.Points = Private::CreateStructuredBufferView(InRHICmdList, TEXT("DoodleErasePoints"), MakeConstArrayView(Points));
	Buffers.Strokes = Private::CreateStructuredBufferView(InRHICmdList, TEXT("DoodleEraseStrokes"), MakeConstArrayView(Strokes));
	Buffers.PrimitiveCount = static_cast<uint32>(Primitives.Num());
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
	if (InGeometryScene.TriangleCount <= 0)
	{
		return {};
	}

	FGeometryIndexRange* const Ranges = InGraphBuilder.AllocPODArray<FGeometryIndexRange>(InGeometryScene.Chunks.Num());
	int32 RangeCount = 0;

	for (int32 ChunkIndex = 0; ChunkIndex < InGeometryScene.Chunks.Num(); ++ChunkIndex)
	{
		const int32 TriangleCount = InGeometryScene.Chunks[ChunkIndex]->Triangles.Num();
		if (TriangleCount > 0)
		{
			Ranges[RangeCount++] = FGeometryIndexRange
				{
					.Chunk = ChunkIndex,
					.PrimitiveIndexOffset = static_cast<uint32>(InGeometryScene.ChunkPrimitiveStarts[ChunkIndex]),
					.StartIndex = 0,
					.NumPrimitives = static_cast<uint32>(TriangleCount),
				};
		}
	}

	return TConstArrayView<FGeometryIndexRange>(Ranges, RangeCount);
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
		const int32 ChunkIndex = InGeometryScene.FindChunk(PrimitiveIndex);
		if (ChunkIndex == INDEX_NONE)
		{
			continue;
		}

		const FGeometrySceneChunk& Chunk = *InGeometryScene.Chunks[ChunkIndex];
		const int32 ChunkPrimitiveIndex = PrimitiveIndex - InGeometryScene.ChunkPrimitiveStarts[ChunkIndex];
		const int32 TriangleCount = Chunk.GetPrimitiveTriangles(ChunkPrimitiveIndex).Num();
		if (TriangleCount <= 0)
		{
			continue;
		}

		const uint32 StartIndex = static_cast<uint32>(Chunk.PrimitiveTriangleStarts[ChunkPrimitiveIndex]) * 3;

		// Primitives next to each other in a chunk have their triangles next to each other, so they draw as one range
		if (RangeCount > 0)
		{
			FGeometryIndexRange& LastRange = Ranges[RangeCount - 1];
			if (LastRange.Chunk == ChunkIndex && LastRange.StartIndex + LastRange.NumPrimitives * 3 == StartIndex)
			{
				LastRange.NumPrimitives += static_cast<uint32>(TriangleCount);
				continue;
			}
		}

		Ranges[RangeCount++] = FGeometryIndexRange
			{
				.Chunk = ChunkIndex,
				.PrimitiveIndexOffset = static_cast<uint32>(InGeometryScene.ChunkPrimitiveStarts[ChunkIndex]),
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
	if (!InDraw.ChunkBuffers.IsValid() || InDraw.ChunkBuffers->IsEmpty() || !InDraw.PrimitiveTransforms.IsValid() || InDraw.Ranges.IsEmpty())
	{
		return;
	}

	const bool bWritesPrimitiveDepth = InRenderState.DepthPrimitiveCount > 0;
	ensureMsgf(!bWritesPrimitiveDepth || InDepthStencilTexture, TEXT("Doodle geometry pass ordering primitives by depth has no depth target bound"));

	const bool bRangesInOrder = Algo::IsSortedBy(InDraw.Ranges,
		[](const FGeometryIndexRange& InRange)
		{
			return MakeTuple(InRange.Chunk, InRange.StartIndex);
		});
	ensureMsgf(!bWritesPrimitiveDepth || bRangesInOrder, TEXT("Doodle geometry pass ordering primitives by depth has to draw its ranges in order"));

	constexpr int32 MaxDepthPrimitiveCount = 1 << 22;
	ensureMsgf(InRenderState.DepthPrimitiveCount < MaxDepthPrimitiveCount, TEXT("Doodle geometry pass orders by depth. There are %d, more than the %d a float can tell apart"), InRenderState.DepthPrimitiveCount, MaxDepthPrimitiveCount);

	FGlobalShaderMap* const GlobalShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);

	Private::FDoodleGeometryPS::FPermutationDomain PixelShaderPermutation;
	PixelShaderPermutation.Set<Private::FDoodleGeometryPS::FErase>(InDraw.EraseBuffers.IsValid());
	PixelShaderPermutation.Set<Private::FDoodleGeometryPS::FSolidColor>(InDraw.bSolidColor);
	PixelShaderPermutation.Set<Private::FDoodleGeometryPS::FEraseMask>(InDraw.EraseMask != nullptr);

	// A solid color draw ignores stroke opacities, so all its chunks use the plain shaders
	const bool bDrawsStrokeOpacities = !InDraw.bSolidColor;

	Private::FDoodleGeometryPS::FPermutationDomain StrokeOpacityPixelShaderPermutation = PixelShaderPermutation;
	StrokeOpacityPixelShaderPermutation.Set<Private::FDoodleGeometryPS::FStrokeOpacity>(bDrawsStrokeOpacities);

	const Private::FDoodleGeometryVS::FPermutationDomain VertexShaderPermutation;

	Private::FDoodleGeometryVS::FPermutationDomain StrokeOpacityVertexShaderPermutation = VertexShaderPermutation;
	StrokeOpacityVertexShaderPermutation.Set<Private::FDoodleGeometryVS::FStrokeOpacity>(true);

	// Chunks without stroke opacities draw with fewer vertex streams and a simpler pixel shader
	const TShaderMapRef<Private::FDoodleGeometryVS> VertexShader(GlobalShaderMap, VertexShaderPermutation);
	const TShaderMapRef<Private::FDoodleGeometryPS> PixelShader(GlobalShaderMap, PixelShaderPermutation);
	const TShaderMapRef<Private::FDoodleGeometryVS> StrokeOpacityVertexShader(GlobalShaderMap, StrokeOpacityVertexShaderPermutation);
	const TShaderMapRef<Private::FDoodleGeometryPS> StrokeOpacityPixelShader(GlobalShaderMap, StrokeOpacityPixelShaderPermutation);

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
	PassParams->EraseGrids = EraseBuffers.Grids.GetReference();
	PassParams->EraseGridCells = EraseBuffers.GridCells.GetReference();
	PassParams->EraseCellStarts = EraseBuffers.CellStarts.GetReference();
	PassParams->EraseEntries = EraseBuffers.Entries.GetReference();
	PassParams->ErasePoints = EraseBuffers.Points.GetReference();
	PassParams->EraseStrokes = EraseBuffers.Strokes.GetReference();
	PassParams->EraseSoftEnabled = InDraw.bSoftErase ? 1u : 0u;

	// Null for draws without an erase mask, whose pixel shader permutation doesn't read it
	PassParams->EraseMaskTexture = InDraw.EraseMask;
	PassParams->EraseMaskSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp>::GetRHI();
	PassParams->EraseMaskInvExtent = InDraw.EraseMask ? FVector2f::UnitVector / FVector2f(InDraw.EraseMask->Desc.Extent) : FVector2f::ZeroVector;

	if (InDepthStencilTexture)
	{
		// The primitive depths only order the primitives of this pass
		PassParams->RenderTargets.DepthStencil = FDepthStencilBinding(InDepthStencilTexture
			, bWritesPrimitiveDepth ? ERenderTargetLoadAction::EClear : ERenderTargetLoadAction::ENoAction
			, bWritesPrimitiveDepth ? ERenderTargetLoadAction::ENoAction : ERenderTargetLoadAction::EClear
			, bWritesPrimitiveDepth ? FExclusiveDepthStencil::DepthWrite_StencilNop : FExclusiveDepthStencil::DepthNop_StencilWrite);
	}

	InGraphBuilder.AddPass(MoveTemp(InPassName), PassParams, ERDGPassFlags::Raster,
		[PassParams, VertexShader, PixelShader, StrokeOpacityVertexShader, StrokeOpacityPixelShader, bDrawsStrokeOpacities, InDraw, InRenderState, CanvasRect = InDrawParams.CanvasRect, ClippingRect = InDrawParams.ClippingRect](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(CanvasRect.Min.X, CanvasRect.Min.Y, 0.f, CanvasRect.Max.X, CanvasRect.Max.Y, 1.f);
			RHICmdList.SetScissorRect(/*bEnable*/true, ClippingRect.Min.X, ClippingRect.Min.Y, ClippingRect.Max.X, ClippingRect.Max.Y);

			FGraphicsPipelineStateInitializer PSOInit;
			RHICmdList.ApplyCachedRenderTargets(PSOInit);
			PSOInit.BlendState = InRenderState.BlendState;
			PSOInit.DepthStencilState = InRenderState.DepthStencilState;
			PSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
			PSOInit.PrimitiveType = PT_TriangleList;

			// Each chunk has buffers of its own, and its vertices hold the index of their primitive in the chunk
			Private::FDoodleGeometryParameters ChunkParams = *PassParams;
			int32 CurrentChunk = INDEX_NONE;
			TOptional<bool> bCurrentStrokeOpacity;

			const TArray<FGeometryChunkBuffers>& ChunkBuffers = *InDraw.ChunkBuffers;
			for (const FGeometryIndexRange& Range : InDraw.Ranges)
			{
				if (!ChunkBuffers.IsValidIndex(Range.Chunk) || !ChunkBuffers[Range.Chunk].IsValid())
				{
					continue;
				}

				const FGeometryChunkBuffers& Buffers = ChunkBuffers[Range.Chunk];
				const bool bStrokeOpacity = bDrawsStrokeOpacities && Buffers.HasStrokeOpacities();
				const TShaderMapRef<Private::FDoodleGeometryVS>& ChunkVertexShader = bStrokeOpacity ? StrokeOpacityVertexShader : VertexShader;
				const TShaderMapRef<Private::FDoodleGeometryPS>& ChunkPixelShader = bStrokeOpacity ? StrokeOpacityPixelShader : PixelShader;

				if (!bCurrentStrokeOpacity.IsSet() || *bCurrentStrokeOpacity != bStrokeOpacity)
				{
					bCurrentStrokeOpacity = bStrokeOpacity;

					PSOInit.BoundShaderState.VertexDeclarationRHI = bStrokeOpacity
						? Private::GGeometryVertexDeclarations.StrokeOpacityVertexDeclarationRHI
						: Private::GGeometryVertexDeclarations.VertexDeclarationRHI;
					PSOInit.BoundShaderState.VertexShaderRHI = ChunkVertexShader.GetVertexShader();
					PSOInit.BoundShaderState.PixelShaderRHI = ChunkPixelShader.GetPixelShader();

					SetGraphicsPipelineState(RHICmdList, PSOInit, /*StencilRef*/0);

					// The stroke opacity pixel shader reads the stroke points of each chunk, so it gets its parameters with the chunk
					if (!bStrokeOpacity)
					{
						SetShaderParameters(RHICmdList, ChunkPixelShader, ChunkPixelShader.GetPixelShader(), *PassParams);
					}

					// The new shaders need the chunk's parameters and streams too
					CurrentChunk = INDEX_NONE;
				}

				if (Range.Chunk != CurrentChunk)
				{
					CurrentChunk = Range.Chunk;
					ChunkParams.PrimitiveIndexOffset = Range.PrimitiveIndexOffset;
					ChunkParams.PrimitiveColors = Buffers.PrimitiveColors.GetReference();
					ChunkParams.PrimitiveFillVertexStarts = Buffers.PrimitiveFillVertexStarts.GetReference();
					ChunkParams.StrokePoints = Buffers.StrokePoints.GetReference();
					ChunkParams.StrokePointRangeLists = Buffers.StrokePointRangeLists.GetReference();
					ChunkParams.ListedStrokePointRanges = Buffers.ListedStrokePointRanges.GetReference();
					ChunkParams.ListedStrokePointRangeOpacities = Buffers.ListedStrokePointRangeOpacities.GetReference();
					SetShaderParameters(RHICmdList, ChunkVertexShader, ChunkVertexShader.GetVertexShader(), ChunkParams);

					RHICmdList.SetStreamSource(/*StreamIndex*/0, Buffers.Positions, /*Offset*/0);
					RHICmdList.SetStreamSource(/*StreamIndex*/1, Buffers.PrimitiveIndices, /*Offset*/0);
					if (bStrokeOpacity)
					{
						RHICmdList.SetStreamSource(/*StreamIndex*/2, Buffers.StrokePointRanges, /*Offset*/0);
						SetShaderParameters(RHICmdList, ChunkPixelShader, ChunkPixelShader.GetPixelShader(), ChunkParams);
					}
				}

				RHICmdList.DrawIndexedPrimitive(Buffers.Indices
					, /*BaseVertexIndex*/0
					, /*FirstInstance*/0
					, Buffers.NumVertices
					, Range.StartIndex
					, Range.NumPrimitives
					, /*NumInstances*/1);
			}
		});
}

} // UE::Doodle
