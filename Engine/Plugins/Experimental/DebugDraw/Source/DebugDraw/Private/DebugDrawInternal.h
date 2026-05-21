// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

#include <atomic>

DECLARE_LOG_CATEGORY_EXTERN(LogDebugDraw, Log, All);

namespace UE::DebugDraw::Private
{
	/**
	 * GPU-side line record.
	 * Layout must match the HLSL struct in DebugDrawLine.usf.
	 * Tight-packed for StructuredBuffer access (32 bytes; 4-byte alignment is sufficient since StructuredBuffer access in HLSL has no element-alignment requirement, unlike cbuffer).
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
	 * 4-byte alignment is sufficient for StructuredBuffer access; the 8-byte padding (Pad0/Pad1) only exists to keep the HLSL element stride at 48.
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
	 * WriteCursor and bOverflowed each occupy their own cache line so that concurrent fetch_add traffic on WriteCursor
	 * doesn't invalidate the line holding bOverflowed (and vice versa during overflow bursts).
	 * The TArray header lives on a third line.
	 */
	struct FLinePool
	{
		TArray<FGpuLine> Storage;
		alignas(PLATFORM_CACHE_LINE_SIZE) std::atomic<int32> WriteCursor{ 0 };
		alignas(PLATFORM_CACHE_LINE_SIZE) std::atomic<bool> bOverflowed{ false };

		void Init(int32 MaxLines);
		void Reset();
		int32 Snapshot(TArray<FGpuLine>& OutLines);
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
	 * Same cache-line isolation rationale as FLinePool.
	 */
	struct FTrianglePool
	{
		TArray<FGpuTriangle> Storage;
		alignas(PLATFORM_CACHE_LINE_SIZE) std::atomic<int32> WriteCursor{ 0 };
		alignas(PLATFORM_CACHE_LINE_SIZE) std::atomic<bool> bOverflowed{ false };

		void Init(int32 MaxTriangles);
		void Reset();
		int32 Snapshot(TArray<FGpuTriangle>& OutTriangles);
	};

	FTrianglePool& GetTrianglePool(EPoolTier Tier);

	/**
	 * Render-thread frame data handed off from GameThread OnEndFrame.
	 *
	 * Lines / Triangles are indexed by EPoolTier (0 = AlwaysOnTop, 1 = WorldDepthOpaque, 2 = WorldDepthTranslucent).
	 * The view extension overwrites its per-family RT state (RDG buffers, counts, target/depth textures) on every PostRenderViewFamily_RenderThread call, so no frame-id round-trip is needed.
	 */
	struct FFrameData_RT
	{
		TArray<FGpuLine> Lines[(int32)EPoolTier::Count];
		TArray<FGpuTriangle> Triangles[(int32)EPoolTier::Count];
	};

	/** Access the current render-thread frame data (set by the OnEndFrame handoff). */
	FFrameData_RT& GetFrameData_RT();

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
