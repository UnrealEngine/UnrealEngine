// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DebugDrawViewExtension.h"

// Macro comes from DebugDrawViewExtension.h. When off, nothing below compiles into the target - no render/shader
// includes, no view extension, no shader types. (The shaders still cook: the cook commandlet runs WITH_EDITOR, where the macro is on.)
#if UE_DEBUG_RENDERING_ENABLED

#include "Algo/Sort.h"
#include "CommonRenderResources.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DebugDrawCVarNames.h"
#include "DebugDrawInternal.h"
#include "Engine/EngineTypes.h"
#include "FXRenderingUtils.h"
#include "GlobalShader.h"
#include "Misc/MemStack.h"
#include "PipelineStateCache.h"
#include "PixelShaderUtils.h"
#include "PooledRenderTarget.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "RHIStrings.h"
#include "SceneInterface.h"
#include "SceneRenderTargetParameters.h"
#include "SceneTexturesConfig.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"
#include "Templates/Sorting.h"
#include "Textures/SlateShaderResource.h"

namespace UE::DebugDraw::Private
{
	//------------------------------------------------------------------------------------------
	// Shader parameter structs

	// Projection uniforms use the engine's PreViewTranslation / TranslatedWorldToClip pattern (SceneView.h:401, FViewMatrices::GetTranslatedWorldToClip).
	// Per-vertex we compute TranslatedPos = WorldPos + PreViewTranslation in the shader, then project.
	// This catastrophic-cancellation in float keeps the projected-position precision tied to the camera-relative offset rather than the absolute world coordinate,
	// which is what scene rendering does and is what avoids the ground-flush clipping that absolute WorldToClip produces on maps with the camera far from world origin.
	BEGIN_SHADER_PARAMETER_STRUCT(FDebugDrawLineParameters,)
		// 'LineDataBuffer' / 'TriangleDataBuffer' to match the .usf rename:
		// PSSL (PS5) treats Line / Triangle as reserved geometry-shader primitive keywords and rejects identifiers like 'LineBuffer'. See DebugDrawLine.usf.
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FGpuLine>, LineDataBuffer)
		SHADER_PARAMETER(FMatrix44f, TranslatedWorldToClip)
		SHADER_PARAMETER(FVector3f, PreViewTranslation)
		SHADER_PARAMETER(FVector2f, ViewportSizePx)
		SHADER_PARAMETER(float, NearClippingDistance)
		// Orthographic views have clip.w == 1 for every vertex, so the shader must skip the near-plane W clip for them; see LoadAndProjectLine.
		SHADER_PARAMETER(uint32, bIsPerspectiveProjection)
		// Orthographic thick lines billboard around this axis instead of toward the camera position.
		SHADER_PARAMETER(FVector3f, ViewForward)
		// First*Index / *Count select the run of the shared per-tier buffer this draw covers; see FDrawWindow.
		SHADER_PARAMETER(uint32, FirstLineIndex)
		SHADER_PARAMETER(uint32, LineCount)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	// CameraX / CameraY are the normalized world-space directions of clip-space +X / +Y, derived with the technique
	// FBatchedElements uses but from the translated matrix - see the derivation site in PostRenderView for why.
	BEGIN_SHADER_PARAMETER_STRUCT(FDebugDrawPointParameters,)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FGpuPoint>, PointDataBuffer)
		SHADER_PARAMETER(FMatrix44f, TranslatedWorldToClip)
		SHADER_PARAMETER(FVector3f, PreViewTranslation)
		SHADER_PARAMETER(FVector3f, CameraX)
		SHADER_PARAMETER(FVector3f, CameraY)
		SHADER_PARAMETER(FVector2f, ViewportSizePx)
		SHADER_PARAMETER(uint32, FirstPointIndex)
		SHADER_PARAMETER(uint32, PointCount)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	BEGIN_SHADER_PARAMETER_STRUCT(FDebugDrawTriangleParameters,)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FGpuTriangle>, TriangleDataBuffer)
		SHADER_PARAMETER(FMatrix44f, TranslatedWorldToClip)
		SHADER_PARAMETER(FVector3f, PreViewTranslation)
		SHADER_PARAMETER(uint32, FirstTriangleIndex)
		SHADER_PARAMETER(uint32, TriangleCount)
		// Face-normal fake-light shading strength applied in the triangle PS (DebugDrawTriangle.usf).
		// 0 = no lighting (flat unlit), 0.3 = default.
		SHADER_PARAMETER(float, FakeLightingAmplitude)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	BEGIN_SHADER_PARAMETER_STRUCT(FDebugDrawTextParameters,)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<FGpuTextGlyph>, TextGlyphBuffer)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, AtlasTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, AtlasSampler)
		SHADER_PARAMETER(FMatrix44f, TranslatedWorldToClip)
		SHADER_PARAMETER(FVector3f, PreViewTranslation)
		SHADER_PARAMETER(FVector2f, ViewportSizePx)
		SHADER_PARAMETER(FVector2f, AtlasPageSizePx)
		SHADER_PARAMETER(uint32, FirstGlyphIndex)
		SHADER_PARAMETER(uint32, GlyphCount)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	BEGIN_SHADER_PARAMETER_STRUCT(FCopySceneDepthParameters,)
		// SourcePixelScale + SourcePixelBias map our destination pixel (SV_Position.xy in dest space) to a texel coordinate in the SceneDepth buffer, accounting for dynamic resolution / TSR
		// where the scene was rasterized into a sub-rect of the SceneDepth buffer (e.g. 1622x691 inside a 2272x968 texture) while our copy target is at full output resolution.
		// Using integer Texture.Load avoids needing the SceneDepth buffer extent (which is only available via private renderer headers).
		SHADER_PARAMETER(FVector2f, SourcePixelScale)
		SHADER_PARAMETER(FVector2f, SourcePixelBias)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneTextureUniformParameters, SceneTextures)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	//------------------------------------------------------------------------------------------
	// Shaders

	class FDebugDrawLineVS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FDebugDrawLineVS);
		SHADER_USE_PARAMETER_STRUCT(FDebugDrawLineVS, FGlobalShader);
		using FParameters = FDebugDrawLineParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
		}
	};

	// Hairline (Thickness <= 0; 0 is the documented value, negatives route here rather than being dropped) vertex shader.
	// Emits the two projected (and, when an endpoint sits behind the near plane, clip-lerped) endpoints for PT_LineList
	// so the hardware line rasterizer produces a solid, connected
	// span - and, on any given platform, the same pixels ULineBatchComponent produces, since the legacy path rasterizes
	// thin debug lines through the same primitive type. Which pixels a diagonal covers is the platform rasterizer's
	// choice and differs across RHIs; the equality is pipeline-vs-legacy per platform, not bit-identity across platforms.
	// Shares FDebugDrawLineParameters and FDebugDrawLinePS with the thick-line path.
	class FDebugDrawHairlineVS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FDebugDrawHairlineVS);
		SHADER_USE_PARAMETER_STRUCT(FDebugDrawHairlineVS, FGlobalShader);
		using FParameters = FDebugDrawLineParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
		}
	};

	class FDebugDrawLinePS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FDebugDrawLinePS);
		SHADER_USE_PARAMETER_STRUCT(FDebugDrawLinePS, FGlobalShader);
		using FParameters = FDebugDrawLineParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
		}
	};

	class FDebugDrawPointVS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FDebugDrawPointVS);
		SHADER_USE_PARAMETER_STRUCT(FDebugDrawPointVS, FGlobalShader);
		using FParameters = FDebugDrawPointParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
		}
	};

	class FDebugDrawPointPS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FDebugDrawPointPS);
		SHADER_USE_PARAMETER_STRUCT(FDebugDrawPointPS, FGlobalShader);
		using FParameters = FDebugDrawPointParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
		}
	};

	class FDebugDrawTriangleVS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FDebugDrawTriangleVS);
		SHADER_USE_PARAMETER_STRUCT(FDebugDrawTriangleVS, FGlobalShader);
		using FParameters = FDebugDrawTriangleParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
		}
	};

	class FDebugDrawTrianglePS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FDebugDrawTrianglePS);
		SHADER_USE_PARAMETER_STRUCT(FDebugDrawTrianglePS, FGlobalShader);
		using FParameters = FDebugDrawTriangleParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
		}
	};

	class FDebugDrawTextVS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FDebugDrawTextVS);
		SHADER_USE_PARAMETER_STRUCT(FDebugDrawTextVS, FGlobalShader);
		using FParameters = FDebugDrawTextParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
		}
	};

	class FDebugDrawTextPS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FDebugDrawTextPS);
		SHADER_USE_PARAMETER_STRUCT(FDebugDrawTextPS, FGlobalShader);
		using FParameters = FDebugDrawTextParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
		}
	};

	class FCopySceneDepthPS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCopySceneDepthPS);
		SHADER_USE_PARAMETER_STRUCT(FCopySceneDepthPS, FGlobalShader);
		using FParameters = FCopySceneDepthParameters;

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
		}
	};

	IMPLEMENT_GLOBAL_SHADER(FDebugDrawLineVS,     "/Plugin/DebugDraw/Private/DebugDraw/DebugDrawLine.usf",           "MainVS", SF_Vertex);
	IMPLEMENT_GLOBAL_SHADER(FDebugDrawHairlineVS, "/Plugin/DebugDraw/Private/DebugDraw/DebugDrawLine.usf",           "MainHairlineVS", SF_Vertex);
	IMPLEMENT_GLOBAL_SHADER(FDebugDrawLinePS,     "/Plugin/DebugDraw/Private/DebugDraw/DebugDrawLine.usf",           "MainPS", SF_Pixel);
	IMPLEMENT_GLOBAL_SHADER(FDebugDrawPointVS,    "/Plugin/DebugDraw/Private/DebugDraw/DebugDrawPoint.usf",          "MainVS", SF_Vertex);
	IMPLEMENT_GLOBAL_SHADER(FDebugDrawPointPS,    "/Plugin/DebugDraw/Private/DebugDraw/DebugDrawPoint.usf",          "MainPS", SF_Pixel);
	IMPLEMENT_GLOBAL_SHADER(FDebugDrawTriangleVS, "/Plugin/DebugDraw/Private/DebugDraw/DebugDrawTriangle.usf",       "MainVS", SF_Vertex);
	IMPLEMENT_GLOBAL_SHADER(FDebugDrawTrianglePS, "/Plugin/DebugDraw/Private/DebugDraw/DebugDrawTriangle.usf",       "MainPS", SF_Pixel);
	IMPLEMENT_GLOBAL_SHADER(FDebugDrawTextVS,     "/Plugin/DebugDraw/Private/DebugDraw/DebugDrawText.usf",           "MainVS", SF_Vertex);
	IMPLEMENT_GLOBAL_SHADER(FDebugDrawTextPS,     "/Plugin/DebugDraw/Private/DebugDraw/DebugDrawText.usf",           "MainPS", SF_Pixel);
	IMPLEMENT_GLOBAL_SHADER(FCopySceneDepthPS,    "/Plugin/DebugDraw/Private/DebugDraw/DebugDrawCopySceneDepth.usf", "MainPS", SF_Pixel);

	//------------------------------------------------------------------------------------------
	// Helpers

	// All trace scopes / counters in this file use the DbgDraw_ keyword so the entire pipeline is easier to A/B.
	// Convention: DbgDraw_<Component>_<Operation>[_RT].
	// _RT suffix marks scopes exclusively on the render thread.
	static FRDGBufferRef UploadLineBuffer(FRDGBuilder& GraphBuilder, const TArrayView<const FGpuLine> Lines)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_ViewExtension_UploadLineBuffer_RT);
		const int32 Count = Lines.Num();
		const FRDGBufferRef Buffer = CreateStructuredBuffer(
			GraphBuilder,
			TEXT("DebugDraw.Lines"),
			sizeof(FGpuLine),
			Count,
			Lines.GetData(),
			Count * sizeof(FGpuLine));
		return Buffer;
	}

	static FRDGBufferRef UploadPointBuffer(FRDGBuilder& GraphBuilder, const TArrayView<const FGpuPoint> Points)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_ViewExtension_UploadPointBuffer_RT);
		const int32 Count = Points.Num();
		const FRDGBufferRef Buffer = CreateStructuredBuffer(
			GraphBuilder,
			TEXT("DebugDraw.Points"),
			sizeof(FGpuPoint),
			Count,
			Points.GetData(),
			Count * sizeof(FGpuPoint));
		return Buffer;
	}

	static FRDGBufferRef UploadTriangleBuffer(FRDGBuilder& GraphBuilder, const TArrayView<const FGpuTriangle> Triangles)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_ViewExtension_UploadTriangleBuffer_RT);
		const int32 Count = Triangles.Num();
		const FRDGBufferRef Buffer = CreateStructuredBuffer(
			GraphBuilder,
			TEXT("DebugDraw.Triangles"),
			sizeof(FGpuTriangle),
			Count,
			Triangles.GetData(),
			Count * sizeof(FGpuTriangle));
		return Buffer;
	}

	static bool IsViewAllowed(const FSceneView& InView)
	{
		const FSceneViewFamily* Family = InView.Family;
		if (!Family || !Family->RenderTarget)
		{
			return false;
		}
		if (InView.bIsSceneCapture || InView.bIsReflectionCapture || InView.bIsPlanarReflection)
		{
			return false;
		}
		return true;
	}

	// Family-level capture gate shared by both view-family hooks. Checks the per-view capture flags AND the family's SceneCaptureSource:
	// captures that rebuild views (e.g. Show Mesh Edges) drop the flags, leaving the source as the only discriminator.
	// Blocklist data-capture sources rather than allowlisting final color: nDisplay uses SCS_SceneColorHDR for real
	// display families (postprocess disabled or lightcard mode) that must keep debug draws.
	static bool IsFamilyAllowed(const FSceneViewFamily& Family)
	{
		for (const FSceneView* View : Family.Views)
		{
			if (View != nullptr && (View->bIsSceneCapture || View->bIsReflectionCapture || View->bIsPlanarReflection))
			{
				return false;
			}
		}
		switch (Family.SceneCaptureSource)
		{
		case SCS_SceneColorSceneDepth:
		case SCS_SceneDepth:
		case SCS_DeviceDepth:
		case SCS_Normal:
		case SCS_BaseColor:
		case SCS_PackedMRS:
			return false;
		default:
			return true;
		}
	}

	// Per-frame back-to-front sort of WD-Translucent primitives.
	// Without this, two overlapping translucents render in submission order and the second one paints over the first
	// - so a sphere submitted before a box always appears 'behind' the box even when geometrically in front of it.
	// WD-Opaque skips this (depth-write occludes) and AOT skips this (no depth at all).
	static int32 GSortTranslucent = 1;
	static FAutoConsoleVariableRef CVarSortTranslucent(
		CVarNames::SortTranslucent,
		GSortTranslucent,
		TEXT("Sort WorldDepth-Translucent triangles and lines back-to-front by camera distance before drawing.\n")
		TEXT("   1 = sort (default, correct alpha-blend order); lines and triangles are each sorted while their count stays within UE.DebugDraw.SortTranslucent.MaxPrimitives.\n")
		TEXT("   0 = preserve submission order (faster, but overlapping translucents will paint in submission order regardless of depth)."),
		ECVF_RenderThreadSafe);

	// The camera sort of lines and triangles is linear in the element count and runs on the render thread once per view family.
	// Without a ceiling a scene with hundreds of thousands of translucent primitives still spends milliseconds of every frame sorting them.
	// At that density nobody can read the blend order.
	static constexpr int32 DefaultSortTranslucentMaxPrimitives = 100000;
	static int32 GSortTranslucentMaxPrimitives = DefaultSortTranslucentMaxPrimitives;
	static FAutoConsoleVariableRef CVarSortTranslucentMaxPrimitives(
		CVarNames::SortTranslucentMaxPrimitives,
		GSortTranslucentMaxPrimitives,
		TEXT("Largest number of WorldDepth-Translucent lines, and separately of triangles, a view family sorts back-to-front when UE.DebugDraw.SortTranslucent is 1.\n")
		TEXT("Above it that primitive type draws in submission order for the family, as with UE.DebugDraw.SortTranslucent 0, and the log reports it once.\n")
		TEXT("   0 or less = no limit."),
		ECVF_RenderThreadSafe);

	// Triangle PS face-normal fake-lighting amplitude. The triangle shader computes:
	//   ShadingFactor = FakeLighting * Amplitude + (1 - Amplitude)
	// so Amplitude == 0 disables shading (ShadingFactor stays at 1.0 = unlit flat), Amplitude == 1 applies full Lambert-style attenuation.
	// Default 0.3 keeps the readability win of normal-driven shading on Solid* shapes.
	// Use TAutoConsoleVariable (not FAutoConsoleVariableRef) so the RT-side IssueTrianglePass path can call GetValueOnRenderThread()
	// and inherit the engine-managed game-thread -> render-thread publish, avoiding the race that a FAutoConsoleVariableRef binding would create.
	static TAutoConsoleVariable<float> CVarFakeLightingAmplitude(
		CVarNames::FakeLightingAmplitude,
		0.3f,
		TEXT("Strength of the face-normal fake-lighting term applied to solid (triangle) primitives by the DebugDraw shader pipeline.\n")
		TEXT("   0 = flat unlit.\n")
		TEXT("   0.3 = default (current readability bake).\n")
		TEXT("   1 = full Lambert-style attenuation [0..1] across the face normals.\n")
		TEXT("Affects Mesh / SolidPlane and Solid* (sphere, box, cylinder, capsule, cone) draw paths."),
		ECVF_Default);

	// Add the full-screen pass that copies SceneDepth into our local FrameDepthTexture_RT.
	// Caller is responsible for having allocated DepthTarget already.
	//
	// Pixel scale/bias derivation: the scene was rasterized into View.ViewRect (e.g. (0,0)-(1622, 691) under TSR or DRS) inside a SceneDepth texture.
	// Our depth target is at FSceneViewFamily output extent (e.g. 2265x964).
	// For each destination pixel SV_Position.xy in [0.5..Extent-0.5], the corresponding source texel is:
	//   source_pixel = ViewRect.Min + SV_Position.xy * (ViewRect.Size / DestExtent)
	// The shader uses Texture.Load with integer coords so we don't need the source-buffer extent.
	static void AddCopySceneDepthPass(
		FRDGBuilder& GraphBuilder,
		const FRDGTextureRef DepthTarget,
		const FSceneView& View,
		const ERHIFeatureLevel::Type FeatureLevel)
	{
		const FIntPoint Extent = DepthTarget->Desc.Extent;
		// FSceneView::UnscaledViewRect is the display rect (output resolution).
		// The actual render rect (post-DRS / post-TSR, e.g. 1622x691) lives on the renderer-private FViewInfo and is exposed publicly via FXRenderingUtils::GetRawViewRectUnsafe.
		const FIntRect ViewRect = FXRenderingUtils::GetRawViewRectUnsafe(View);

		FCopySceneDepthParameters* CopyParameters = GraphBuilder.AllocParameters<FCopySceneDepthParameters>();
		CopyParameters->SourcePixelScale = FVector2f(
			static_cast<float>(ViewRect.Width()) / static_cast<float>(Extent.X),
			static_cast<float>(ViewRect.Height()) / static_cast<float>(Extent.Y));
		CopyParameters->SourcePixelBias = FVector2f(
			static_cast<float>(ViewRect.Min.X),
			static_cast<float>(ViewRect.Min.Y));
		const TConstStridedView<FSceneView> ViewStrided = MakeConstStridedView<FSceneView>((int32)sizeof(FSceneView), &View, 1);
		CopyParameters->SceneTextures = FXRenderingUtils::GetOrCreateSceneTextureUniformBuffer(
			GraphBuilder, ViewStrided, FeatureLevel, ESceneTextureSetupMode::SceneDepth);
		CopyParameters->RenderTargets.DepthStencil = FDepthStencilBinding(
			DepthTarget,
			ERenderTargetLoadAction::EClear,
			ERenderTargetLoadAction::ENoAction,
			FExclusiveDepthStencil::DepthWrite_StencilNop);

		const FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(View.GetShaderPlatform());
		const TShaderMapRef<FCopySceneDepthPS> CopyPS(GlobalShaderMap);

		FPixelShaderUtils::AddFullscreenPass(
			GraphBuilder,
			GlobalShaderMap,
			RDG_EVENT_NAME("DebugDraw.CopySceneDepth(%dx%d view=%dx%d)",
				Extent.X, Extent.Y,
				ViewRect.Width(), ViewRect.Height()),
			CopyPS,
			CopyParameters,
			FIntRect(FIntPoint::ZeroValue, Extent),
			/* BlendState  */ nullptr,
			/* RasterizerState */ nullptr,
			/* DepthStencilState */ TStaticDepthStencilState<true, CF_Always>::GetRHI());
	}

	/**
	 * Sort record of the WD-Translucent back-to-front sort: a camera-distance key and the element's index in its tier array.
	 * The sort moves these 8 bytes per element instead of the 32-byte line or 48-byte triangle record.
	 */
	struct FDepthSortEntry
	{
		uint32 Key;
		int32 ElementIndex;
	};

	/** Key accessor passed to RadixSort32 for FDepthSortEntry. */
	struct FDepthSortEntryKey
	{
		FORCEINLINE uint32 operator()(const FDepthSortEntry& Entry) const
		{
			return Entry.Key;
		}
	};

	// Point of an element the camera distance is measured to.
	static FORCEINLINE FVector3f GetDepthSortCenter(const FGpuLine& Line)
	{
		return (Line.Start + Line.End) * 0.5f;
	}

	// Per-triangle granularity works fine for non-intersecting closed shapes (all triangles cluster at the shape's own depth range).
	// Intersecting translucents may show z-fighting at the intersection.
	static FORCEINLINE FVector3f GetDepthSortCenter(const FGpuTriangle& Triangle)
	{
		return (Triangle.V0 + Triangle.V1 + Triangle.V2) * (1.0f / 3.0f);
	}

	/**
	 * Appends one sort entry per element of Elements[FirstIndex, FirstIndex + Count).
	 * The keys are such that an ascending sort puts the element farthest from ViewOrigin first.
	 */
	template <typename ElementType>
	static void AppendDepthSortEntries(
		const TArray<ElementType>& Elements,
		const int32 FirstIndex,
		const int32 Count,
		const FVector3f& ViewOrigin,
		TArray<FDepthSortEntry, TMemStackAllocator<>>& OutEntries)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_ViewExtension_AppendDepthSortEntries_RT);
		const ElementType* const ElementData = Elements.GetData();
		const int32 FirstEntryIndex = OutEntries.AddUninitialized(Count);
		FDepthSortEntry* Entry = OutEntries.GetData() + FirstEntryIndex;
		for (int32 ElementIndex = FirstIndex; ElementIndex < FirstIndex + Count; ++ElementIndex, ++Entry)
		{
			const float DistanceSquared = FVector3f::DistSquared(GetDepthSortCenter(ElementData[ElementIndex]), ViewOrigin);
			// FRadixSortKeyFloat maps a float to a uint32 with the same ordering.
			// Its complement makes the ascending radix sort farthest-first.
			*Entry = FDepthSortEntry{ ~FRadixSortKeyFloat()(DistanceSquared), ElementIndex };
		}
	}

	/**
	 * Sorts Entries by key, uploads the elements they index in that order, and returns the buffer.
	 * Entries is consumed: the radix sort uses it as scratch.
	 * The sort is stable, so elements at the same distance keep the order of Entries.
	 */
	template <typename ElementType>
	static FRDGBufferRef UploadInDepthSortOrder(
		FRDGBuilder& GraphBuilder,
		const TCHAR* const BufferName,
		const TArray<ElementType>& Elements,
		TArray<FDepthSortEntry, TMemStackAllocator<>>& Entries)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_ViewExtension_UploadInDepthSortOrder_RT);
		const int32 Count = Entries.Num();
		TArray<FDepthSortEntry, TMemStackAllocator<>> SortedEntries;
		SortedEntries.SetNumUninitialized(Count);
		RadixSort32(SortedEntries.GetData(), Entries.GetData(), Count, FDepthSortEntryKey());

		const ElementType* const ElementData = Elements.GetData();
		const FDepthSortEntry* const SortedEntryData = SortedEntries.GetData();
		FRDGUploadData<ElementType> SortedElements(GraphBuilder, static_cast<uint32>(Count));
		for (int32 SortedIndex = 0; SortedIndex < Count; ++SortedIndex)
		{
			SortedElements[SortedIndex] = ElementData[SortedEntryData[SortedIndex].ElementIndex];
		}

		return CreateStructuredBuffer(GraphBuilder, BufferName, SortedElements);
	}

	// Index sort for text glyph records. Drops the per-swap cost from 64 B (full record) to 4 B (int32 index).
	// The caller then scatters records into the upload buffer in sorted order via a linear pass.
	template <typename Comparator>
	static void IndexSortGlyphs(
		TConstArrayView<FGpuTextGlyph> Glyphs,
		TArray<int32, TMemStackAllocator<>>& OutIndices,
		Comparator&& Predicate)
	{
		const int32 Count = Glyphs.Num();
		OutIndices.SetNumUninitialized(Count);
		for (int32 i = 0; i < Count; ++i)
		{
			OutIndices[i] = i;
		}
		Algo::Sort(OutIndices, MoveTemp(Predicate));
	}
}

