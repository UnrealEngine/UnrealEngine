// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Debug/DebugDrawShapeSink.h"
#include "DebugDrawScenePartition.h"
#include "HAL/Platform.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "RHIFeatureLevel.h"
#include "RHIFwd.h"

#include <atomic>

class FSceneInterface;
struct FSdfGlyphFontAtlasData;
DECLARE_LOG_CATEGORY_EXTERN(LogDebugDraw, Log, All);

namespace UE::DebugDraw::Private
{
	/**
	 * Whether the DebugDraw shaders exist for the given feature level.
	 * Must be checked before any global-shader-map fetch: a missing permutation asserts in FGlobalShaderMap::GetShader rather than returning null.
	 */
	FORCEINLINE bool AreShadersSupported(const ERHIFeatureLevel::Type FeatureLevel)
	{
		return FeatureLevel >= MinSupportedFeatureLevel;
	}

	/**
	 * One scene's contiguous run inside a published tier array.
	 * Key is the FSceneInterface the primitives were submitted for,
	 * nullptr for the scene-agnostic run that every view family draws.
	 * See the scene-key contract in DebugDraw.h.
	 */
	using FSceneRange = TKeyRange<const FSceneInterface*>;
	/** Inline capacity covers the editor world, one PIE world and a preview or two without allocating. */
	using FSceneRangeArray = TArray<FSceneRange, TInlineAllocator<4>>;

	/**
	 * GPU-side line record.
	 * Layout must match the HLSL struct in DebugDrawLine.usf.
	 * Element size MUST be a multiple of 16 bytes and every FVector3f member MUST start at a 16-byte-aligned offset: Metal SM5 compiles StructuredBuffer layouts as std430
	 * (scalar block layout is SM6/raytracing-only, see bDisableScalarBlockLayout), which 16-aligns float3 members and rounds the array stride up to the struct's alignment,
	 * while this CPU layout packs tightly. Any divergence strides the GPU read apart from the CPU write (UE-391603: the 24-byte FGpuPoint drew nothing past index 0 on
	 * Metal SM5); D3D, consoles and Vulkan SM6 pack tightly and hide the mismatch.
	 */
	struct FGpuLine
	{
		FVector3f Start;
		float Thickness; // World units (UE cm). 0 = hairline (1-pixel screen-space).
		FVector3f End;
		uint32 PackedColor; // R8G8B8A8
	};
	static_assert(sizeof(FGpuLine) == 32, "FGpuLine must be 32 bytes to match HLSL layout.");

	/**
	 * GPU-side filled triangle record.
	 * Layout must match the HLSL struct in DebugDrawTriangle.usf.
	 * 48 bytes = three FVector3f + color + 8 bytes padding.
	 * The interleaved padding (Pad0/Pad1) keeps V1 and V2 at 16-byte-aligned offsets and the stride at 48, as Metal SM5 requires (see FGpuLine).
	 */
	struct FGpuTriangle
	{
		FVector3f V0;
		uint32 PackedColor; // R8G8B8A8, shared across the three verts.
		FVector3f V1;
		uint32 Pad0;
		FVector3f V2;
		uint32 Pad1;
	};
	static_assert(sizeof(FGpuTriangle) == 48, "FGpuTriangle must be 48 bytes to match HLSL layout.");

	/**
	 * Game-thread-accessible submission pool.
	 * Writer threads atomically reserve a slot via fetch_add; overflow drops the primitive and sets bOverflowed.
	 * Frame end snapshots the pool contents to the render thread and resets the cursor for the next frame.
	 *
	 * Scenes parallels Storage and records the scene key each slot was submitted for.
	 * It never reaches the GPU: the snapshot partitions Storage by it (see PartitionByKey) so the render thread receives
	 * per-scene runs instead of per-slot keys.
	 *
	 * WriteCursor occupies its own cache line so concurrent fetch_add traffic on it does not invalidate adjacent state.
	 * bOverflowed sits on the same line as WriteCursor: it is only written on the rare over-cap path, so adjacency does not
	 * create real false sharing, and grouping them onto one line reclaims a full cache-line slot of padding vs the prior
	 * two-line layout. Storage's TArray header sits on the next line(s) under the natural class layout.
	 * std::atomic<int32> is used for bOverflowed instead of std::atomic<bool> for guaranteed lock-free behavior on all
	 * targets and explicit overflow signaling.
	 */
	struct FLinePool
	{
		TArray<FGpuLine> Storage;
		TArray<const FSceneInterface*> Scenes;
		alignas(PLATFORM_CACHE_LINE_SIZE) std::atomic<int32> WriteCursor{ 0 };
		std::atomic<int32> bOverflowed{ 0 };