using namespace UE::DebugDraw::Private;

static_assert(FDebugDrawViewExtension::NumTiers == static_cast<int32>(EPoolTier::Count),
	"FDebugDrawViewExtension::NumTiers must match EPoolTier::Count.");

//------------------------------------------------------------------------------------------
// FDebugDrawViewExtension

FDebugDrawViewExtension::FDebugDrawViewExtension(const FAutoRegister& AutoReg)
	: FSceneViewExtensionBase(AutoReg)
{
}

bool FDebugDrawViewExtension::IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const
{
	// A null Scene carries no feature level to test; PostRenderViewFamily_RenderThread re-checks, and a family with no Scene
	// reports GMaxRHIFeatureLevel rather than letting an unsupported level through.
	return Context.Scene == nullptr || AreShadersSupported(Context.Scene->GetFeatureLevel());
}

void FDebugDrawViewExtension::BeginRenderViewFamily(FSceneViewFamily& InViewFamily)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_ViewExtension_BeginRenderViewFamily);

	// Publish here rather than at FCoreDelegates::OnEndFrame so the handoff lands in the frame the shapes were submitted.
	// FSceneRenderProcessor::CreateSceneRenderers calls this on the game thread, and only afterwards does
	// FSceneRenderBuilder::Execute enqueue the scene render for this family. Both go through the plain
	// ENQUEUE_RENDER_COMMAND dispatcher onto the same named render-thread queue, so FIFO puts our handoff ahead of the
	// render and PostRenderViewFamily_RenderThread below sees this frame's data instead of the previous frame's.
	//
	// Only publish for a family we would actually draw into. Two reasons, and the first is a correctness requirement:
	//
	// 1. Scene-capture / reflection families do not respect the timing this publish point depends on. A capture triggered
	//    from gameplay renders from inside UWorld::Tick, so publishing on one would snapshot and Reset the pools while the
	//    tick is still running - stranding the rest of the frame's submissions until the next frame, and worse, running the
	//    CVar-driven pool resize with tick-spawned workers potentially still writing. The whole quiescence argument in
	//    PublishFrame assumes UWorld::Tick has returned, which only holds for the primary viewport family.
	// 2. Debug draws never render into these families - PostRenderViewFamily_RenderThread applies this same
	//    IsFamilyAllowed gate - so publishing on one does no work anyone consumes.
	//
	// A frame consisting only of capture families therefore publishes at the OnEndFrame fallback, which is correct.
	//
	// Beyond the predicate, InViewFamily is deliberately unused: the publish is process-global (the pools merge every
	// world's submissions) and is gated to once per frame, so it must not be keyed off any single family. Note also that
	// the FSceneRenderer and its FViewInfos do not exist yet at this point, so nothing here may capture a view pointer.
	if (!IsFamilyAllowed(InViewFamily))
	{
		return;
	}

	PublishFrameIfNeeded(EPublishSite::ViewFamily);
}

void FDebugDrawViewExtension::PostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_ViewExtension_PostRenderViewFamily_RT);

	for (int32 TierIdx = 0; TierIdx < NumTiers; ++TierIdx)
	{
		FrameLineBuffer_RT[TierIdx] = nullptr;
		FrameTriangleBuffer_RT[TierIdx] = nullptr;
		FramePointBuffer_RT[TierIdx] = nullptr;
		FrameTextGlyphBuffer_RT[TierIdx] = nullptr;
		FrameLineWindows_RT[TierIdx].Reset();
		FrameTriangleWindows_RT[TierIdx].Reset();
		FramePointWindows_RT[TierIdx].Reset();
		FrameTextRanges_RT[TierIdx].Reset();
	}
	FrameTargetTexture_RT = nullptr;
	FrameDepthTexture_RT = nullptr;
	FrameGraphBuilder_RT = nullptr;
	FrameAtlasPageTextures_RT.Reset();
	bAnyAtlasPageValid_RT = false;

	// Must bail after the reset above, not before: the Frame*_RT references belong to the previous builder and must not survive into this family.
	// Leaving FrameTargetTexture_RT null also returns PostRenderView_RenderThread through its own check, covering the line / triangle / text passes.
	const ERHIFeatureLevel::Type FeatureLevel = InViewFamily.GetFeatureLevel();
	if (!AreShadersSupported(FeatureLevel))
	{
		static bool bWarnedUnsupportedFeatureLevel = false;
		if (!bWarnedUnsupportedFeatureLevel)
		{
			bWarnedUnsupportedFeatureLevel = true;
			FString FeatureLevelName;
			GetFeatureLevelName(FeatureLevel, FeatureLevelName);
			UE_LOGF(LogDebugDraw, Log, "%hs: feature level %ls cannot run the DebugDraw shaders; shapes submitted to this view family are dropped.",
				__FUNCTION__, *FeatureLevelName);
		}
		return;
	}

	// Load-bearing for data-capture families: their rebuilt views carry no capture flags, so IsViewAllowed alone would let them draw. See IsFamilyAllowed.
	if (!IsFamilyAllowed(InViewFamily))
	{
		return;
	}

	const FFrameData_RT& FrameData = GetFrameData_RT();
	// FrameData persists across multiple PostRenderViewFamily calls within one frame so multi-window / multi-view-family rendering all sees the same data.
	// Transient RDG buffers do not survive across builders, so view-order-independent uploads are pooled (ConvertToExternalBuffer)
	// on the first family of each handoff generation and re-registered by every further family -
	// the full-snapshot copy runs once per generation instead of once per family.
	// WD-Translucent under the camera sort is the exception (see the tier loop).
	if (FrameData.Generation != CachedUploadGeneration_RT)
	{
		CachedUploadGeneration_RT = FrameData.Generation;
		for (int32 TierIdx = 0; TierIdx < NumTiers; ++TierIdx)
		{
			CachedLineBuffers_RT[TierIdx].SafeRelease();
			CachedTriangleBuffers_RT[TierIdx].SafeRelease();
			CachedPointBuffers_RT[TierIdx].SafeRelease();
			CachedTextGlyphBuffers_RT[TierIdx].SafeRelease();
			CachedTextRanges_RT[TierIdx].Reset();
		}
	}

	// A family draws the scene-agnostic run plus the run keyed to its own scene (see the scene-key contract in DebugDraw.h).
	// Pointer compare only: FamilyScene is never dereferenced here.
	const FSceneInterface* const FamilyScene = InViewFamily.Scene;
	auto SelectWindows = [FamilyScene](const FSceneRangeArray& Ranges, FDrawWindowArray& OutWindows) -> int32
	{
		int32 Total = 0;
		for (const FSceneRange& Range : Ranges)
		{
			if (Range.Key == nullptr || Range.Key == FamilyScene)
			{
				OutWindows.Add({ Range.Offset, Range.Count });
				Total += Range.Count;
			}
		}
		return Total;
	};

	FDrawWindowArray TextWindows[NumTiers];
	bool bAnyPrimitives = false;
	bool bAnyWorldDepth = false;
	bool bAnyTextGlyphs = false;
	for (int32 TierIdx = 0; TierIdx < NumTiers; ++TierIdx)
	{
		const bool bWorldDepthTier = TierIdx == static_cast<int32>(EPoolTier::WorldDepthOpaque) || TierIdx == static_cast<int32>(EPoolTier::WorldDepthTranslucent);
		int32 TierCount = 0;
		TierCount += SelectWindows(FrameData.Ranges.Lines[TierIdx], FrameLineWindows_RT[TierIdx]);
		TierCount += SelectWindows(FrameData.Ranges.Triangles[TierIdx], FrameTriangleWindows_RT[TierIdx]);
		TierCount += SelectWindows(FrameData.Ranges.Points[TierIdx], FramePointWindows_RT[TierIdx]);
		const int32 TierGlyphCount = SelectWindows(FrameData.Ranges.TextGlyphs[TierIdx], TextWindows[TierIdx]);
		if (TierGlyphCount > 0)
		{
			bAnyTextGlyphs = true;
		}
		if (TierCount + TierGlyphCount > 0)
		{
			bAnyPrimitives = true;
			bAnyWorldDepth |= bWorldDepthTier;
		}
	}

	// Publish this family's view into the per-frame view set consumed by the GT submission-side frustum / distance culls.
	// Single-writer (this method runs serially per family on the render thread); the publish unions the families of the
	// current and previous RT frames so multi-viewport sessions cull against every viewport's frustum.
	//
	// For stereo view families InViewFamily.Views[0] is the left eye, not the camera origin.
	// Today this is benign because a family with Views.Num() != 1 sets the published set's bypass flag (the culls treat everything as visible).
	// If a future consumer of the published origin starts treating it as the camera position in a stereo / split-screen context, expect a left-eye-biased anchor
	// and pick a different view source (e.g. ViewFamily.GetSceneViewExtensionContext.) at that point.
	{
		FMatrix44f ViewProjMatrix = FMatrix44f::Identity;
		FVector3f ViewOrigin = FVector3f::ZeroVector;
		if (InViewFamily.Views.Num() > 0 && InViewFamily.Views[0])
		{
			ViewProjMatrix = FMatrix44f(InViewFamily.Views[0]->ViewMatrices.GetWorldToClip());
			ViewOrigin = FVector3f(InViewFamily.Views[0]->ViewMatrices.GetViewOrigin());
		}
		PublishViewProj_RT(ViewProjMatrix, ViewOrigin, InViewFamily.Views.Num());
	}

	if (!bAnyPrimitives)
	{
		return;
	}

	FrameTargetTexture_RT = TryCreateViewFamilyTexture(GraphBuilder, InViewFamily);
	if (!FrameTargetTexture_RT)
	{
		return;
	}
	// Every pass below (shaders, PSOs, the scene-depth copy) is single-sample and cannot bind a multisampled target, so reject it here.
	// This guard is load-bearing, not merely defensive:
	// IsFamilyAllowed admits nDisplay display families (which can render into MSAA targets) without any per-view capture flag to catch them.
	if (FrameTargetTexture_RT->Desc.NumSamples > 1)
	{
		FrameTargetTexture_RT = nullptr;
		return;
	}
	FrameGraphBuilder_RT = &GraphBuilder;

	// Sort key for WD-Translucent uses the primary view's origin.
	// Multi-view families (split-screen, editor viewport with asset preview) with vastly different camera positions will see slightly out-of-order overlaps
	// for non-primary views; acceptable trade-off for a debug pipeline.
	// AOT and WD-Op preserve submission order.
	// Emit a one-shot warning so users seeing wrong alpha-blend ordering know what they're looking at.
	FVector PrimaryViewOrigin = FVector::ZeroVector;
	if (InViewFamily.Views.Num() > 0 && InViewFamily.Views[0])
	{
		PrimaryViewOrigin = InViewFamily.Views[0]->ViewMatrices.GetViewOrigin();
	}
	const bool bSortTranslucent = (GSortTranslucent != 0);
	if (bSortTranslucent && InViewFamily.Views.Num() > 1)
	{
		static bool bWarnedMultiView = false;
		if (!bWarnedMultiView)
		{
			bWarnedMultiView = true;
			UE_LOGF(LogDebugDraw, Warning, "%hs: multi-view family detected (%d views); WD-Translucent shapes are sorted against the primary view's origin only."
				" Non-primary views may see out-of-order overlaps. Set UE.DebugDraw.SortTranslucent 0 to disable sorting.",
				__FUNCTION__, InViewFamily.Views.Num());
		}
	}

	// Per-family RT state (FrameLineBuffer_RT, FrameTriangleBuffer_RT, FrameLineWindows_RT, FrameTriangleWindows_RT, FrameTargetTexture_RT, FrameDepthTexture_RT)
	// is overwritten on every PostRenderViewFamily_RenderThread call.
	// RDG buffer lifetime is fine because the per-pass parameter blocks (see further down) capture the FRDGBuffer pointers up front; the lambdas do not read these members.
	// The hazard is interleaved RDG builders: if the renderer kicks two view families through different builders concurrently and our PostRenderView_RenderThread fires
	// for the first while PostRenderViewFamily_RenderThread is still mutating these for the second, View A would draw with Family B's state.
	// In practice the renderer issues family setup -> per-view passes -> next family in order on the render thread, so this does not happen today.
	// FrameGraphBuilder_RT enforces it: PostRenderView ensures and skips the draw when its builder is not the one that populated this state.

	// Sort scratch lives on FMemStack: two 8-byte entries per sorted element, dropped by the FMemMark on scope exit.
	// FMemStack is render-thread-safe.
	FMemMark MemMark(FMemStack::Get());

	// Number of elements the family draws from one tier array.
	auto CountWindowElements = [](const FDrawWindowArray& Windows) -> int32
	{
		int32 Total = 0;
		for (const FDrawWindow& Window : Windows)
		{
			Total += Window.Count;
		}
		return Total;
	};

	// Sort budget, see UE.DebugDraw.SortTranslucent.MaxPrimitives.
	// Lines and triangles are budgeted separately because they are sorted separately.
	// Every WD-Translucent line draws before every WD-Translucent triangle.
	// A type over its budget takes the unsorted path below, which draws it from the pooled upload shared by the families that do not sort it.
	const int32 TranslucentTierIdx = static_cast<int32>(EPoolTier::WorldDepthTranslucent);
	const int32 SortMaxPrimitives = GSortTranslucentMaxPrimitives;
	const int32 TranslucentLineCount = CountWindowElements(FrameLineWindows_RT[TranslucentTierIdx]);
	const int32 TranslucentTriangleCount = CountWindowElements(FrameTriangleWindows_RT[TranslucentTierIdx]);
	const bool bSortTranslucentLines = bSortTranslucent && (SortMaxPrimitives <= 0 || TranslucentLineCount <= SortMaxPrimitives);
	const bool bSortTranslucentTriangles = bSortTranslucent && (SortMaxPrimitives <= 0 || TranslucentTriangleCount <= SortMaxPrimitives);
	if (bSortTranslucent && !(bSortTranslucentLines && bSortTranslucentTriangles))
	{
		static bool bReportedSortBudget = false;
		if (!bReportedSortBudget)
		{
			bReportedSortBudget = true;
			UE_LOGF(LogDebugDraw, Display, "%hs: the view family draws %d WD-Translucent lines and %d WD-Translucent triangles; a type above %ls (%d) is not sorted"
				" back-to-front and blends in submission order. Raise the limit, or set it to 0 for no limit, to sort it again.",
				__FUNCTION__, TranslucentLineCount, TranslucentTriangleCount, UE::DebugDraw::CVarNames::SortTranslucentMaxPrimitives, SortMaxPrimitives);
		}
	}

	for (int32 TierIdx = 0; TierIdx < NumTiers; ++TierIdx)
	{
		// The camera sort makes WD-Translucent content per-family; everything else is identical across families and shares one pooled upload per generation.
		// A per-family upload holds only this family's windows, so it is drawn as one window from index 0; the shared upload holds every scene's
		// runs and is drawn through the windows selected above.
		const bool bTranslucentTier = TierIdx == TranslucentTierIdx;
		const bool bSortLines = bTranslucentTier && bSortTranslucentLines;
		const bool bSortTriangles = bTranslucentTier && bSortTranslucentTriangles;

		const TArray<FGpuLine>& Lines = FrameData.Lines[TierIdx];
		if (FrameLineWindows_RT[TierIdx].Num() > 0)
		{
			if (bSortLines)
			{
				TArray<FDepthSortEntry, TMemStackAllocator<>> SortEntries;
				SortEntries.Reserve(TranslucentLineCount);
				for (const FDrawWindow& Window : FrameLineWindows_RT[TierIdx])
				{
					AppendDepthSortEntries(Lines, Window.FirstIndex, Window.Count, FVector3f(PrimaryViewOrigin), SortEntries);
				}
				FrameLineBuffer_RT[TierIdx] = UploadInDepthSortOrder(GraphBuilder, TEXT("DebugDraw.Lines"), Lines, SortEntries);
				FrameLineWindows_RT[TierIdx].Reset();
				FrameLineWindows_RT[TierIdx].Add({ 0, TranslucentLineCount });
			}
			else if (CachedLineBuffers_RT[TierIdx].IsValid())
			{
				FrameLineBuffer_RT[TierIdx] = GraphBuilder.RegisterExternalBuffer(CachedLineBuffers_RT[TierIdx]);
			}
			else
			{
				FrameLineBuffer_RT[TierIdx] = UploadLineBuffer(GraphBuilder, Lines);
				CachedLineBuffers_RT[TierIdx] = GraphBuilder.ConvertToExternalBuffer(FrameLineBuffer_RT[TierIdx]);
			}
		}

		const TArray<FGpuTriangle>& Triangles = FrameData.Triangles[TierIdx];
		if (FrameTriangleWindows_RT[TierIdx].Num() > 0)
		{
			if (bSortTriangles)
			{
				TArray<FDepthSortEntry, TMemStackAllocator<>> SortEntries;
				SortEntries.Reserve(TranslucentTriangleCount);
				for (const FDrawWindow& Window : FrameTriangleWindows_RT[TierIdx])
				{
					AppendDepthSortEntries(Triangles, Window.FirstIndex, Window.Count, FVector3f(PrimaryViewOrigin), SortEntries);
				}
				FrameTriangleBuffer_RT[TierIdx] = UploadInDepthSortOrder(GraphBuilder, TEXT("DebugDraw.Triangles"), Triangles, SortEntries);
				FrameTriangleWindows_RT[TierIdx].Reset();
				FrameTriangleWindows_RT[TierIdx].Add({ 0, TranslucentTriangleCount });
			}
			else if (CachedTriangleBuffers_RT[TierIdx].IsValid())
			{
				FrameTriangleBuffer_RT[TierIdx] = GraphBuilder.RegisterExternalBuffer(CachedTriangleBuffers_RT[TierIdx]);
			}
			else
			{
				FrameTriangleBuffer_RT[TierIdx] = UploadTriangleBuffer(GraphBuilder, Triangles);
				CachedTriangleBuffers_RT[TierIdx] = GraphBuilder.ConvertToExternalBuffer(FrameTriangleBuffer_RT[TierIdx]);
			}
		}

		// Points are uploaded once per handoff generation and shared across families, like AOT / WD-Op lines.
		// Note this means WD-Translucent point sprites are NOT camera-sorted the way WD-Translucent lines and triangles are:
		// overlapping translucent points composite in submission order regardless of depth. Deliberate - it keeps points on
		// the shared upload path, and it matches the legacy batcher, which never sorted points either. Revisit if translucent
		// point overlap becomes a real readability problem.
		const TArray<FGpuPoint>& Points = FrameData.Points[TierIdx];
		if (FramePointWindows_RT[TierIdx].Num() > 0)
		{
			if (CachedPointBuffers_RT[TierIdx].IsValid())
			{
				FramePointBuffer_RT[TierIdx] = GraphBuilder.RegisterExternalBuffer(CachedPointBuffers_RT[TierIdx]);
			}
			else
			{
				FramePointBuffer_RT[TierIdx] = UploadPointBuffer(GraphBuilder, Points);
				CachedPointBuffers_RT[TierIdx] = GraphBuilder.ConvertToExternalBuffer(FramePointBuffer_RT[TierIdx]);
			}
		}

		// Text glyphs.
		// WD-Tr above the threshold sorts this family's glyphs (DistSq desc, AtlasPage asc) for correct alpha blend +
		// page-bind clustering; everything else sorts the whole tier by (scene run, AtlasPage) so each page range stays
		// inside one scene's run and the text pass can skip the ranges keyed to other scenes.
		// Index sort: 4 B per swap instead of 64 B.
		// The page sort is deterministic on the data, so its result (buffer + page ranges) is shared across families
		// like the line / triangle uploads.
		const TArray<FGpuTextGlyph>& Glyphs = FrameData.TextGlyphs[TierIdx];
		if (TextWindows[TierIdx].Num() > 0)
		{
			const int32 WdTrThreshold = GetTextWdTrSortThreshold();
			int32 FamilyGlyphCount = 0;
			for (const FDrawWindow& Window : TextWindows[TierIdx])
			{
				FamilyGlyphCount += Window.Count;
			}
			const bool bWdTrSort = bSortTranslucent
				&& TierIdx == static_cast<int32>(EPoolTier::WorldDepthTranslucent)
				&& FamilyGlyphCount >= WdTrThreshold;

			if (!bWdTrSort && CachedTextGlyphBuffers_RT[TierIdx].IsValid())
			{
				FrameTextGlyphBuffer_RT[TierIdx] = GraphBuilder.RegisterExternalBuffer(CachedTextGlyphBuffers_RT[TierIdx]);
				FrameTextRanges_RT[TierIdx] = CachedTextRanges_RT[TierIdx];
				continue;
			}

			// Scene run of every glyph, for the shared sort's primary key and the per-range scene tag.
			const FSceneRangeArray& SceneRuns = FrameData.Ranges.TextGlyphs[TierIdx];
			TArray<int32, TMemStackAllocator<>> RunOfGlyph;
			RunOfGlyph.SetNumUninitialized(Glyphs.Num());
			for (int32 RunIndex = 0; RunIndex < SceneRuns.Num(); ++RunIndex)
			{
				const FSceneRange& Run = SceneRuns[RunIndex];
				for (int32 i = Run.Offset; i < Run.Offset + Run.Count; ++i)
				{
					RunOfGlyph[i] = RunIndex;
				}
			}

			TArray<int32, TMemStackAllocator<>> SortedIndices;
			if (bWdTrSort)
			{
				// Family-local: only the glyphs of this family's windows take part.
				SortedIndices.Reserve(FamilyGlyphCount);
				for (const FDrawWindow& Window : TextWindows[TierIdx])
				{
					for (int32 i = Window.FirstIndex; i < Window.FirstIndex + Window.Count; ++i)
					{
						SortedIndices.Add(i);
					}
				}

				const FVector3f PrimaryViewOriginF(PrimaryViewOrigin);

				// Pre-cache DistSq so the comparator does an O(1) float load instead of recomputing per swap.
				TArray<float, TMemStackAllocator<>> DistSqCache;
				DistSqCache.SetNumUninitialized(Glyphs.Num());
				for (const int32 i : SortedIndices)
				{
					DistSqCache[i] = FVector3f::DistSquared(Glyphs[i].AnchorWorld, PrimaryViewOriginF);
				}

				Algo::Sort(SortedIndices,
					[&Glyphs, &DistSqCache](int32 IndexA, int32 IndexB)
					{
						const float DistSqA = DistSqCache[IndexA];
						const float DistSqB = DistSqCache[IndexB];
						if (DistSqA != DistSqB)
						{
							return DistSqA > DistSqB; // farther first
						}
						const uint8 PageA = Glyphs[IndexA].AtlasPage;
						const uint8 PageB = Glyphs[IndexB].AtlasPage;
						if (PageA != PageB)
						{
							return PageA < PageB; // tie-break: cluster page binds
						}
						return IndexA < IndexB; // deterministic final tie-break
					});
			}
			else
			{
				IndexSortGlyphs(Glyphs, SortedIndices,
					[&Glyphs, &RunOfGlyph](int32 IndexA, int32 IndexB)
					{
						const int32 RunA = RunOfGlyph[IndexA];
						const int32 RunB = RunOfGlyph[IndexB];
						if (RunA != RunB)
						{
							return RunA < RunB; // keep each scene's run contiguous
						}
						const uint8 PageA = Glyphs[IndexA].AtlasPage;
						const uint8 PageB = Glyphs[IndexB].AtlasPage;
						if (PageA != PageB)
						{
							return PageA < PageB; // tie-break: cluster page binds
						}
						return IndexA < IndexB; // deterministic final tie-break
					});
			}

			// Scatter records into the upload buffer in sorted order.
			TArray<FGpuTextGlyph, TMemStackAllocator<>> SortedGlyphs;
			SortedGlyphs.SetNumUninitialized(SortedIndices.Num());
			for (int32 i = 0; i < SortedIndices.Num(); ++i)
			{
				SortedGlyphs[i] = Glyphs[SortedIndices[i]];
			}

			FrameTextGlyphBuffer_RT[TierIdx] = CreateStructuredBuffer(
				GraphBuilder,
				TEXT("DebugDraw.TextGlyphs"),
				sizeof(FGpuTextGlyph),
				SortedGlyphs.Num(),
				SortedGlyphs.GetData(),
				SortedGlyphs.Num() * sizeof(FGpuTextGlyph));

			// Build contiguous ranges, one DrawPrimitive each binding that page's atlas.
			// The shared sort also breaks ranges at scene-run boundaries and tags them with the run's scene; the
			// family-local sort is pre-filtered, so its ranges carry nullptr (drawn unconditionally).
			auto RangeSceneOf = [bWdTrSort, &SceneRuns, &RunOfGlyph](const int32 GlyphIndex) -> const FSceneInterface*
			{
				return bWdTrSort ? nullptr : SceneRuns[RunOfGlyph[GlyphIndex]].Key;
			};
			uint8 CurrentPage = Glyphs[SortedIndices[0]].AtlasPage;
			const FSceneInterface* CurrentScene = RangeSceneOf(SortedIndices[0]);
			int32 RangeBase = 0;
			int32 RangeCount = 0;
			for (int32 i = 0; i < SortedIndices.Num(); ++i)
			{
				const uint8 Page = Glyphs[SortedIndices[i]].AtlasPage;
				const FSceneInterface* RangeScene = RangeSceneOf(SortedIndices[i]);
				if (Page != CurrentPage || RangeScene != CurrentScene)
				{
					FrameTextRanges_RT[TierIdx].Add({ RangeBase, RangeCount, CurrentPage, CurrentScene });
					CurrentPage = Page;
					CurrentScene = RangeScene;
					RangeBase = i;
					RangeCount = 0;
				}
				++RangeCount;
			}
			if (RangeCount > 0)
			{
				FrameTextRanges_RT[TierIdx].Add({ RangeBase, RangeCount, CurrentPage, CurrentScene });
			}

			if (!bWdTrSort)
			{
				CachedTextGlyphBuffers_RT[TierIdx] = GraphBuilder.ConvertToExternalBuffer(FrameTextGlyphBuffer_RT[TierIdx]);
				CachedTextRanges_RT[TierIdx] = FrameTextRanges_RT[TierIdx];
			}
		}
	}

	// Copy the bake-time FTextureRHIRef set into the per-frame raw-pointer array consumed by the per-range draws.
	// The RHI textures were uploaded by FontCache->UpdateCache() during the bake and are pinned by the module's
	// GPinnedAtlasPages strong refs for its lifetime, so the raw pointers stay valid even if Slate destroys its
	// FSlateShaderResource wrappers afterward.
	if (bAnyTextGlyphs)
	{
		const int32 NumPages = FrameData.TextAtlasPageTextures.Num();
		FrameAtlasPageTextures_RT.SetNum(NumPages);
		for (int32 i = 0; i < NumPages; ++i)
		{
			// Strong copy: keep the texture alive for the entire RT pass even if the next handoff reassigns
			// FrameData.TextAtlasPageTextures or ShutdownModule drops the module-side bake pins.
			FrameAtlasPageTextures_RT[i] = FrameData.TextAtlasPageTextures[i];
		}
		// Sentinel: any non-null page is enough to enable the text pass; per-range PerPageSizePx is computed at draw time.
		for (const FTextureRHIRef& PageTex : FrameAtlasPageTextures_RT)
		{
			if (PageTex.IsValid())
			{
				bAnyAtlasPageValid_RT = true;
				break;
			}
		}
	}

	// WorldDepth tier needs a depth attachment for hardware depth test + write so debug primitives occlude each other correctly.
	// Allocate a depth texture matching the color RT extent and seed it from scene depth via a fullscreen copy.
	// PostRenderView_RenderThread then binds this for the WD passes only.
	if (bAnyWorldDepth)
	{
		const FRDGTextureDesc ColorDesc = FrameTargetTexture_RT->Desc;
		const FRDGTextureDesc DepthDesc = FRDGTextureDesc::Create2D(
			ColorDesc.Extent,
			PF_DepthStencil,
			FClearValueBinding::DepthFar,
			TexCreate_DepthStencilTargetable | TexCreate_ShaderResource);
		FrameDepthTexture_RT = GraphBuilder.CreateTexture(DepthDesc, TEXT("DebugDraw.SceneDepthCopy"));

		// Per-view scene textures rather than the global GetSceneTextureExtracts().
		// The global is overwritten by whatever scene rendering happened LAST in this frame;
		// in a session with scene captures, reflection captures, thumbnail renders, or any secondary view family,
		// the global ends up holding depth from the wrong camera and our debug shapes get tested against a depth buffer from a different origin
		// (the user-visible "shapes occluded by phantom geometry" symptom).
		// UE::FXRenderingUtils::GetOrCreateSceneTextureUniformBuffer ties the depth to THIS view family's view,
		// so the depth attachment seeds correctly regardless of other render activity in the frame.
		const FSceneView* PrimaryView = InViewFamily.Views.Num() > 0 ? InViewFamily.Views[0] : nullptr;
		if (PrimaryView)
		{
			AddCopySceneDepthPass(GraphBuilder, FrameDepthTexture_RT, *PrimaryView, FeatureLevel);
		}
	}
}