		void Init(int32 MaxLines);
		void Reset();
		int32 Snapshot(TArray<FGpuLine>& OutLines, FSceneRangeArray& OutRanges);
	};

	/**
	 * Pool selector.
	 * Three pools per primitive type let each tier own its render state:
	 *   AlwaysOnTop                : no depth attachment, CF_Always, no depth write.
	 *   WorldDepthOpaque (alpha=255): depth test + depth write. Inter-primitive occlusion.
	 *   WorldDepthTranslucent       : depth test only, no write. Stacks via alpha blend over opaque debug primitives and world geometry.
	 *
	 * Routing at submission: EDepthTest::AlwaysOnTop -> AlwaysOnTop.
	 * Otherwise, alpha decides opaque vs translucent.
	 */
	enum class EPoolTier : uint8
	{
		AlwaysOnTop = 0,
		WorldDepthOpaque = 1,
		WorldDepthTranslucent = 2,
		Count = 3,
	};

	FLinePool& GetLinePool(EPoolTier Tier);

	/**
	 * Game-thread-accessible triangle submission pool.
	 * Parallel to FLinePool but for the alpha-blended triangle pass.
	 * Same WriteCursor / bOverflowed layout as FLinePool: WriteCursor anchors a cache line, bOverflowed shares it.
	 */
	struct FTrianglePool
	{
		TArray<FGpuTriangle> Storage;
		TArray<const FSceneInterface*> Scenes;
		alignas(PLATFORM_CACHE_LINE_SIZE) std::atomic<int32> WriteCursor{ 0 };
		std::atomic<int32> bOverflowed{ 0 };

		void Init(int32 MaxTriangles);
		void Reset();
		int32 Snapshot(TArray<FGpuTriangle>& OutTriangles, FSceneRangeArray& OutRanges);
	};

	FTrianglePool& GetTrianglePool(EPoolTier Tier);

	/**
	 * GPU-side point-sprite record. Layout must match the HLSL struct in DebugDrawPoint.usf.
	 *
	 * Size is in SCREEN PIXELS, not world units - the sprite is a camera-facing quad expanded in the vertex shader so its
	 * on-screen footprint stays constant with distance under a perspective projection (the expansion scales by clip.w, so
	 * orthographic views collapse it to world units - legacy parity, see DebugDrawPoint.usf). That is the ULineBatchComponent::DrawPoint / FBatchedPoint
	 * convention that every DrawDebugPoint caller already assumes (e.g. KISMET_TRACE_DEBUG_IMPACTPOINT_SIZE is a pixel
	 * count), so a world-unit interpretation here would silently resize every shipped debug point.
	 */
	struct FGpuPoint
	{
		FVector3f Position;
		float Size; // Screen-space extent in pixels.
		uint32 PackedColor; // R8G8B8A8
		uint32 Pad0;
		// Pad1/Pad2 lift the stride from 24 to 32: Metal SM5's std430 layout strides non-16-multiple elements apart from this CPU packing, which dropped every sprite after index 0 (UE-391603, see FGpuLine).
		uint32 Pad1;
		uint32 Pad2;
	};
	static_assert(sizeof(FGpuPoint) == 32, "FGpuPoint must be 32 bytes to match HLSL layout (16-byte-multiple stride required by Metal SM5).");

	/**
	 * Point submission pool. Parallel to FLinePool / FTrianglePool, including the threading contract: writer threads
	 * atomically reserve a slot via relaxed fetch_add, so submission is safe from any in-frame worker task, not just the
	 * game thread. Only the snapshot / Reset / resize are game-thread-only.
	 */
	struct FPointPool
	{
		TArray<FGpuPoint> Storage;
		TArray<const FSceneInterface*> Scenes;
		alignas(PLATFORM_CACHE_LINE_SIZE) std::atomic<int32> WriteCursor{ 0 };
		std::atomic<int32> bOverflowed{ 0 };

		void Init(int32 MaxPoints);
		void Reset();
		int32 Snapshot(TArray<FGpuPoint>& OutPoints, FSceneRangeArray& OutRanges);
	};

	FPointPool& GetPointPool(EPoolTier Tier);

	/**
	 * GPU-side text glyph record. One per instance. Layout must match the HLSL struct in DebugDrawText.usf.
	 * AtlasPage is CPU-only; per-page draws bind a single atlas texture so the GPU does not need it.
	 * PackedShadowColor alpha == 0 disables the second atlas sample (shadow composite collapses to a single-sample main glyph).
	 */
	struct FGpuTextGlyph
	{
		FVector3f AnchorWorld;
		uint32 PackedColor;
		FVector2f ScreenOffsetPx;
		FVector2f ScreenSizePx;
		FVector2f UvMin;
		FVector2f UvMax;
		uint32 PackedShadowColor; // R8G8B8A8; alpha 0 disables the shadow composite.
		uint8 AtlasPage;
		uint8 Pad0;
		uint16 Pad1;
		// Pad2/Pad3 lift the stride from 56 to 64 for Metal SM5's std430 layout (same hazard as FGpuPoint, see FGpuLine).
		uint32 Pad2;
		uint32 Pad3;
	};
	static_assert(sizeof(FGpuTextGlyph) == 64, "FGpuTextGlyph must be 64 bytes to match HLSL layout (16-byte-multiple stride required by Metal SM5).");

	/**
	 * Game-thread text glyph submission pool. Parallel to FLinePool / FTrianglePool. One fetch_add(NumGlyphs) per string
	 * (not per glyph) so an N-glyph string costs 1 atomic, not N.
	 */
	struct FTextGlyphPool
	{
		TArray<FGpuTextGlyph> Storage;
		TArray<const FSceneInterface*> Scenes;
		alignas(PLATFORM_CACHE_LINE_SIZE) std::atomic<int32> WriteCursor{ 0 };
		std::atomic<int32> bOverflowed{ 0 };

		void Init(int32 MaxGlyphs);
		void Reset();
		int32 Snapshot(TArray<FGpuTextGlyph>& OutGlyphs, FSceneRangeArray& OutRanges);
	};

	FTextGlyphPool& GetTextGlyphPool(EPoolTier Tier);

	/** Per-scene runs of every tier of every pool, produced by the publish point alongside the snapshots they describe. */
	struct FSceneRangesByTier
	{
		FSceneRangeArray Lines[(int32)EPoolTier::Count];
		FSceneRangeArray Triangles[(int32)EPoolTier::Count];
		FSceneRangeArray Points[(int32)EPoolTier::Count];
		FSceneRangeArray TextGlyphs[(int32)EPoolTier::Count];
	};

	/**
	 * Render-thread frame data handed off from the game thread at the frame's publish point (see PublishFrameIfNeeded).
	 * Lines / Triangles / Points / TextGlyphs are indexed by EPoolTier, each laid out as the per-scene runs its Ranges entry
	 * describes (scene-agnostic run first).
	 * A view family draws the scene-agnostic run plus the run keyed to its own scene.
	 *
	 * TextAtlasPageTextures holds bake-time FTextureRHIRef handles keyed by the combined atlas-page index in FGpuTextGlyph::AtlasPage.
	 * Shipping the RHI handles (instead of FSlateShaderResource* wrappers or re-fetching via GetAtlasPageResource) survives:
	 *   - Slate's combined-index shifts after bake (cooked-build atlas-page eviction).
	 *   - Slate destroying its FSlateShaderResource wrappers under memory pressure.
	 * The bake calls FontCache->UpdateCache() + FlushRenderingCommands before snapshotting GPinnedAtlasPages.
	 */
	struct FFrameData_RT
	{
		TArray<FGpuLine> Lines[(int32)EPoolTier::Count];
		TArray<FGpuTriangle> Triangles[(int32)EPoolTier::Count];
		TArray<FGpuPoint> Points[(int32)EPoolTier::Count];
		TArray<FGpuTextGlyph> TextGlyphs[(int32)EPoolTier::Count];
		FSceneRangesByTier Ranges;
		TArray<FTextureRHIRef> TextAtlasPageTextures;
		/**
		 * Bumped by each handoff.
		 * The view extension keys its per-frame pooled GPU uploads on this so the first view family after a handoff uploads
		 * and every further family (same generation) re-registers the pooled buffer.
		 */
		uint64 Generation = 0;
	};

	/** Access the current render-thread frame data (set by the per-frame handoff; see PublishFrameIfNeeded). */
	FFrameData_RT& GetFrameData_RT();

	/** Which per-frame hook is asking to publish. Selects whether UE.DebugDraw.PublishAtViewFamily applies. */
	enum class EPublishSite : uint8
	{
		/** FDebugDrawViewExtension::BeginRenderViewFamily - the normal site, early enough to render in the submitting frame. */
		ViewFamily,
		/**
		 * FCoreDelegates::OnEndFrame - fallback for frames where no view family publishes, and the PRIMARY site when
		 * UE.DebugDraw.PublishAtViewFamily is 0. See the PublishFrameIfNeeded contract below for the full trigger list.
		 */
		FrameEndFallback,
	};