void FDebugDrawViewExtension::PostRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_ViewExtension_PostRenderView_RT);

	const bool bViewAllowed = IsViewAllowed(InView);
	if (!FrameTargetTexture_RT || !bViewAllowed)
	{
		return;
	}

	// The Frame*_RT RDG references are only valid inside the builder that created them; drawing with a mismatched builder would reference another family's transient resources.
	// Skipping the draw loses one frame of debug visuals for this view, which beats RDG validation failures or reading a concurrently-mutated family state.
	if (!ensureMsgf(FrameGraphBuilder_RT == &GraphBuilder,
		TEXT("FDebugDrawViewExtension::PostRenderView_RenderThread: view handed a different FRDGBuilder than the one PostRenderViewFamily populated the frame state from.")
		TEXT(" The renderer is interleaving view-family builds; per-family state must move onto the builder (or a per-family map).")))
	{
		return;
	}

	bool bAnyPrimitives = false;
	for (int32 TierIdx = 0; TierIdx < NumTiers; ++TierIdx)
	{
		if (FrameLineWindows_RT[TierIdx].Num() > 0 || FrameTriangleWindows_RT[TierIdx].Num() > 0 || FramePointWindows_RT[TierIdx].Num() > 0 || FrameTextRanges_RT[TierIdx].Num() > 0)
		{
			bAnyPrimitives = true;
			break;
		}
	}
	if (!bAnyPrimitives)
	{
		return;
	}

	// The shared text upload carries every scene's glyphs; only the scene-agnostic ranges and this family's own are drawn.
	// Pointer compare only.
	const FSceneInterface* const FamilyScene = InView.Family->Scene;

	FGlobalShaderMap* GlobalShaderMap = GetGlobalShaderMap(InView.GetShaderPlatform());
	// Strip the TAA jitter before projecting.
	// We render after temporal accumulation, so the final framebuffer is jitter-resolved;
	// using the jittered matrix would shift every line by sub-pixel amounts each frame and surface as visible jitter.
	FViewMatrices UnjitteredMatrices = InView.ViewMatrices;
	UnjitteredMatrices.HackRemoveTemporalAAProjectionJitter();
	// Use TranslatedWorldToClip + PreViewTranslation rather than absolute WorldToClip.
	// Per-vertex the shader subtracts PreViewTranslation (= -ViewOrigin) from each world position before projecting.
	// The catastrophic cancellation in single-precision float keeps the projected-z precision tied to the camera-relative offset rather than the absolute world coordinate
	// - which is what scene rendering does and what lets ground-flush debug shapes pass the depth test against scene depth without ULP-scale clipping on maps where the camera is far from world origin.
	// Matches FViewMatrices::GetTranslatedWorldToClip / GetPreViewTranslation (SceneView.h:401, 552).
	const FMatrix44f TranslatedWorldToClip(UnjitteredMatrices.GetTranslatedWorldToClip());
	const FVector3f PreViewTranslation(UnjitteredMatrices.GetPreViewTranslation());
	// UnscaledViewRect is in final/display pixel space, matching the post-upscale view family texture we bound as the render target.
	const FIntRect ViewRect = InView.UnscaledViewRect;
	const FVector2f ViewportSizePx(static_cast<float>(ViewRect.Width()), static_cast<float>(ViewRect.Height()));

	// Billboard axes for the point pass: normalized world-space directions of clip-space +X / +Y.
	// Derived with the same technique FBatchedElements uses (BatchedElements.cpp:932-933) but from the TRANSLATED matrix's
	// inverse, because the shader applies the offsets in translated space and projects with TranslatedWorldToClip - the
	// axes must come from the space the offsets live in. For the X/Y axes the two derivations agree anyway (the spaces
	// differ by a pure translation and directions are translation-invariant), which is why the sprites match legacy;
	// keep matrix and offset space paired if this is ever refactored.
	const FMatrix ClipToTranslatedWorld = UnjitteredMatrices.GetTranslatedWorldToClip().Inverse();
	// FMatrix::TransformVector yields an FVector4; narrow through FVector exactly as the legacy derivation does.
	const FVector CameraXWorld = FVector(ClipToTranslatedWorld.TransformVector(FVector(1, 0, 0))).GetSafeNormal();
	const FVector CameraYWorld = FVector(ClipToTranslatedWorld.TransformVector(FVector(0, 1, 0))).GetSafeNormal();
	const FVector3f PointCameraX(CameraXWorld);
	const FVector3f PointCameraY(CameraYWorld);

	// Render order: WD-Opaque (test+write) -> WD-Translucent (test only) -> AOT (no depth).
	// Within WD-Opaque and AOT: triangles before lines, so line outlines overlay their fills.
	// Within WD-Translucent: lines BEFORE triangles, so user-submitted translucent wires get dimmed by the fill blending over them (matches the visual of an opaque wire behind a translucent foreground fill).
	// Points then text last on every tier: a point marks a position and should not be buried by the geometry around it, and labels overlay everything they annotate.
	// See the detailed comment block above the IssueTrianglePass / IssueLinePass calls for the full rationale.
	struct FTierRenderState
	{
		bool bAttachDepth; // bind FrameDepthTexture_RT as depth-stencil attachment
		bool bDepthTest; // CF_GreaterEqual (reverse-Z) when true, else CF_Always
		bool bDepthWrite; // depth-write enabled (only for fully-opaque WD primitives)
		bool bCullBackface; // triangle pass: cull back faces (CM_CW). Lines ignore this.
		const TCHAR* DebugTag;
	};

	// Back-face culling for both WorldDepth tiers.
	//
	// WD-Translucent: without culling, every pixel inside the silhouette receives an alpha blend from BOTH the front face AND the back face,
	// which compounds to ~75% saturation at alpha=0.5 instead of the expected 50%.
	//
	// WD-Opaque: the back-face fragment is naturally rejected by the depth test from outside the shape (back is farther = fails CF_GreaterEqual reverse-Z),
	//  but the fragment shader still runs before the depth test, wasting shader work that scales with shape coverage.
	// CM_CW elides the back-face fragment shader entirely, saving GPU on dense scenes (hundreds of solid capsules / spheres).
	// It also makes closed Solid* shapes invisible from inside (camera between front and back faces) instead of showing the inward-facing interior, which is what users expect from "I'm inside a debug box".
	// All Solid* helpers wind CCW outward by construction; user Triangle() / Mesh() callers with arbitrary winding should use MeshDoubleSided to opt in to both windings.
	//
	// AOT has no depth and CF_Always, so submission order alone determines visibility. CM_None keeps standalone "always visible" debug triangles visible from any angle regardless of submitted winding.
	auto GetTierState = [this](int32 TierIdx) -> FTierRenderState
	{
		switch (static_cast<EPoolTier>(TierIdx))
		{
		case EPoolTier::WorldDepthOpaque:
			return { /*bAttachDepth*/ FrameDepthTexture_RT != nullptr, /*bDepthTest*/ true, /*bDepthWrite*/ true, /*bCullBackface*/ true, TEXT("WD-Op") };
		case EPoolTier::WorldDepthTranslucent:
			return { /*bAttachDepth*/ FrameDepthTexture_RT != nullptr, /*bDepthTest*/ true, /*bDepthWrite*/ false, /*bCullBackface*/ true, TEXT("WD-Tr") };
		case EPoolTier::AlwaysOnTop:
		default:
			return { /*bAttachDepth*/ false, /*bDepthTest*/ false, /*bDepthWrite*/ false, /*bCullBackface*/ false, TEXT("AOT") };
		}
	};

	auto IssueTrianglePass = [this, &GraphBuilder, &TranslatedWorldToClip, &PreViewTranslation, &ViewRect, &GetTierState, GlobalShaderMap]
		(const int32 TierIdx, const FDrawWindow& Window)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_ViewExtension_IssueTrianglePass_RT);
		const int32 TriangleCount = Window.Count;
		if (TriangleCount <= 0 || FrameTriangleBuffer_RT[TierIdx] == nullptr)
		{
			return;
		}
		const FTierRenderState State = GetTierState(TierIdx);

		FDebugDrawTriangleParameters* Parameters = GraphBuilder.AllocParameters<FDebugDrawTriangleParameters>();
		Parameters->TriangleDataBuffer = GraphBuilder.CreateSRV(FrameTriangleBuffer_RT[TierIdx]);
		Parameters->TranslatedWorldToClip = TranslatedWorldToClip;
		Parameters->PreViewTranslation = PreViewTranslation;
		Parameters->FirstTriangleIndex = static_cast<uint32>(Window.FirstIndex);
		Parameters->TriangleCount = TriangleCount;
		Parameters->FakeLightingAmplitude = FMath::Clamp(CVarFakeLightingAmplitude.GetValueOnRenderThread(), 0.0f, 1.0f);
		Parameters->RenderTargets[0] = FRenderTargetBinding(FrameTargetTexture_RT, ERenderTargetLoadAction::ELoad);
		if (State.bAttachDepth)
		{
			Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(
				FrameDepthTexture_RT,
				ERenderTargetLoadAction::ELoad,
				ERenderTargetLoadAction::ENoAction,
				State.bDepthWrite ? FExclusiveDepthStencil::DepthWrite_StencilNop : FExclusiveDepthStencil::DepthRead_StencilNop);
		}

		TShaderMapRef<FDebugDrawTriangleVS> VertexShader(GlobalShaderMap);
		TShaderMapRef<FDebugDrawTrianglePS> PixelShader(GlobalShaderMap);

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("DebugDraw.Triangles[%s](%d @%d)", State.DebugTag, TriangleCount, Window.FirstIndex),
			Parameters,
			ERDGPassFlags::Raster,
			[Parameters, VertexShader, PixelShader, TriangleCount, ViewRect, State](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FGraphicsPipelineStateInitializer GraphicsPSOInit;
				RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
				GraphicsPSOInit.BlendState = TStaticBlendState<CW_RGB, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha>::GetRHI();
				GraphicsPSOInit.RasterizerState = State.bCullBackface
					? TStaticRasterizerState<FM_Solid, CM_CW>::GetRHI()
					: TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
				// 4 combinations: {test or always} x {write or no-write}.
				if (State.bDepthTest && State.bDepthWrite)
				{
					GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<true,  CF_GreaterEqual>::GetRHI();
				}
				else if (State.bDepthTest)
				{
					GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_GreaterEqual>::GetRHI();
				}
				else
				{
					GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
				}
				GraphicsPSOInit.PrimitiveType = PT_TriangleList;
				GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
				GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
				GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

				SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);
				SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), *Parameters);
				SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *Parameters);

				RHICmdList.SetViewport(static_cast<float>(ViewRect.Min.X), static_cast<float>(ViewRect.Min.Y), 0.0f, static_cast<float>(ViewRect.Max.X), static_cast<float>(ViewRect.Max.Y), 1.0f);
				RHICmdList.DrawPrimitive(0, 1, TriangleCount);
			});
	};

	auto IssueLinePass = [this, &GraphBuilder, &TranslatedWorldToClip, &PreViewTranslation, &ViewportSizePx, &ViewRect, &GetTierState, &InView, GlobalShaderMap](const int32 TierIdx, const FDrawWindow& Window)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_ViewExtension_IssueLinePass_RT);
		const int32 LineCount = Window.Count;
		if (LineCount <= 0 || FrameLineBuffer_RT[TierIdx] == nullptr)
		{
			return;
		}
		FTierRenderState State = GetTierState(TierIdx);
		// WD-Op lines write depth (per the FTierRenderState default).
		// Required so that opaque wires spatially in front of a translucent fill correctly occlude the fill at the wire pixel
		// - without this, the WD-Tr fill's depth test would always pass against scene depth
		// and the fill would alpha-blend over the wire regardless of spatial order (the user's "opaque wire dimmed by translucent in front" complaint).
		//
		// Trade-off: at internal edges of a translucent SolidBox, the auto-emitted opaque outline writes line.z at the box silhouette.
		// The line quad has constant z across its perpendicular extent, but the underlying triangle face's z varies with surface slope.
		// On the perpendicular side where the surface tilts away from the camera, surface.z < line.z and the WD-Tr fill fails its depth test against the line
		// - the outline reads as a thin asymmetric vibrant rim on one side.
		// For thickness=1 lines this is sub-pixel and effectively invisible; thicker outlines may show it.
		//
		// WD-Tr lines keep bDepthWrite=false (set by GetTierState) so translucent wires don't occlude translucent fills behind them
		// - preserves see-through semantics for alpha-blended wireframes.
		// AOT lines also stay bDepthWrite=false since AOT doesn't bind a depth attachment.

		FDebugDrawLineParameters* Parameters = GraphBuilder.AllocParameters<FDebugDrawLineParameters>();
		Parameters->LineDataBuffer = GraphBuilder.CreateSRV(FrameLineBuffer_RT[TierIdx]);
		Parameters->TranslatedWorldToClip = TranslatedWorldToClip;
		Parameters->PreViewTranslation = PreViewTranslation;
		Parameters->ViewportSizePx = ViewportSizePx;
		Parameters->NearClippingDistance = static_cast<float>(InView.NearClippingDistance);
		Parameters->bIsPerspectiveProjection = InView.ViewMatrices.IsPerspectiveProjection() ? 1u : 0u;
		Parameters->ViewForward = FVector3f(InView.GetViewDirection());
		Parameters->FirstLineIndex = static_cast<uint32>(Window.FirstIndex);
		Parameters->LineCount = LineCount;
		Parameters->RenderTargets[0] = FRenderTargetBinding(FrameTargetTexture_RT, ERenderTargetLoadAction::ELoad);
		if (State.bAttachDepth)
		{
			Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(
				FrameDepthTexture_RT,
				ERenderTargetLoadAction::ELoad,
				ERenderTargetLoadAction::ENoAction,
				State.bDepthWrite ? FExclusiveDepthStencil::DepthWrite_StencilNop : FExclusiveDepthStencil::DepthRead_StencilNop);
		}

		TShaderMapRef<FDebugDrawLineVS> VertexShader(GlobalShaderMap);
		TShaderMapRef<FDebugDrawHairlineVS> HairlineVertexShader(GlobalShaderMap);
		TShaderMapRef<FDebugDrawLinePS> PixelShader(GlobalShaderMap);

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("DebugDraw.Lines[%s](%d @%d)", State.DebugTag, LineCount, Window.FirstIndex),
			Parameters,
			ERDGPassFlags::Raster,
			[Parameters, VertexShader, HairlineVertexShader, PixelShader, LineCount, ViewRect, State](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FGraphicsPipelineStateInitializer GraphicsPSOInit;
				RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
				GraphicsPSOInit.BlendState = TStaticBlendState<CW_RGB, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha>::GetRHI();
				GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
				if (State.bDepthTest && State.bDepthWrite)
				{
					GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<true,  CF_GreaterEqual>::GetRHI();
				}
				else if (State.bDepthTest)
				{
					GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_GreaterEqual>::GetRHI();
				}
				else
				{
					GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
				}
				GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
				GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

				RHICmdList.SetViewport(static_cast<float>(ViewRect.Min.X), static_cast<float>(ViewRect.Min.Y), 0.0f, static_cast<float>(ViewRect.Max.X), static_cast<float>(ViewRect.Max.Y), 1.0f);

				// Two draws over the same buffer; each vertex shader discards the lines it does not own (see DebugDrawLine.usf).
				// Splitting on the CPU would mean partitioning the pool by thickness, which costs a sort or a fourth pool tier
				// for a debug path where the extra vertex invocations are free in practice.
				//
				// Hairlines first, then thick, matching the legacy submission order: FBatchedElements::Draw issues its
				// PT_LineList batch (BatchedElements.cpp:947) before its thick-line batch.
				// The order is observable on every tier, so do not reorder these two draws. AlwaysOnTop has no depth test;
				// WorldDepthTranslucent tests but does not write, so neither draw can occlude the other; and even
				// WorldDepthOpaque resolves by draw order for COINCIDENT geometry, because CF_GreaterEqual passes on ties and
				// the later draw wins. Coincident is the common case here - a hairline outline on the same plane as a thick line.
				GraphicsPSOInit.PrimitiveType = PT_LineList;
				GraphicsPSOInit.BoundShaderState.VertexShaderRHI = HairlineVertexShader.GetVertexShader();
				SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);
				SetShaderParameters(RHICmdList, HairlineVertexShader, HairlineVertexShader.GetVertexShader(), *Parameters);
				SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *Parameters);
				// 1 line primitive (2 vertices) per instance.
				RHICmdList.DrawPrimitive(0, 1, LineCount);

				GraphicsPSOInit.PrimitiveType = PT_TriangleStrip;
				GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
				SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);
				SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), *Parameters);
				SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *Parameters);
				// 2 triangles (4 vertices) per instance.
				RHICmdList.DrawPrimitive(0, 2, LineCount);
			});
	};

	auto IssuePointPass = [this, &GraphBuilder, &TranslatedWorldToClip, &PreViewTranslation, &PointCameraX,
		&PointCameraY, &ViewportSizePx, &ViewRect, &GetTierState, GlobalShaderMap](const int32 TierIdx, const FDrawWindow& Window)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_ViewExtension_IssuePointPass_RT);
		const int32 PointCount = Window.Count;
		if (PointCount <= 0 || FramePointBuffer_RT[TierIdx] == nullptr)
		{
			return;
		}
		const FTierRenderState State = GetTierState(TierIdx);

		FDebugDrawPointParameters* Parameters = GraphBuilder.AllocParameters<FDebugDrawPointParameters>();
		Parameters->PointDataBuffer = GraphBuilder.CreateSRV(FramePointBuffer_RT[TierIdx]);
		Parameters->TranslatedWorldToClip = TranslatedWorldToClip;
		Parameters->PreViewTranslation = PreViewTranslation;
		Parameters->CameraX = PointCameraX;
		Parameters->CameraY = PointCameraY;
		Parameters->ViewportSizePx = ViewportSizePx;
		Parameters->FirstPointIndex = static_cast<uint32>(Window.FirstIndex);
		Parameters->PointCount = PointCount;
		Parameters->RenderTargets[0] = FRenderTargetBinding(FrameTargetTexture_RT, ERenderTargetLoadAction::ELoad);
		if (State.bAttachDepth)
		{
			Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(
				FrameDepthTexture_RT,
				ERenderTargetLoadAction::ELoad,
				ERenderTargetLoadAction::ENoAction,
				State.bDepthWrite ? FExclusiveDepthStencil::DepthWrite_StencilNop : FExclusiveDepthStencil::DepthRead_StencilNop);
		}

		TShaderMapRef<FDebugDrawPointVS> VertexShader(GlobalShaderMap);
		TShaderMapRef<FDebugDrawPointPS> PixelShader(GlobalShaderMap);

		GraphBuilder.AddPass(
			RDG_EVENT_NAME("DebugDraw.Points[%s](%d @%d)", State.DebugTag, PointCount, Window.FirstIndex),
			Parameters,
			ERDGPassFlags::Raster,
			[Parameters, VertexShader, PixelShader, PointCount, ViewRect, State](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				FGraphicsPipelineStateInitializer GraphicsPSOInit;
				RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
				GraphicsPSOInit.BlendState = TStaticBlendState<CW_RGB, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha>::GetRHI();
				// Sprites are camera-facing quads, so winding is not meaningful; never cull.
				GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
				if (State.bDepthTest && State.bDepthWrite)
				{
					GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<true,  CF_GreaterEqual>::GetRHI();
				}
				else if (State.bDepthTest)
				{
					GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_GreaterEqual>::GetRHI();
				}
				else
				{
					GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
				}
				GraphicsPSOInit.PrimitiveType = PT_TriangleStrip;
				GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
				GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
				GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

				SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);
				SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), *Parameters);
				SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *Parameters);

				RHICmdList.SetViewport(static_cast<float>(ViewRect.Min.X), static_cast<float>(ViewRect.Min.Y), 0.0f, static_cast<float>(ViewRect.Max.X), static_cast<float>(ViewRect.Max.Y), 1.0f);
				// 2 triangles (4 vertices) per instance.
				RHICmdList.DrawPrimitive(0, 2, PointCount);
			});
	};

	// One FRDGTextureRef per atlas page, cached across the three tier passes (WD-Op / WD-Tr / AOT) and across all ranges within each pass.
	// Without this cache, every range re-wraps the same FRHITexture into a new FPooledRenderTarget and re-registers it with the GraphBuilder;
	// RDG dedup of repeated registration isn't guaranteed across separate FExternalTextureRef wrappers.
	TArray<FRDGTextureRef, TInlineAllocator<8>> AtlasPageRDGCache;
	AtlasPageRDGCache.SetNum(FrameAtlasPageTextures_RT.Num());

	auto IssueTextPass = [this, &GraphBuilder, &TranslatedWorldToClip, &PreViewTranslation, &ViewportSizePx, &ViewRect, &GetTierState, &AtlasPageRDGCache, FamilyScene, GlobalShaderMap](const int32 TierIdx)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(DbgDraw_ViewExtension_IssueTextPass_RT);
		const TArray<FTextPageRange, TInlineAllocator<8>>& Ranges = FrameTextRanges_RT[TierIdx];
		if (Ranges.Num() == 0 || FrameTextGlyphBuffer_RT[TierIdx] == nullptr || !bAnyAtlasPageValid_RT)
		{
			return;
		}
		const FTierRenderState State = GetTierState(TierIdx);

		// One DrawPrimitive per atlas-page run; same VS+PS+SRV, only AtlasTexture and FirstGlyphIndex change.
		TShaderMapRef<FDebugDrawTextVS> VertexShader(GlobalShaderMap);
		TShaderMapRef<FDebugDrawTextPS> PixelShader(GlobalShaderMap);

		for (const FTextPageRange& Range : Ranges)
		{
			if (Range.Scene != nullptr && Range.Scene != FamilyScene)
			{
				continue;
			}
			if (Range.AtlasPage >= FrameAtlasPageTextures_RT.Num() || !FrameAtlasPageTextures_RT[Range.AtlasPage].IsValid())
			{
				// One-shot warn when an atlas page slot is null (Slate page not yet initialized, or ResolveAtlasPageTexture cast failed).
				static bool bWarnedNullAtlasPage = false;
				if (!bWarnedNullAtlasPage)
				{
					bWarnedNullAtlasPage = true;
					UE_LOGF(LogDebugDraw, Warning, "%hs: text pass skipped range (page=%u, instances=%d, total pages=%d) - atlas page texture is null.",
						__FUNCTION__, Range.AtlasPage, Range.NumInstances, FrameAtlasPageTextures_RT.Num());
				}
				continue;
			}

			// Each atlas page may have its own dimensions; a single global size would mis-normalize UVs on other pages.
			const FRHITexture* PageTex = FrameAtlasPageTextures_RT[Range.AtlasPage].GetReference();
			const FIntVector PerPageDims = PageTex->GetSizeXYZ();
			const FVector2f PerPageSizePx(static_cast<float>(PerPageDims.X), static_cast<float>(PerPageDims.Y));

			// Lazy-init the per-page FRDGTextureRef.
			// First range that touches a page does the wrap + registration; subsequent ranges (same tier or later tiers) reuse the cached ref.
			FRDGTextureRef& CachedAtlasRDG = AtlasPageRDGCache[Range.AtlasPage];
			if (CachedAtlasRDG == nullptr)
			{
				CachedAtlasRDG = GraphBuilder.RegisterExternalTexture(
					CreateRenderTarget(FrameAtlasPageTextures_RT[Range.AtlasPage], TEXT("DebugDraw.TextAtlasPage")));
			}

			FDebugDrawTextParameters* Parameters = GraphBuilder.AllocParameters<FDebugDrawTextParameters>();
			Parameters->TextGlyphBuffer = GraphBuilder.CreateSRV(FrameTextGlyphBuffer_RT[TierIdx]);
			Parameters->AtlasTexture = CachedAtlasRDG;
			Parameters->AtlasSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
			Parameters->TranslatedWorldToClip = TranslatedWorldToClip;
			Parameters->PreViewTranslation = PreViewTranslation;
			Parameters->ViewportSizePx = ViewportSizePx;
			Parameters->AtlasPageSizePx = PerPageSizePx;
			// All per-page draws bind the same sorted SRV; FirstGlyphIndex slides the per-instance read window for this page.
			Parameters->FirstGlyphIndex = static_cast<uint32>(Range.BaseInstance);
			Parameters->GlyphCount = static_cast<uint32>(Range.NumInstances);
			Parameters->RenderTargets[0] = FRenderTargetBinding(FrameTargetTexture_RT, ERenderTargetLoadAction::ELoad);
			if (State.bAttachDepth)
			{
				Parameters->RenderTargets.DepthStencil = FDepthStencilBinding(
					FrameDepthTexture_RT,
					ERenderTargetLoadAction::ELoad,
					ERenderTargetLoadAction::ENoAction,
					State.bDepthWrite ? FExclusiveDepthStencil::DepthWrite_StencilNop : FExclusiveDepthStencil::DepthRead_StencilNop);
			}

			const int32 NumInstances = Range.NumInstances;

			GraphBuilder.AddPass(
				RDG_EVENT_NAME("DebugDraw.Text[%s page=%u](%d)", State.DebugTag, Range.AtlasPage, NumInstances),
				Parameters,
				ERDGPassFlags::Raster,
				[Parameters, VertexShader, PixelShader, NumInstances, ViewRect, State](FRDGAsyncTask, FRHICommandList& RHICmdList)
				{
					FGraphicsPipelineStateInitializer GraphicsPSOInit;
					RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);
					// Premultiplied-alpha blending: shader writes Color.rgb*Alpha + Color.a*Alpha as the output.
					GraphicsPSOInit.BlendState = TStaticBlendState<CW_RGB, BO_Add, BF_One, BF_InverseSourceAlpha>::GetRHI();
					GraphicsPSOInit.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
					// Text writes one Z per label, matching the line/triangle depth-test contract. Within WD-Op text
					// can depth-write because every quad corner shares the anchor Z (per-pixel depth-write degenerates
					// to a single Z per glyph quad - acceptable; labels never depth-fight within a string).
					// The PS clips zero-coverage pixels, so the depth-write only lands under visible ink; the empty quad rectangle does not occlude the WD-Translucent fills drawn after this pass.
					if (State.bDepthTest && State.bDepthWrite)
					{
						GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<true,  CF_GreaterEqual>::GetRHI();
					}
					else if (State.bDepthTest)
					{
						GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_GreaterEqual>::GetRHI();
					}
					else
					{
						GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
					}
					GraphicsPSOInit.PrimitiveType = PT_TriangleStrip;
					GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
					GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
					GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();

					SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);
					SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), *Parameters);
					SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), *Parameters);

					RHICmdList.SetViewport(static_cast<float>(ViewRect.Min.X), static_cast<float>(ViewRect.Min.Y), 0.0f, static_cast<float>(ViewRect.Max.X), static_cast<float>(ViewRect.Max.Y), 1.0f);
					// Triangle strip, 4 verts per glyph. DrawPrimitive has no BaseInstance arg; the VS reads the per-page window via Parameters->FirstGlyphIndex.
					RHICmdList.DrawPrimitive(0, 2, NumInstances);
				});
		}
	};

	// Opaque first (writes depth so translucents test correctly), then translucent (read-only depth, stacks via blend), finally AOT painted on top.
	//
	// Within WD-Translucent: lines drawn BEFORE fills.
	// Reasoning: user-submitted translucent wires (UE_VLOG_WIREBOX with alpha<255) of shapes that are spatially behind a translucent foreground fill
	// should be DIMMED by the fill blending over them - exactly the same way an opaque wire behind the foreground fill gets dimmed.
	// If lines drew after fills, the translucent wire would paint on top of the fill regardless of spatial order
	// and read as MORE prominent than the opaque wire it's compared against.
	// Putting lines first lets the fill alpha-blend over them, which produces the natural 'wire is behind' visual.
	//
	// Within WD-Opaque and AOT: tris first, lines on top.
	// Required so SolidBox/SolidSphere/etc outlines (auto-clamped to alpha=255 and routed to WD-Op lines) stay visible on top of their own fills,
	// and so AOT 'always on top' wireframe overlays work as expected.
	//
	// Points after lines on every tier: a point sprite marks an exact position (impact points, samples) and reads wrong if the
	// wireframe it sits on paints over it. This does narrow the 'lines on top' rule above to 'lines on top of fills'.
	//
	// Text always last within each tier: labels overlay their own shape geometry.
	//
	// Windows within a tier draw in range order (scene-agnostic run first, then the family's own scene), so shapes drawn for the
	// scene paint over scene-agnostic ones regardless of submission interleaving.
	enum class EPassOrder
	{
		TrianglesFirst,
		LinesFirst,
	};
	auto IssueTierPasses = [this, &IssueTrianglePass, &IssueLinePass, &IssuePointPass](const EPoolTier Tier, const EPassOrder Order)
	{
		const int32 TierIdx = static_cast<int32>(Tier);
		if (Order == EPassOrder::LinesFirst)
		{
			for (const FDrawWindow& Window : FrameLineWindows_RT[TierIdx])
			{
				IssueLinePass(TierIdx, Window);
			}
			for (const FDrawWindow& Window : FrameTriangleWindows_RT[TierIdx])
			{
				IssueTrianglePass(TierIdx, Window);
			}
		}
		else
		{
			for (const FDrawWindow& Window : FrameTriangleWindows_RT[TierIdx])
			{
				IssueTrianglePass(TierIdx, Window);
			}
			for (const FDrawWindow& Window : FrameLineWindows_RT[TierIdx])
			{
				IssueLinePass(TierIdx, Window);
			}
		}
		for (const FDrawWindow& Window : FramePointWindows_RT[TierIdx])
		{
			IssuePointPass(TierIdx, Window);
		}
	};
	IssueTierPasses(EPoolTier::WorldDepthOpaque, EPassOrder::TrianglesFirst);
	IssueTextPass(static_cast<int32>(EPoolTier::WorldDepthOpaque));
	IssueTierPasses(EPoolTier::WorldDepthTranslucent, EPassOrder::LinesFirst);
	IssueTextPass(static_cast<int32>(EPoolTier::WorldDepthTranslucent));
	IssueTierPasses(EPoolTier::AlwaysOnTop, EPassOrder::TrianglesFirst);
	IssueTextPass(static_cast<int32>(EPoolTier::AlwaysOnTop));
}

#endif // UE_DEBUG_RENDERING_ENABLED