	/**
	 * Snapshots every pool to the render thread, then resets the pools for the next frame.
	 *
	 * Runs at most once per frame (keyed on GFrameCounter); later calls in the same frame are no-ops, so neither hook has
	 * to know whether the other already ran. Each hook applies its own filter before calling in, so "first call" and
	 * "first call that publishes" are not the same thing.
	 *
	 * The normal winner is the frame's first NON-CAPTURE BeginRenderViewFamily (capture families are skipped there,
	 * including data-capture families per IsFamilyAllowed): it is on the game thread after the world tick but before
	 * that family's scene render is enqueued, so the handoff render command is ordered ahead of that render and
	 * shapes submitted during the tick appear in the SAME frame.
	 *
	 * The OnEndFrame call is a fallback, not a duplicate. It covers every frame in which no view family publishes.
	 * Without it those frames never drain: WriteCursor keeps advancing past the fixed Storage capacity and every further
	 * reservation is rejected, so primitives are dropped and bOverflowed latches. The pools do not actually grow - Storage
	 * is only resized by PublishFrame - they just stop accepting work. Four ways that happens:
	 *   - No view family is rendered at all (commandlet, -nullrhi, minimized editor).
	 *   - The family has a null Scene: FRendererModule::BeginRenderingViewFamilies skips its whole `if (Scene)` block, so
	 *     no extension is consulted. Note this is a renderer-side skip and is independent of IsActiveThisFrame_Internal,
	 *     which deliberately allows a null Scene through.
	 *   - The extension is inactive for the family because the scene's feature level cannot run the shaders
	 *     (IsActiveThisFrame_Internal returns false), so BeginRenderViewFamily is never invoked.
	 *   - Every family in the frame is rejected by IsFamilyAllowed (scene / reflection / planar capture views, or a
	 *     data-capture SceneCaptureSource), which BeginRenderViewFamily deliberately skips (see the comment there).
	 *
	 * One case is not a fallback at all: with UE.DebugDraw.PublishAtViewFamily 0 the ViewFamily site returns early even
	 * though it was reached, and OnEndFrame becomes the primary publish point - the pre-move timing, on purpose.
	 *
	 * Game thread only.
	 */
	void PublishFrameIfNeeded(EPublishSite Site);

	/**
	 * Cached primary-view state snapshot for the game-thread frustum cull (Text() / FLabelPool).
	 * Double-buffered: two slots + a release/acquire std::atomic<int32> index (std::atomic<FMatrix44f> isn't lock-free at 64 B).
	 * Tear-free; one-frame lag absorbed by the 10% NDC margin.
	 */
	void PublishViewProj_RT(const FMatrix44f& NewMatrix, const FVector3f& NewViewOrigin, int32 ActiveViewCount);
	FMatrix44f ReadViewProj_GT();
	FVector3f ReadViewOrigin_GT();
	int32 ReadActiveViewCount_GT();

	/** Returns the current value of UE.DebugDraw.Text.WdTrSortThreshold. */
	int32 GetTextWdTrSortThreshold();

	/**
	 * Module-private bitmap glyph table baked at OnPostEngineInit. Indexed by TCHAR for codepoints < 128; out-of-range
	 * codepoints substitute the placeholder at GetGlyphTableEntry(TEXT('?')). The table is immutable post-bake;
	 * concurrent reads from any thread are race-free. Atlas pages stay alive via FTextureRHIRef pins in GetPinnedAtlasPages().
	 */
	constexpr int32 GlyphTableSize = 128;
	const FSdfGlyphFontAtlasData& GetGlyphTableEntry(TCHAR Codepoint);
	bool IsGlyphTableBaked();
	TConstArrayView<FTextureRHIRef> GetPinnedAtlasPages();

	/**
	 * Returns (Cos, Sin) of (2*PI / Segments) * i for i in [0, Segments].
	 * The returned view has Segments + 1 entries with Values[Segments] aliased bit-exactly to Values[0],
	 * letting ring-mesh callers index Values[i + 1] for the closing edge without wraparound modulo or fp drift.
	 *
	 * Thread-safe; built lazily on first request and cached for the lifetime of the process.
	 * Replaces per-iteration FMath::SinCos in shape decompositions (Cylinder, Sphere, Capsule, Cone, Circle, etc.).
	 * Hot enough on cylinder-heavy debug scenes that the local Sin/Cos call dominated CPU time before this cache.
	 *
	 * Caller must pass Segments >= 1.
	 */
	TConstArrayView<FVector2f> GetUnitCircleTable(int32 Segments);
}
