// Copyright Epic Games, Inc. All Rights Reserved.

#include "DebugDrawModule.h"

#include "AutoRTFM.h"
#include "Containers/Map.h"
#include "DebugDraw.h"
#include "DebugDrawCVarNames.h"
#include "DebugDrawInternal.h"
#include "DebugDrawViewExtension.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Logging/LogMacros.h"
#include "Math/RotationMatrix.h"
#include "Math/ScaleMatrix.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Misc/ScopeRWLock.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "SceneViewExtension.h"
#include "ShaderCore.h"
#include "Templates/UniquePtr.h"

#include <atomic>

DEFINE_LOG_CATEGORY(LogDebugDraw);

IMPLEMENT_MODULE(FDebugDrawModule, DebugDraw);

namespace UE::DebugDraw::Private
{
	//------------------------------------------------------------------------------------------
	// CVars

	// Sanity clamps.
	// 64M lines = 2 GB; 16M triangles = 768 MB.
	// Stops typos (e.g. 400000000) from requesting many-GB allocations that would crash or thrash the allocator.
	static constexpr int32 GMinPoolCount = 1024;
	static constexpr int32 GMaxLinesClamp = 64 * 1024 * 1024;
	static constexpr int32 GMaxTrianglesClamp = 16 * 1024 * 1024;

	// Defaults sized for headless / mobile / no-render footprint at module load: 64K lines x 32 B x 3 tiers ~= 6 MB, 16K triangles x 48 B x 3 tiers ~= 2.3 MB. Total ~8.3 MB resident before any submission.
	// The pool auto-grows on overflow (see OnEndFrame): if a frame overflows, the next frame's resize bumps the cap to the demand, preserving lock-free hot-path semantics until the user clamps or restarts.
	// Auto-shrink (UE.DebugDraw.AutoShrink, default on) reclaims that memory after a sustained quiet window so a transient spike does not permanently inflate residency.
	static int32 GMaxLines = 64 * 1024;
	static FAutoConsoleVariableRef CVarMaxLines(
		CVarNames::MaxLines,
		GMaxLines,
		TEXT("Maximum number of debug lines that can be submitted per frame. Excess are dropped (until the auto-grow on overflow kicks in next frame).\n")
		TEXT("Default 64K (~2 MB pool per tier). Auto-grows on overflow up to the [1024, 64M] clamp; ")
		TEXT("requests outside the range are silently clamped. Resize takes effect at the next frame boundary. ")
		TEXT("Auto-shrinks back down after a quiet window when UE.DebugDraw.AutoShrink is enabled."),
		ECVF_Default);

	static int32 GMaxTriangles = 16 * 1024;
	static FAutoConsoleVariableRef CVarMaxTriangles(
		CVarNames::MaxTriangles,
		GMaxTriangles,
		TEXT("Maximum number of debug triangles that can be submitted per frame. Excess are dropped (until the auto-grow on overflow kicks in next frame).\n")
		TEXT("Default 16K (~768 KB pool per tier). Used by SolidBox, Mesh, and filled polygons. ")
		TEXT("Auto-grows on overflow up to the [1024, 16M] clamp. Resize takes effect at the next frame boundary. ")
		TEXT("Auto-shrinks back down after a quiet window when UE.DebugDraw.AutoShrink is enabled."),
		ECVF_Default);

	// Auto-shrink companion to the auto-grow on overflow.
	// A transient one-frame spike (anomaly, runaway loop, debug-button held) drives auto-grow up to peak demand and the pool stays oversized for the lifetime of the process - no shrink mechanism would otherwise reclaim that memory.
	// When enabled (default), OnEndFrame tracks the per-pool-kind peak demand across a sliding window; if the window expires with no overflow, the CVar shrinks to ceil(peak * ShrinkHeadroom).
	// Disable to lock pools at their high-water mark for predictable memory after a deliberate sizing pass.
	static int32 GAutoShrink = 1;
	static FAutoConsoleVariableRef CVarAutoShrink(
		CVarNames::AutoShrink,
		GAutoShrink,
		TEXT("Auto-shrink the debug-draw pools after sustained low demand (default 1).\n")
		TEXT("0 disables shrink so pools only grow; 1 lets a 60-frame quiet window with no overflow ")
		TEXT("trim MaxLines / MaxTriangles back to ceil(peak * 1.5)."),
		ECVF_Default);

	static int32 GEnabled = 1;
	static FAutoConsoleVariableRef CVarEnabled(
		CVarNames::Enabled,
		GEnabled,
		TEXT("Primary toggle for the DebugDraw system. 0 disables submission and rendering.\n"),
		ECVF_Cheat | ECVF_Default);

	bool IsEnabled()
	{
		return GEnabled != 0;
	}

	//------------------------------------------------------------------------------------------
	// Performance / quality knobs

	// Multiplier applied to the segment count of every shape decomposition (Sphere, Cylinder, Capsule, Cone, Circle, and their Solid* counterparts)
	// plus the hardcoded sides/lat counts in Capsule and SolidCapsule.
	// Clamped to a per-shape minimum (4 or 3) so degenerate geometry never reaches the GPU.
	// Tradeoff: roundness of curved shapes vs line/triangle pool pressure.
	// Affects all callers uniformly.
	//
	// Pool-pressure note: each curved shape decomposes to O(N x Segments) primitives (Sphere -> ~3 x Segments lines for the wire path, ~Segments x Segments triangles for the solid path; Capsule similarly) before any caller-side multiplier.
	// Realistic crowd / nav debug logs of 200-500 capsules + spheres per frame at default Segments can saturate the line pool; if `UE.DebugDraw.MaxLines` overflow warnings start appearing, dial this CVar down (0.5 typically halves the line count with mild visual loss) before raising the pool capacity.
	// Until a GPU-instanced template path ships for spheres/capsules/etc, this CVar is the primary lever for shape-dense scenes.
	static float GSegmentMultiplier = 1.0f;
	static FAutoConsoleVariableRef CVarSegmentMultiplier(
		CVarNames::SegmentMultiplier,
		GSegmentMultiplier,
		TEXT("Multiplier for the segment count of curved shapes (sphere, cylinder, capsule, cone, ")
		TEXT("circle, and Solid* variants). Default 1.0; set to 0.5 to halve segment counts, 0.25 ")
		TEXT("to quarter. Clamped to a per-shape minimum so geometry stays valid. Reduces the line ")
		TEXT("and triangle pool pressure at the cost of round-shape fidelity.\n")
		TEXT("Each curved shape costs O(N x Segments) primitives; in shape-dense scenes (many ")
		TEXT("capsules / spheres per frame) lower this before raising MaxLines / MaxTriangles."),
		ECVF_Cheat | ECVF_Default);

	// When 0, every submitted color has its alpha forced to 255 at submission time.
	// All primitives route to WD-Opaque (or AlwaysOnTop, depending on EDepthTest), eliminating the WD-Translucent triangle and line passes entirely
	// - no sort, no sort-array memcpy, no double-emission benefit (the second-emit copy then fails depth-write self-occlusion and costs ~nothing).
	// Visual cost: translucent shapes go fully opaque; often cleaner for VLog entity identification anyway.
	static int32 GTransparencyEnabled = 1;
	static FAutoConsoleVariableRef CVarTransparencyEnabled(
		CVarNames::TransparencyEnabled,
		GTransparencyEnabled,
		TEXT("1 (default): honor submitted alpha. 0: clamp every primitive's alpha to 255 at ")
		TEXT("submission. Routes everything through the opaque tier, skipping the translucent ")
		TEXT("sort + copy + render passes. Use to measure the WD-Tr pass cost or to clean up ")
		TEXT("over-cluttered alpha-blended VLog playback.\n"),
		ECVF_Cheat | ECVF_Default);

	// When 0, all primitives submitted with EDepthTest::WorldDepth are rerouted to AlwaysOnTop.
	// The view extension's FCopySceneDepth fullscreen pass is skipped entirely (no depth attachment allocated), and the WD-{Op,Tr} render passes collapse into the AOT pass.
	// Visual cost: shapes no longer occlude behind world geometry.
	static int32 GWorldDepthEnabled = 1;
	static FAutoConsoleVariableRef CVarWorldDepthEnabled(
		CVarNames::WorldDepthEnabled,
		GWorldDepthEnabled,
		TEXT("1 (default): primitives marked WorldDepth respect the scene depth buffer. 0: ")
		TEXT("reroute every primitive to AlwaysOnTop (post-PP overlay). Skips the depth-copy ")
		TEXT("fullscreen pass and the depth attachment allocation. Shapes will draw on top of ")
		TEXT("world geometry regardless of their submitted depth intent.\n"),
		ECVF_Cheat | ECVF_Default);

	// When 0, Solid*-functions skip the auto-emitted wireframe outline.
	// The outline is alpha=255 regardless of fill alpha so it always draws to WD-Opaque lines and never participates in translucent sorting.
	// Saves tens of thousands of line entries in solid-heavy scenes (e.g. SolidSphere at 24 segments emits 72 outline lines on top of the fill).
	static int32 GSolidOutline = 1;
	static FAutoConsoleVariableRef CVarSolidOutline(
		CVarNames::SolidOutline,
		GSolidOutline,
		TEXT("1 (default): SolidBox/Sphere/Cylinder/Capsule/Cone/Circle emit a wireframe outline ")
		TEXT("(alpha clamped opaque) on top of the fill. 0: skip the outline emission. Significant ")
		TEXT("line-pool savings when solid shapes dominate; the silhouette will rely on the fill ")
		TEXT("color alone (low-alpha fills may blend into the background).\n"),
		ECVF_Cheat | ECVF_Default);

	//------------------------------------------------------------------------------------------
	// Shape geometry constants
	//
	// Centralized to avoid magic numbers scattered through the shape implementations and to keep
	// the per-shape minimum segment counts (below which decompositions degenerate into invalid
	// geometry) in one place.

	// Full circle / half circle / quarter circle in radians.
	static constexpr float FullCircleRadians = 2.0f * UE_PI;

	// Alpha clamp for outline lines auto-emitted by Solid* helpers.
	// Mirrors ULineBatchComponent's wireframe-on-fill behavior (FBatchedElements::AddLine forces line alpha to 1).
	static constexpr uint8 OpaqueAlpha = 255;

	// Default per-shape minimum segment counts.
	// Below these, the decomposition produces degenerate geometry (zero-area tris, missing rim, etc.).
	// ScaleSegments clamps to these.
	static constexpr int32 MinCircleSides = 4;       // Sphere great circles, Cylinder rims, Cone, Circle, SolidCircle.
	static constexpr int32 MinSphereLatBands = 3;    // SolidSphere latitude bands (Segments / 2 with a floor).
	static constexpr int32 MinHalfCircleSides = 2;   // AddHalfCircleBatched / AddCircleBatched lower bound.
	static constexpr int32 DefaultCapsuleSides = 16; // Capsule rim segment count default fed into ScaleSegments; ScaleSegments still floors at MinCircleSides.

	static constexpr int32 BoxEdgeCount = 12;
	static constexpr int32 BoxTriangleCount = 12;

	// Sphere wire decomposition: three orthogonal great circles (XY, XZ, YZ).
	static constexpr int32 SphereGreatCircleCount = 3;

	// Point cross: three orthogonal axis lines through the position.
	static constexpr int32 PointAxisCount = 3;

	// Triangle index stride for index-buffer iteration.
	static constexpr int32 TriangleIndexStride = 3;

	// Submitted thickness of 0.0 means "snap to a 1-pixel line" in the line shader; used for the auto-emitted outlines and hairline-thin overlays where thickness has no semantic meaning.
	static constexpr float HairlineThickness = 0.0f;

	// Apply SegmentMultiplier to a shape's segment count.
	static int32 ScaleSegments(const int32 Segments, const int32 MinSegments = MinCircleSides)
	{
		const float Scaled = static_cast<float>(Segments) * GSegmentMultiplier;
		return FMath::Max(static_cast<int32>(Scaled), MinSegments);
	}

	//------------------------------------------------------------------------------------------
	// Unit-circle table cache
	//
	// Per-shape decompositions (Cylinder, Sphere, Capsule, Cone, Circle, plus all Solid* variants) repeat the same `FMath::SinCos(Step * i)` evaluation every frame for every primitive.
	// Profiling on cylinder-heavy scenes showed `FMath::SinCos` was the dominant cost in shape submission - millions of evaluations per frame for inputs that depend only on the resolved segment count.
	// The set of distinct segment counts is bounded (per-shape defaults x SegmentMultiplier clamp) and small (< ~100 entries in any realistic project).
	// Cache (Cos, Sin) pairs keyed by Segments, build once per distinct count, and amortize across every shape and every frame for the lifetime of the process.
	// Memory cost is negligible: each entry is `(Segments + 1) * sizeof(FVector2f)` = ~8 bytes per segment.
	//
	// Threading:
	// - Hot path is lock-free. A pointer-per-Segments atomic array (GUnitCircleFastPath) is loaded with acquire semantics; a non-null entry means "fully built, safe to read".
	//   This avoids the contended cache-line traffic of an SRW reader-count atomic increment, which profiling showed becoming visible (~1.3% in RtlReleaseSRWLockShared) once the trig cost was removed.
	// - Cold path takes a write lock, builds the entry into a heap-allocated TArray (TUniquePtr keeps the address stable across TMap rehashes), then publishes the pointer to the fast-path slot with release semantics.
	// - Slow fallback (Segments > MaxFastPathSegments) keeps the original FRWLock + TMap behavior. Realistic Mass / nav / debug-draw decompositions stay under MaxFastPathSegments by a wide margin (typical Segments < 64; even SegmentMultiplier=2.0 applied to the largest interior counts e.g. SolidCapsule's 4*NumLat stays well under 1024).

	static constexpr int32 MaxFastPathSegments = 2048;
	static std::atomic<const TArray<FVector2f>*> GUnitCircleFastPath[MaxFastPathSegments + 1] = {};

	static FRWLock GUnitCircleLock;
	static TMap<int32, TUniquePtr<TArray<FVector2f>>> GUnitCircleCache;

	TConstArrayView<FVector2f> GetUnitCircleTable(const int32 Segments)
	{
		check(Segments >= 1);
		// AutoRTFM::Open: the cache is process-global state, not transactional. Same pattern as ReserveLineSlots / ReserveTriangleSlots.
		// Return a raw pointer from Open and wrap in the view in the caller: AutoRTFM only supports fundamental types and raw pointers across the open->closed boundary; TConstArrayView has no AutoRTFMReturnFromOpenMode specialization and trips a static_assert in shipping builds.
		const TArray<FVector2f>* const Table = AutoRTFM::Open([Segments]() -> const TArray<FVector2f>*
			{
				// Fast path: lock-free atomic-pointer load.
				// Acquire pairs with the release store on the build side; a non-null pointer means the array contents are fully visible.
				if (Segments <= MaxFastPathSegments)
				{
					if (const TArray<FVector2f>* Existing = GUnitCircleFastPath[Segments].load(std::memory_order_acquire))
					{
						return Existing;
					}
				}

				// Slow path: build under write lock and publish.
				// Re-check the map (and the fast path slot) under the lock so concurrent first-misses cooperate instead of double-building.
				FWriteScopeLock Write(GUnitCircleLock);
				TUniquePtr<TArray<FVector2f>>& Slot = GUnitCircleCache.FindOrAdd(Segments);
				if (!Slot)
				{
					Slot = MakeUnique<TArray<FVector2f>>();
					Slot->SetNumUninitialized(Segments + 1);
					const float Step = FullCircleRadians / static_cast<float>(Segments);
					for (int32 i = 0; i < Segments; ++i)
					{
						float S, C;
						FMath::SinCos(&S, &C, Step * static_cast<float>(i));
						(*Slot)[i] = FVector2f(C, S);
					}
					// Wrap entry: explicitly mirror Slot[0] so callers indexing Values[i + 1] for the closing edge get bit-exact identity (instead of fp drift from Cos(2*PI) = ~1, Sin(2*PI) = ~0).
					(*Slot)[Segments] = (*Slot)[0];

					// Publish to the fast path with release semantics so subsequent acquire-loads see the fully-built array.
					// The TUniquePtr inside the TMap keeps the inner TArray's address stable across map rehashes, so the published pointer remains valid for the process lifetime.
					if (Segments <= MaxFastPathSegments)
					{
						GUnitCircleFastPath[Segments].store(Slot.Get(), std::memory_order_release);
					}
				}
				return Slot.Get();
			});
		return *Table;
	}

	// Mutate (Depth, Color) at submission boundary to honor ForceOpaque / WorldDepthEnabled.
	// Called from Line() and Triangle() so every primitive routed through the public API is covered,
	// including the auto-emitted Solid* outlines (which already force alpha to 255 - idempotent for those).
	static void ApplySubmissionOverrides(EDepthTest& InOutDepth, FColor& InOutColor)
	{
		if (GTransparencyEnabled == 0)
		{
			InOutColor.A = OpaqueAlpha;
		}

		if (GWorldDepthEnabled == 0)
		{
			InOutDepth = EDepthTest::AlwaysOnTop;
		}
	}

	//------------------------------------------------------------------------------------------
	// Pool

	static FLinePool GLinePools[static_cast<int32>(EPoolTier::Count)];
	static FTrianglePool GTrianglePools[static_cast<int32>(EPoolTier::Count)];
	static FFrameData_RT GFrameData_RT;

	static EPoolTier RouteTier(const EDepthTest Depth, const FColor& Color)
	{
		if (Depth == EDepthTest::AlwaysOnTop)
		{
			return EPoolTier::AlwaysOnTop;
		}
		return Color.A == 255 ? EPoolTier::WorldDepthOpaque : EPoolTier::WorldDepthTranslucent;
	}

	FLinePool& GetLinePool(EPoolTier Tier)
	{
		return GLinePools[static_cast<int32>(Tier)];
	}

	FTrianglePool& GetTrianglePool(EPoolTier Tier)
	{
		return GTrianglePools[static_cast<int32>(Tier)];
	}

	FFrameData_RT& GetFrameData_RT()
	{
		return GFrameData_RT;
	}

	void FLinePool::Init(const int32 MaxLines)
	{
		Storage.SetNumUninitialized(MaxLines);
		WriteCursor.store(0, std::memory_order_relaxed);
		bOverflowed.store(false, std::memory_order_relaxed);
	}

	void FLinePool::Reset()
	{
		WriteCursor.store(0, std::memory_order_relaxed);
		bOverflowed.store(false, std::memory_order_relaxed);
	}

	int32 FLinePool::Snapshot(TArray<FGpuLine>& OutLines)
	{
		// Relaxed: synchronization with writers is provided by the OnEndFrame GT-drain barrier (see DebugDraw.h).
		const int32 Claimed = WriteCursor.load(std::memory_order_relaxed);
		const int32 Count = FMath::Min(Claimed, Storage.Num());
		if (Count > 0)
		{
			OutLines.SetNumUninitialized(Count);
			FMemory::Memcpy(OutLines.GetData(), Storage.GetData(), Count * sizeof(FGpuLine));
		}
		return Count;
	}

	void FTrianglePool::Init(const int32 MaxTriangles)
	{
		Storage.SetNumUninitialized(MaxTriangles);
		WriteCursor.store(0, std::memory_order_relaxed);
		bOverflowed.store(false, std::memory_order_relaxed);
	}

	void FTrianglePool::Reset()
	{
		WriteCursor.store(0, std::memory_order_relaxed);
		bOverflowed.store(false, std::memory_order_relaxed);
	}

	int32 FTrianglePool::Snapshot(TArray<FGpuTriangle>& OutTriangles)
	{
		const int32 Claimed = WriteCursor.load(std::memory_order_relaxed);
		const int32 Count = FMath::Min(Claimed, Storage.Num());
		if (Count > 0)
		{
			OutTriangles.SetNumUninitialized(Count);
			FMemory::Memcpy(OutTriangles.GetData(), Storage.GetData(), Count * sizeof(FGpuTriangle));
		}
		return Count;
	}

	//------------------------------------------------------------------------------------------
	// Color pack helper

	FORCEINLINE uint32 PackColorR8G8B8A8(const FColor& InColor)
	{
		return (static_cast<uint32>(InColor.A) << 24) | (static_cast<uint32>(InColor.B) << 16) | (static_cast<uint32>(InColor.G) << 8) | static_cast<uint32>(InColor.R);
	}

	//------------------------------------------------------------------------------------------
	// Submission resolve + batched slot reservation
	//
	// Shape decompositions resolve the pool/color once at entry and reserve N slots in a single fetch_add,
	// then write the slots without going through the per-primitive Line()/Triangle() path.
	// This eliminates N-1 atomic ops per shape and N-1 redundant CVar loads (overrides / routing / color pack).

	struct FLineSubmission
	{
		FLinePool* Pool;
		uint32     PackedColor;
	};

	struct FTriangleSubmission
	{
		FTrianglePool* Pool;
		uint32         PackedColor;
	};

	FORCEINLINE FLineSubmission ResolveLineSubmission(const FColor& InColor, const EDepthTest InDepth)
	{
		EDepthTest EffDepth = InDepth;
		FColor EffColor = InColor;
		ApplySubmissionOverrides(EffDepth, EffColor);
		return { &GetLinePool(RouteTier(EffDepth, EffColor)), PackColorR8G8B8A8(EffColor) };
	}

	FORCEINLINE FTriangleSubmission ResolveTriangleSubmission(const FColor& InColor, const EDepthTest InDepth)
	{
		EDepthTest EffDepth = InDepth;
		FColor EffColor = InColor;
		ApplySubmissionOverrides(EffDepth, EffColor);
		return { &GetTrianglePool(RouteTier(EffDepth, EffColor)), PackColorR8G8B8A8(EffColor) };
	}

	// Reserve Count slots in Pool.
	// Returns the base slot index, or INDEX_NONE if any of the Count slots would land beyond Storage capacity
	// (in which case bOverflowed is set and the caller drops the entire batch).
	// All-or-nothing makes shape geometry consistent: a partially-filled box would otherwise show as a few stray edges with the rest missing.
	//
	// Memory ordering: relaxed fetch_add is sufficient because the slot store and the snapshot read are synchronized by the engine task-graph drain at OnEndFrame,
	// not by atomic happens-before on WriteCursor itself.
	// See the threading contract on UE::DebugDraw::Line in DebugDraw.h.
	//
	// AutoRTFM: shape macros may fire inside a transaction (the FVisualLogger uses FTransactionallySafeRWLock for the same reason).
	// The slot reservation is intentionally NOT rolled back on transaction abort:
	// a discarded transaction will leave the slot claimed but unwritten (Storage[Slot] keeps stale or zero-init data),
	// which next OnEndFrame's snapshot upload will treat like any other lost batch - acceptable for debug-only visualization.
	FORCEINLINE int32 ReserveLineSlots(FLinePool& Pool, const int32 Count)
	{
		return AutoRTFM::Open([&]() -> int32
		{
			const int32 BaseSlot = Pool.WriteCursor.fetch_add(Count, std::memory_order_relaxed);
			// WriteCursor is intentionally not rolled back on overflow (so OnEndFrame can read demand for the auto-grow), so it can run away to int32 territory across many failed reservations within one frame.
			// Compute the end slot in int64 so the overflow check stays correct even when BaseSlot + Count would wrap a signed 32-bit add.
			const int64 EndSlot = static_cast<int64>(BaseSlot) + static_cast<int64>(Count);
			if (BaseSlot < 0 || EndSlot > Pool.Storage.Num())
			{
				Pool.bOverflowed.store(true, std::memory_order_relaxed);
				return INDEX_NONE;
			}
			return BaseSlot;
		});
	}

	FORCEINLINE int32 ReserveTriangleSlots(FTrianglePool& Pool, const int32 Count)
	{
		return AutoRTFM::Open([&]() -> int32
		{
			const int32 BaseSlot = Pool.WriteCursor.fetch_add(Count, std::memory_order_relaxed);
			const int64 EndSlot = static_cast<int64>(BaseSlot) + static_cast<int64>(Count);
			if (BaseSlot < 0 || EndSlot > Pool.Storage.Num())
			{
				Pool.bOverflowed.store(true, std::memory_order_relaxed);
				return INDEX_NONE;
			}
			return BaseSlot;
		});
	}

	FORCEINLINE void WriteLineSlot(FLinePool& Pool, const int32 Slot, const FVector& Start, const FVector& End, const float Thickness, const uint32 PackedColor)
	{
		Pool.Storage[Slot] = FGpuLine{
			FVector3f(Start),
			Thickness,
			FVector3f(End),
			PackedColor
		};
	}

	FORCEINLINE void WriteTriangleSlot(FTrianglePool& Pool, const int32 Slot, const FVector& V0, const FVector& V1, const FVector& V2, const uint32 PackedColor)
	{
		Pool.Storage[Slot] = FGpuTriangle{
			FVector3f(V0),
			PackedColor,
			FVector3f(V1),
			0u,
			FVector3f(V2),
			0u
		};
	}
}

//------------------------------------------------------------------------------------------
// Public API

namespace UE::DebugDraw
{
#if UE_DEBUG_RENDERING_ENABLED

	void Line(const FVector& Start, const FVector& End, const FColor& Color, const float Thickness, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;

		if (!IsEnabled())
		{
			return;
		}

		const FLineSubmission Sub = ResolveLineSubmission(Color, Depth);
		const int32 Slot = ReserveLineSlots(*Sub.Pool, 1);
		if (Slot != INDEX_NONE)
		{
			WriteLineSlot(*Sub.Pool, Slot, Start, End, Thickness, Sub.PackedColor);
		}
	}

	void Box(const FVector& Center, const FVector& Extent, const FQuat& Rotation, const FColor& Color, const float Thickness, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;

		if (!IsEnabled())
		{
			return;
		}

		// 8 corners in local space.
		const FVector LocalCorners[8] = {
			FVector(-Extent.X, -Extent.Y, -Extent.Z),
			FVector(Extent.X, -Extent.Y, -Extent.Z),
			FVector(Extent.X, Extent.Y, -Extent.Z),
			FVector(-Extent.X, Extent.Y, -Extent.Z),
			FVector(-Extent.X, -Extent.Y, Extent.Z),
			FVector(Extent.X, -Extent.Y, Extent.Z),
			FVector(Extent.X, Extent.Y, Extent.Z),
			FVector(-Extent.X, Extent.Y, Extent.Z),
		};

		// Build a single rotation+translation matrix and TransformPosition each local corner.
		// Cheaper than 8x FQuat::RotateVector (each ~15 mul + 12 add) and SIMD-friendly for the compiler to auto-vectorize the 8-iteration loop.
		const FMatrix LocalToWorld = FQuatRotationTranslationMatrix(Rotation, Center);
		FVector WorldCorners[8];
		for (int32 i = 0; i < 8; ++i)
		{
			WorldCorners[i] = LocalToWorld.TransformPosition(LocalCorners[i]);
		}

		// 12 edges: 4 bottom, 4 top, 4 verticals.
		static constexpr int32 Edges[BoxEdgeCount][2] = {
			{0, 1}, {1, 2}, {2, 3}, {3, 0},
			{4, 5}, {5, 6}, {6, 7}, {7, 4},
			{0, 4}, {1, 5}, {2, 6}, {3, 7},
		};
		static_assert(UE_ARRAY_COUNT(Edges) == BoxEdgeCount, "Box edge table size must match BoxEdgeCount.");

		// Resolve overrides + routing once for the whole shape, then a single batched reservation.
		const FLineSubmission Sub = ResolveLineSubmission(Color, Depth);
		const int32 BaseSlot = ReserveLineSlots(*Sub.Pool, BoxEdgeCount);
		if (BaseSlot == INDEX_NONE)
		{
			return;
		}
		for (int32 i = 0; i < BoxEdgeCount; ++i)
		{
			WriteLineSlot(*Sub.Pool, BaseSlot + i, WorldCorners[Edges[i][0]], WorldCorners[Edges[i][1]], Thickness, Sub.PackedColor);
		}
	}

	// Note: Circle, SolidCircle, and SolidSphere/SolidCylinder/SolidCapsule/SolidCone scale their segment counts via ScaleSegments() at the entry of their bodies.
	// The wireframe Sphere / Cylinder / Cone / Capsule already do the same.
	// Box is unaffected (12 fixed edges).
	void Sphere(const FVector& Center, const float Radius, const int32 Segments, const FColor& Color, const float Thickness, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;

		if (!IsEnabled())
		{
			return;
		}

		const int32 NumSegments = ScaleSegments(Segments, MinCircleSides);

		// Resolve once + reserve one line per segment for each of three great circles (XY, XZ, YZ).
		const FLineSubmission Sub = ResolveLineSubmission(Color, Depth);
		const int32 NumLines = NumSegments * SphereGreatCircleCount;
		const int32 BaseSlot = ReserveLineSlots(*Sub.Pool, NumLines);
		if (BaseSlot == INDEX_NONE)
		{
			return;
		}

		const TConstArrayView<FVector2f> Ring = GetUnitCircleTable(NumSegments);

		FVector PrevXY(Center.X + Radius, Center.Y, Center.Z);
		FVector PrevXZ(Center.X + Radius, Center.Y, Center.Z);
		FVector PrevYZ(Center.X, Center.Y + Radius, Center.Z);

		int32 Slot = BaseSlot;
		for (int32 i = 1; i <= NumSegments; ++i)
		{
			const float C = Ring[i].X;
			const float S = Ring[i].Y;

			const FVector CurXY(Center.X + Radius * C, Center.Y + Radius * S, Center.Z);
			const FVector CurXZ(Center.X + Radius * C, Center.Y, Center.Z + Radius * S);
			const FVector CurYZ(Center.X, Center.Y + Radius * C, Center.Z + Radius * S);

			WriteLineSlot(*Sub.Pool, Slot++, PrevXY, CurXY, Thickness, Sub.PackedColor);
			WriteLineSlot(*Sub.Pool, Slot++, PrevXZ, CurXZ, Thickness, Sub.PackedColor);
			WriteLineSlot(*Sub.Pool, Slot++, PrevYZ, CurYZ, Thickness, Sub.PackedColor);

			PrevXY = CurXY;
			PrevXZ = CurXZ;
			PrevYZ = CurYZ;
		}
	}

	namespace Private
	{
		// Helpers used by Capsule and Circle.
		// Each writes its lines into a pre-reserved slot range in Sub.Pool, advancing OutSlot in place.
		// Caller is responsible for reserving at least the matching number of slots (NumSides for AddCircle, NumSides/2 for AddHalfCircle)
		// and for ensuring Sub.PackedColor + Thickness are correct.
		FORCEINLINE void AddCircleBatched(const FLineSubmission& Sub, int32& InOutSlot, const FVector& Base, const FVector& X, const FVector& Y, const float Radius, int32 NumSides, const float Thickness)
		{
			using namespace UE::DebugDraw::Private;
			NumSides = FMath::Max(NumSides, MinHalfCircleSides);
			const TConstArrayView<FVector2f> Ring = GetUnitCircleTable(NumSides);
			const FVector XScaled = X * Radius;
			const FVector YScaled = Y * Radius;
			FVector LastVertex = Base + XScaled;
			for (int32 i = 0; i < NumSides; ++i)
			{
				const FVector Vertex = Base + XScaled * Ring[i + 1].X + YScaled * Ring[i + 1].Y;
				WriteLineSlot(*Sub.Pool, InOutSlot++, LastVertex, Vertex, Thickness, Sub.PackedColor);
				LastVertex = Vertex;
			}
		}

		FORCEINLINE void AddHalfCircleBatched(const FLineSubmission& Sub, int32& InOutSlot, const FVector& Base, const FVector& X, const FVector& Y, const float Radius, int32 NumSides, const float Thickness)
		{
			using namespace UE::DebugDraw::Private;
			NumSides = FMath::Max(NumSides, MinHalfCircleSides);
			const TConstArrayView<FVector2f> Ring = GetUnitCircleTable(NumSides);
			const FVector XScaled = X * Radius;
			const FVector YScaled = Y * Radius;
			FVector LastVertex = Base + XScaled;
			const int32 HalfSides = NumSides / 2;
			for (int32 i = 0; i < HalfSides; ++i)
			{
				const FVector Vertex = Base + XScaled * Ring[i + 1].X + YScaled * Ring[i + 1].Y;
				WriteLineSlot(*Sub.Pool, InOutSlot++, LastVertex, Vertex, Thickness, Sub.PackedColor);
				LastVertex = Vertex;
			}
		}
	}

	void Arrow(const FVector& Start, const FVector& End, const float ArrowSize, const FColor& Color, const float Thickness, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		FVector Dir = (End - Start);
		// Skip degenerate input: Start==End leaves Dir zero, which would feed a zero-column basis to FindBestAxisVectors and produce a head with NaN/garbage extents.
		if (!Dir.Normalize())
		{
			return;
		}
		FVector Up(0, 0, 1);
		FVector Right = Dir ^ Up;
		if (!Right.IsNormalized())
		{
			Dir.FindBestAxisVectors(Up, Right);
		}
		const FVector Origin = FVector::ZeroVector;
		FMatrix TM;
		TM.SetAxes(&Dir, &Right, &Up, &Origin);

		// Head extents = sqrt(ArrowSize), matching DrawDebugDirectionalArrow / ULineBatchComponent::DrawDirectionalArrow.
		// Existing RewindDebugger / VLog callers tune ArrowSize against this convention - producers know to pass area-like values and expect a length-like head.
		// FDebugRenderSceneProxy::FArrowLine uses raw ArrowSize instead, so the actor-based VLog path renders larger heads for the same Mag.
		// That mismatch is accepted as a known difference between the two render paths.
		const float ArrowSqrt = FMath::Sqrt(ArrowSize);
		const FVector HeadA = End + TM.TransformPosition(FVector(-ArrowSqrt, ArrowSqrt, 0));
		const FVector HeadB = End + TM.TransformPosition(FVector(-ArrowSqrt, -ArrowSqrt, 0));

		const FLineSubmission Sub = ResolveLineSubmission(Color, Depth);
		const int32 BaseSlot = ReserveLineSlots(*Sub.Pool, 3);
		if (BaseSlot == INDEX_NONE)
		{
			return;
		}
		WriteLineSlot(*Sub.Pool, BaseSlot + 0, Start, End, Thickness, Sub.PackedColor);
		WriteLineSlot(*Sub.Pool, BaseSlot + 1, End, HeadA, Thickness, Sub.PackedColor);
		WriteLineSlot(*Sub.Pool, BaseSlot + 2, End, HeadB, Thickness, Sub.PackedColor);
	}

	void CoordinateSystem(const FVector& Location, const FRotator& Rotation, const float Scale, const float Thickness, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		const FRotationMatrix R(Rotation);
		const FVector X = R.GetScaledAxis(EAxis::X);
		const FVector Y = R.GetScaledAxis(EAxis::Y);
		const FVector Z = R.GetScaledAxis(EAxis::Z);

		// Each axis is its own color so we can't share a single submission.
		// Three scalar resolves + three single-slot reservations is still 3x cheaper than calling Line() since each Line() also re-resolves.
		Line(Location, Location + X * Scale, FColor::Red, Thickness, Depth);
		Line(Location, Location + Y * Scale, FColor::Green, Thickness, Depth);
		Line(Location, Location + Z * Scale, FColor::Blue, Thickness, Depth);
	}

	void Crosshairs(const FVector& Location, const FRotator& Rotation, const float Scale, const FColor& Color, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		const FRotationMatrix R(Rotation);
		const FVector X = 0.5f * R.GetScaledAxis(EAxis::X);
		const FVector Y = 0.5f * R.GetScaledAxis(EAxis::Y);
		const FVector Z = 0.5f * R.GetScaledAxis(EAxis::Z);

		const FLineSubmission Sub = ResolveLineSubmission(Color, Depth);
		const int32 BaseSlot = ReserveLineSlots(*Sub.Pool, PointAxisCount);
		if (BaseSlot == INDEX_NONE)
		{
			return;
		}
		WriteLineSlot(*Sub.Pool, BaseSlot + 0, Location - X * Scale, Location + X * Scale, HairlineThickness, Sub.PackedColor);
		WriteLineSlot(*Sub.Pool, BaseSlot + 1, Location - Y * Scale, Location + Y * Scale, HairlineThickness, Sub.PackedColor);
		WriteLineSlot(*Sub.Pool, BaseSlot + 2, Location - Z * Scale, Location + Z * Scale, HairlineThickness, Sub.PackedColor);
	}

	void Capsule(const FVector& Center, const float HalfHeight, const float Radius, const FQuat& Rotation, const FColor& Color, const float Thickness, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		const int32 DrawCollisionSides = ScaleSegments(DefaultCapsuleSides, MinCircleSides);
		const FMatrix Axes = FQuatRotationTranslationMatrix(Rotation, FVector::ZeroVector);
		const FVector XAxis = Axes.GetScaledAxis(EAxis::X);
		const FVector YAxis = Axes.GetScaledAxis(EAxis::Y);
		const FVector ZAxis = Axes.GetScaledAxis(EAxis::Z);

		const float HalfAxis = FMath::Max<float>(HalfHeight - Radius, 1.f);
		const FVector TopEnd = Center + HalfAxis * ZAxis;
		const FVector BottomEnd = Center - HalfAxis * ZAxis;

		// Single batched reservation for all sub-shapes:
		//   2 full circles (top, bottom)            : 2 * Sides
		//   4 half circles (top YZ, top XZ, bot YZ, bot XZ): 4 * (Sides / 2)
		//   4 vertical lines (cyl wall)             : 4
		const int32 Sides = FMath::Max(DrawCollisionSides, MinHalfCircleSides);
		const int32 NumLines = (Sides * 2) + ((Sides / 2) * 4) + 4;

		FLineSubmission Sub = ResolveLineSubmission(Color, Depth);
		const int32 BaseSlot = ReserveLineSlots(*Sub.Pool, NumLines);
		if (BaseSlot == INDEX_NONE)
		{
			return;
		}
		int32 Slot = BaseSlot;

		AddCircleBatched(Sub, Slot, TopEnd,    XAxis, YAxis, Radius, Sides, Thickness);
		AddCircleBatched(Sub, Slot, BottomEnd, XAxis, YAxis, Radius, Sides, Thickness);

		AddHalfCircleBatched(Sub, Slot, TopEnd, YAxis, ZAxis, Radius, Sides, Thickness);
		AddHalfCircleBatched(Sub, Slot, TopEnd, XAxis, ZAxis, Radius, Sides, Thickness);

		const FVector NegZAxis = -ZAxis;
		AddHalfCircleBatched(Sub, Slot, BottomEnd, YAxis, NegZAxis, Radius, Sides, Thickness);
		AddHalfCircleBatched(Sub, Slot, BottomEnd, XAxis, NegZAxis, Radius, Sides, Thickness);

		WriteLineSlot(*Sub.Pool, Slot++, TopEnd + Radius * XAxis, BottomEnd + Radius * XAxis, Thickness, Sub.PackedColor);
		WriteLineSlot(*Sub.Pool, Slot++, TopEnd - Radius * XAxis, BottomEnd - Radius * XAxis, Thickness, Sub.PackedColor);
		WriteLineSlot(*Sub.Pool, Slot++, TopEnd + Radius * YAxis, BottomEnd + Radius * YAxis, Thickness, Sub.PackedColor);
		WriteLineSlot(*Sub.Pool, Slot++, TopEnd - Radius * YAxis, BottomEnd - Radius * YAxis, Thickness, Sub.PackedColor);
	}

	void Cone(const FVector& Origin, const FVector& Direction, const float Length, const float AngleWidth, const float AngleHeight, int32 NumSides, const FColor& Color, const float Thickness, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		NumSides = ScaleSegments(NumSides, MinCircleSides);
		const float Angle1 = FMath::Clamp<float>(AngleHeight, UE_KINDA_SMALL_NUMBER, (UE_PI - UE_KINDA_SMALL_NUMBER));
		const float Angle2 = FMath::Clamp<float>(AngleWidth, UE_KINDA_SMALL_NUMBER, (UE_PI - UE_KINDA_SMALL_NUMBER));
		const float SinX_2 = FMath::Sin(0.5f * Angle1);
		const float SinY_2 = FMath::Sin(0.5f * Angle2);
		const float SinSqX_2 = SinX_2 * SinX_2;
		const float SinSqY_2 = SinY_2 * SinY_2;

		TArray<FVector, TInlineAllocator<64>> ConeVerts;
		ConeVerts.AddUninitialized(NumSides);

		// Thi = (2*PI / NumSides) * i; cache lookup replaces FMath::Sin(Thi) / FMath::Cos(Thi).
		const TConstArrayView<FVector2f> ThiRing = GetUnitCircleTable(NumSides);
		for (int32 i = 0; i < NumSides; ++i)
		{
			const float Phi = FMath::Atan2(ThiRing[i].Y * SinY_2, ThiRing[i].X * SinX_2);
			float SinPhi, CosPhi;
			FMath::SinCos(&SinPhi, &CosPhi, Phi);
			const float SinSqPhi = SinPhi * SinPhi;
			const float CosSqPhi = CosPhi * CosPhi;

			const float RSq = SinSqX_2 * SinSqY_2 / (SinSqX_2 * SinSqPhi + SinSqY_2 * CosSqPhi);
			const float R = FMath::Sqrt(RSq);
			const float Sqr = FMath::Sqrt(1 - RSq);
			const float Alpha = R * CosPhi;
			const float Beta = R * SinPhi;

			ConeVerts[i].X = (1 - 2 * RSq);
			ConeVerts[i].Y = 2 * Sqr * Alpha;
			ConeVerts[i].Z = 2 * Sqr * Beta;
		}

		FVector YAxis, ZAxis;
		const FVector DirectionNorm = Direction.GetSafeNormal();
		DirectionNorm.FindBestAxisVectors(YAxis, ZAxis);
		const FMatrix ConeToWorld = FScaleMatrix(FVector(Length)) * FMatrix(DirectionNorm, YAxis, ZAxis, Origin);
		const FVector Apex = ConeToWorld.GetOrigin();

		// 2*N apex-to-rim + rim segments.
		// Single batched reservation.
		const int32 NumLines = NumSides * 2;
		const FLineSubmission Sub = ResolveLineSubmission(Color, Depth);
		const int32 BaseSlot = ReserveLineSlots(*Sub.Pool, NumLines);
		if (BaseSlot == INDEX_NONE)
		{
			return;
		}

		FVector CurrentPoint = FVector::ZeroVector;
		FVector PrevPoint = FVector::ZeroVector;
		FVector FirstPoint = FVector::ZeroVector;
		int32 Slot = BaseSlot;
		for (int32 i = 0; i < NumSides; ++i)
		{
			CurrentPoint = ConeToWorld.TransformPosition(ConeVerts[i]);
			WriteLineSlot(*Sub.Pool, Slot++, Apex, CurrentPoint, Thickness, Sub.PackedColor);

			if (i > 0)
			{
				WriteLineSlot(*Sub.Pool, Slot++, PrevPoint, CurrentPoint, Thickness, Sub.PackedColor);
			}
			else
			{
				FirstPoint = CurrentPoint;
			}
			PrevPoint = CurrentPoint;
		}
		WriteLineSlot(*Sub.Pool, Slot, CurrentPoint, FirstPoint, Thickness, Sub.PackedColor);
	}

	void Cylinder(const FVector& Start, const FVector& End, const float Radius, int32 Segments, const FColor& Color, const float Thickness, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		Segments = ScaleSegments(Segments, MinCircleSides);

		FVector Axis = (End - Start).GetSafeNormal();
		if (Axis.IsZero())
		{
			Axis = FVector(0.f, 0.f, 1.f);
		}

		FVector Perp1, Perp2;
		Axis.FindBestAxisVectors(Perp1, Perp2);

		// 3 lines per segment: vertical, bottom arc, top arc.
		const int32 NumLines = Segments * 3;
		const FLineSubmission Sub = ResolveLineSubmission(Color, Depth);
		const int32 BaseSlot = ReserveLineSlots(*Sub.Pool, NumLines);
		if (BaseSlot == INDEX_NONE)
		{
			return;
		}

		// Cached unit-circle table replaces per-iteration FMath::SinCos in the hot ring loop.
		// Hoist Perp1 * Radius / Perp2 * Radius out of the loop so each segment is just two FVector muls + adds.
		const TConstArrayView<FVector2f> Ring = GetUnitCircleTable(Segments);
		const FVector Perp1Scaled = Perp1 * Radius;
		const FVector Perp2Scaled = Perp2 * Radius;
		FVector P1 = Start + Perp1Scaled;
		FVector P3 = End + Perp1Scaled;
		int32 Slot = BaseSlot;
		for (int32 i = 0; i < Segments; ++i)
		{
			const FVector R2 = Perp1Scaled * Ring[i + 1].X + Perp2Scaled * Ring[i + 1].Y;
			const FVector P2 = Start + R2;
			const FVector P4 = End + R2;

			WriteLineSlot(*Sub.Pool, Slot++, P2, P4, Thickness, Sub.PackedColor); // vertical
			WriteLineSlot(*Sub.Pool, Slot++, P1, P2, Thickness, Sub.PackedColor); // bottom arc
			WriteLineSlot(*Sub.Pool, Slot++, P3, P4, Thickness, Sub.PackedColor); // top arc

			P1 = P2;
			P3 = P4;
		}
	}

	void Circle(const FVector& Center, const FVector& UpAxis, const float Radius, const int32 NumSides, const FColor& Color, const float Thickness, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		const int32 ScaledSides = ScaleSegments(NumSides, MinCircleSides);
		FVector AxisZ = UpAxis.GetSafeNormal();
		if (AxisZ.IsNearlyZero())
		{
			AxisZ = FVector::UpVector;
		}
		FVector AxisX, AxisY;
		AxisZ.FindBestAxisVectors(AxisX, AxisY);

		const int32 Sides = FMath::Max(ScaledSides, MinHalfCircleSides);
		FLineSubmission Sub = ResolveLineSubmission(Color, Depth);
		const int32 BaseSlot = ReserveLineSlots(*Sub.Pool, Sides);
		if (BaseSlot == INDEX_NONE)
		{
			return;
		}
		int32 Slot = BaseSlot;
		AddCircleBatched(Sub, Slot, Center, AxisX, AxisY, Radius, Sides, Thickness);
	}

	void Point(const FVector& Position, const float Size, const FColor& Color, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		const float Half = Size * 0.5f;
		const FLineSubmission Sub = ResolveLineSubmission(Color, Depth);
		const int32 BaseSlot = ReserveLineSlots(*Sub.Pool, PointAxisCount);
		if (BaseSlot == INDEX_NONE)
		{
			return;
		}
		WriteLineSlot(*Sub.Pool, BaseSlot + 0, Position - FVector(Half, 0, 0), Position + FVector(Half, 0, 0), HairlineThickness, Sub.PackedColor);
		WriteLineSlot(*Sub.Pool, BaseSlot + 1, Position - FVector(0, Half, 0), Position + FVector(0, Half, 0), HairlineThickness, Sub.PackedColor);
		WriteLineSlot(*Sub.Pool, BaseSlot + 2, Position - FVector(0, 0, Half), Position + FVector(0, 0, Half), HairlineThickness, Sub.PackedColor);
	}

	void Triangle(const FVector& V0, const FVector& V1, const FVector& V2, const FColor& Color, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;

		if (!IsEnabled())
		{
			return;
		}

		const FTriangleSubmission Sub = ResolveTriangleSubmission(Color, Depth);
		const int32 Slot = ReserveTriangleSlots(*Sub.Pool, 1);
		if (Slot != INDEX_NONE)
		{
			WriteTriangleSlot(*Sub.Pool, Slot, V0, V1, V2, Sub.PackedColor);
		}
	}

	void Mesh(const TArrayView<const FVector> Verts, const TArrayView<const int32> Indices, const FColor& Color, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		const int32 NumTris = Indices.Num() / TriangleIndexStride;
		if (NumTris <= 0)
		{
			return;
		}

		const FTriangleSubmission Sub = ResolveTriangleSubmission(Color, Depth);
		const int32 BaseSlot = ReserveTriangleSlots(*Sub.Pool, NumTris);
		if (BaseSlot == INDEX_NONE)
		{
			return;
		}

		// Invalid triangles fill their slot with a degenerate (zero-area) triangle so the rasterizer drops them cheaply.
		// Avoids a pre-pass to count valid triangles.
		const int32 VertCount = Verts.Num();
		for (int32 t = 0; t < NumTris; ++t)
		{
			const int32 i = t * TriangleIndexStride;
			const int32 Ia = Indices[i];
			const int32 Ib = Indices[i + 1];
			const int32 Ic = Indices[i + 2];
			if (Ia < 0 || Ia >= VertCount || Ib < 0 || Ib >= VertCount || Ic < 0 || Ic >= VertCount)
			{
				WriteTriangleSlot(*Sub.Pool, BaseSlot + t, FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector, Sub.PackedColor);
				continue;
			}
			WriteTriangleSlot(*Sub.Pool, BaseSlot + t, Verts[Ia], Verts[Ib], Verts[Ic], Sub.PackedColor);
		}
	}

	void MeshDoubleSided(const TArrayView<const FVector> Verts, const TArrayView<const int32> Indices, const FColor& Color, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		const int32 NumTris = Indices.Num() / TriangleIndexStride;
		if (NumTris <= 0)
		{
			return;
		}

		// Front face as submitted, then a second triangle with reversed winding so the surface is rasterized regardless of which side the camera views from.
		// WD-Translucent culls back faces (CM_CW); without the second emission, wrong-wound user triangles disappear from the unintended viewing side.
		const FTriangleSubmission Sub = ResolveTriangleSubmission(Color, Depth);
		const int32 BaseSlot = ReserveTriangleSlots(*Sub.Pool, NumTris * 2);
		if (BaseSlot == INDEX_NONE)
		{
			return;
		}

		const int32 VertCount = Verts.Num();
		for (int32 t = 0; t < NumTris; ++t)
		{
			const int32 i = t * TriangleIndexStride;
			const int32 Ia = Indices[i];
			const int32 Ib = Indices[i + 1];
			const int32 Ic = Indices[i + 2];
			const int32 SlotFront = BaseSlot + t * 2;
			const int32 SlotBack = SlotFront + 1;
			if (Ia < 0 || Ia >= VertCount || Ib < 0 || Ib >= VertCount || Ic < 0 || Ic >= VertCount)
			{
				WriteTriangleSlot(*Sub.Pool, SlotFront, FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector, Sub.PackedColor);
				WriteTriangleSlot(*Sub.Pool, SlotBack, FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector, Sub.PackedColor);
				continue;
			}
			WriteTriangleSlot(*Sub.Pool, SlotFront, Verts[Ia], Verts[Ib], Verts[Ic], Sub.PackedColor);
			WriteTriangleSlot(*Sub.Pool, SlotBack, Verts[Ia], Verts[Ic], Verts[Ib], Sub.PackedColor);
		}
	}

	void SolidBox(const FVector& Center, const FVector& Extent, const FQuat& Rotation, const FColor& Color, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		// 8 corners in local space, then rotated + translated into world via a single matrix (cheaper than 8x FQuat::RotateVector and SIMD-friendly for the inner loop).
		const FVector LocalCorners[8] = {
			FVector(-Extent.X, -Extent.Y, -Extent.Z),
			FVector(Extent.X, -Extent.Y, -Extent.Z),
			FVector(Extent.X, Extent.Y, -Extent.Z),
			FVector(-Extent.X, Extent.Y, -Extent.Z),
			FVector(-Extent.X, -Extent.Y, Extent.Z),
			FVector(Extent.X, -Extent.Y, Extent.Z),
			FVector(Extent.X, Extent.Y, Extent.Z),
			FVector(-Extent.X, Extent.Y, Extent.Z),
		};
		const FMatrix LocalToWorld = FQuatRotationTranslationMatrix(Rotation, Center);
		FVector C[8];
		for (int32 i = 0; i < 8; ++i)
		{
			C[i] = LocalToWorld.TransformPosition(LocalCorners[i]);
		}

		// Two triangles per face, six faces, 12 triangles total.
		// Single-sided: under WD-Translucent CM_CW back-face culling, faces are visible only from outside the box.
		// Inside-camera is not a supported viewing case; the small visual win was not worth the 2x triangle cost.
		// Triangle vertex indices (a,b,c) per slot, in the order produced before:
		//   bottom:  (0,1,2) (0,2,3)  top: (4,6,5) (4,7,6)  front: (0,5,1) (0,4,5)
		//   back:    (2,7,3) (2,6,7)  right: (1,6,2) (1,5,6)  left:  (3,4,0) (3,7,4)
		static constexpr int32 TriIndices[BoxTriangleCount][3] = {
			{0, 1, 2}, {0, 2, 3},
			{4, 6, 5}, {4, 7, 6},
			{0, 5, 1}, {0, 4, 5},
			{2, 7, 3}, {2, 6, 7},
			{1, 6, 2}, {1, 5, 6},
			{3, 4, 0}, {3, 7, 4},
		};
		static_assert(UE_ARRAY_COUNT(TriIndices) == BoxTriangleCount, "SolidBox triangle table size must match BoxTriangleCount.");
		const FTriangleSubmission TriSub = ResolveTriangleSubmission(Color, Depth);
		const int32 TriBaseSlot = ReserveTriangleSlots(*TriSub.Pool, BoxTriangleCount);
		if (TriBaseSlot != INDEX_NONE)
		{
			for (int32 i = 0; i < BoxTriangleCount; ++i)
			{
				WriteTriangleSlot(*TriSub.Pool, TriBaseSlot + i, C[TriIndices[i][0]], C[TriIndices[i][1]], C[TriIndices[i][2]], TriSub.PackedColor);
			}
		}

		// Overlay the 12 edge lines so the outline stays readable even when the fill is faded.
		// Outline alpha is forced to 255 to match ULineBatchComponent's DrawWireBox behavior.
		// Gated by UE.DebugDraw.SolidOutline.
		if (GSolidOutline != 0)
		{
			static constexpr int32 Edges[BoxEdgeCount][2] = {
				{0, 1}, {1, 2}, {2, 3}, {3, 0},
				{4, 5}, {5, 6}, {6, 7}, {7, 4},
				{0, 4}, {1, 5}, {2, 6}, {3, 7},
			};
			FColor OutlineColor = Color;
			OutlineColor.A = OpaqueAlpha;
			const FLineSubmission LineSub = ResolveLineSubmission(OutlineColor, Depth);
			const int32 LineBaseSlot = ReserveLineSlots(*LineSub.Pool, BoxEdgeCount);
			if (LineBaseSlot != INDEX_NONE)
			{
				for (int32 i = 0; i < BoxEdgeCount; ++i)
				{
					WriteLineSlot(*LineSub.Pool, LineBaseSlot + i, C[Edges[i][0]], C[Edges[i][1]], HairlineThickness, LineSub.PackedColor);
				}
			}
		}
	}

	void SolidSphere(const FVector& Center, const float Radius, const int32 Segments, const FColor& Color, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		// UV sphere parameterization: longitude [0, 2*PI) split into NumLon slices, latitude [0, PI] (north pole to south pole) split into NumLat bands.
		// Each (lat, lon) cell emits 2 outward-facing triangles.
		// Pole bands degenerate (one edge collapses to the pole point) but that produces zero-area triangles which the rasterizer drops cheaply
		// - simpler than fan-handling the poles.
		const int32 NumLon = ScaleSegments(Segments, MinCircleSides);
		const int32 NumLat = ScaleSegments(Segments / 2, MinSphereLatBands);

		// Cached unit-circle tables replace per-frame trig.
		// PhiRing covers the full longitude circle (2*PI / NumLon step).
		// ThetaRing covers latitudes [0, PI] - encoded by treating (2 * NumLat) as the segment count so theta_i = (2*PI / (2 * NumLat)) * i = PI * i / NumLat.
		const TConstArrayView<FVector2f> PhiRing = GetUnitCircleTable(NumLon);
		const TConstArrayView<FVector2f> ThetaRing = GetUnitCircleTable(2 * NumLat);

		// 2 triangles per cell, NumLat * NumLon cells.
		// Single batched reservation.
		// Single-sided: under WD-Translucent CM_CW back-face culling the sphere is visible only from outside.
		// Inside-camera is not a supported viewing case for this debug pipeline.
		const int32 NumTris = NumLat * NumLon * 2;
		const FTriangleSubmission Sub = ResolveTriangleSubmission(Color, Depth);
		const int32 BaseSlot = ReserveTriangleSlots(*Sub.Pool, NumTris);
		if (BaseSlot != INDEX_NONE)
		{
			int32 Slot = BaseSlot;

			for (int32 LatIdx = 0; LatIdx < NumLat; ++LatIdx)
			{
				const float CosT1 = ThetaRing[LatIdx].X;
				const float SinT1 = ThetaRing[LatIdx].Y;
				const float CosT2 = ThetaRing[LatIdx + 1].X;
				const float SinT2 = ThetaRing[LatIdx + 1].Y;

				for (int32 LonIdx = 0; LonIdx < NumLon; ++LonIdx)
				{
					const float CosP1 = PhiRing[LonIdx].X;
					const float SinP1 = PhiRing[LonIdx].Y;
					const float CosP2 = PhiRing[LonIdx + 1].X;
					const float SinP2 = PhiRing[LonIdx + 1].Y;

					const FVector V00 = Center + Radius * FVector(SinT1 * CosP1, SinT1 * SinP1, CosT1);
					const FVector V01 = Center + Radius * FVector(SinT1 * CosP2, SinT1 * SinP2, CosT1);
					const FVector V10 = Center + Radius * FVector(SinT2 * CosP1, SinT2 * SinP1, CosT2);
					const FVector V11 = Center + Radius * FVector(SinT2 * CosP2, SinT2 * SinP2, CosT2);

					// CCW from outside (normal = (P - Center) / Radius).
					WriteTriangleSlot(*Sub.Pool, Slot++, V00, V01, V11, Sub.PackedColor);
					WriteTriangleSlot(*Sub.Pool, Slot++, V00, V11, V10, Sub.PackedColor);
				}
			}
		}

		// Outline = three orthogonal great circles, alpha clamped opaque to match SolidBox semantics.
		// Gated by UE.DebugDraw.SolidOutline.
		// Pass the original `Segments` (not scaled NumLon) so that Sphere() applies SegmentMultiplier exactly once, matching the fill segment count.
		if (GSolidOutline != 0)
		{
			FColor OutlineColor = Color;
			OutlineColor.A = OpaqueAlpha;
			Sphere(Center, Radius, Segments, OutlineColor, HairlineThickness, Depth);
		}
	}

	void SolidCylinder(const FVector& Start, const FVector& End, const float Radius, const int32 Segments, const FColor& Color, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		const int32 NumSegments = ScaleSegments(Segments, MinCircleSides);

		FVector Axis = (End - Start).GetSafeNormal();
		if (Axis.IsZero())
		{
			Axis = FVector(0.f, 0.f, 1.f);
		}
		FVector Perp1, Perp2;
		Axis.FindBestAxisVectors(Perp1, Perp2);

		// 4 triangles per segment: 2 wall + 1 end cap + 1 start cap.
		// Single batched reservation.
		// Single-sided: under WD-Translucent CM_CW back-face culling the cylinder is visible only from outside.
		// Inside-camera is not a supported viewing case.
		const int32 NumTris = NumSegments * 4;
		const FTriangleSubmission Sub = ResolveTriangleSubmission(Color, Depth);
		const int32 BaseSlot = ReserveTriangleSlots(*Sub.Pool, NumTris);
		if (BaseSlot != INDEX_NONE)
		{
			int32 Slot = BaseSlot;

			// Cached unit-circle table replaces per-iteration FMath::SinCos.
			// Hoist Perp1 * Radius / Perp2 * Radius out of the loop.
			const TConstArrayView<FVector2f> Ring = GetUnitCircleTable(NumSegments);
			const FVector Perp1Scaled = Perp1 * Radius;
			const FVector Perp2Scaled = Perp2 * Radius;
			FVector R1 = Perp1Scaled; // Ring[0] = (1, 0).

			for (int32 i = 0; i < NumSegments; ++i)
			{
				const FVector R2 = Perp1Scaled * Ring[i + 1].X + Perp2Scaled * Ring[i + 1].Y;

				const FVector S1 = Start + R1, S2 = Start + R2;
				const FVector E1 = End + R1, E2 = End + R2;

				// Wall: 2 triangles per quad.
				// Wound so the right-hand-rule cross of (V1-V0, V2-V0) points INWARD (toward the cylinder axis),
				// which under UE's CCW-front + CM_CW convention makes the triangle front-facing from outside the cylinder.
				WriteTriangleSlot(*Sub.Pool, Slot++, S1, E2, E1, Sub.PackedColor);
				WriteTriangleSlot(*Sub.Pool, Slot++, S1, S2, E2, Sub.PackedColor);
				// End-side cap: triangle fan from End.
				// Normal points along +Axis.
				WriteTriangleSlot(*Sub.Pool, Slot++, End, E1, E2, Sub.PackedColor);
				// Start-side cap: triangle fan from Start.
				// Normal points along -Axis (winding flipped).
				WriteTriangleSlot(*Sub.Pool, Slot++, Start, S2, S1, Sub.PackedColor);

				R1 = R2;
			}
		}

		// Gated by UE.DebugDraw.SolidOutline.
		// Pass the original `Segments` so Cylinder() applies SegmentMultiplier exactly once.
		if (GSolidOutline != 0)
		{
			FColor OutlineColor = Color;
			OutlineColor.A = OpaqueAlpha;
			Cylinder(Start, End, Radius, Segments, OutlineColor, HairlineThickness, Depth);
		}
	}

	void SolidCapsule(const FVector& Center, const float HalfHeight, const float Radius, const FQuat& Rotation, const FColor& Color, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		// Match the wireframe Capsule's segment count for visual consistency between fill and outline.
		// Both scale uniformly with UE.DebugDraw.SegmentMultiplier.
		const int32 NumSides = ScaleSegments(DefaultCapsuleSides, MinCircleSides);
		const int32 NumLat = ScaleSegments(DefaultCapsuleSides / 2, MinSphereLatBands); // Latitudes per hemisphere.

		const FMatrix Axes = FQuatRotationTranslationMatrix(Rotation, FVector::ZeroVector);
		const FVector AxisX = Axes.GetScaledAxis(EAxis::X);
		const FVector AxisY = Axes.GetScaledAxis(EAxis::Y);
		const FVector AxisZ = Axes.GetScaledAxis(EAxis::Z);

		// Same convention as the wireframe Capsule (DebugDrawModule.cpp Capsule): cylinder spans from BottomEnd to TopEnd, hemispheres cap at each end with radius matching the cylinder.
		const float HalfAxis = FMath::Max<float>(HalfHeight - Radius, 1.f);
		const FVector TopEnd = Center + HalfAxis * AxisZ;
		const FVector BottomEnd = Center - HalfAxis * AxisZ;

		// Pre-compute the radial (XY-plane) ring once.
		// NumSides+1 entries so we can index LonIdx and LonIdx+1 without modulo.
		// Same ring is reused by all 3 sub-shapes (cyl wall, top hemi, bottom hemi); since each ring entry combines AxisX and AxisY by the trig pair, we cache the materialized FVector locally rather than the unit-circle (Cos, Sin) values.
		// The (Cos, Sin) pairs themselves come from the shared cache.
		const TConstArrayView<FVector2f> CapsuleRing = GetUnitCircleTable(NumSides);
		TArray<FVector, TInlineAllocator<48>> RadialRing;
		RadialRing.SetNumUninitialized(NumSides + 1);
		for (int32 LonIdx = 0; LonIdx <= NumSides; ++LonIdx)
		{
			RadialRing[LonIdx] = AxisX * CapsuleRing[LonIdx].X + AxisY * CapsuleRing[LonIdx].Y;
		}

		// Total triangle count: cyl wall (2 per side) + 2 hemispheres (NumLat * NumSides * 2 each).
		// Single-sided: under WD-Translucent CM_CW back-face culling the capsule is visible only from outside.
		// Inside-camera is not a supported viewing case.
		const int32 NumTris = (NumSides * 2) + (NumLat * NumSides * 2 * 2);
		const FTriangleSubmission Sub = ResolveTriangleSubmission(Color, Depth);
		const int32 BaseSlot = ReserveTriangleSlots(*Sub.Pool, NumTris);
		if (BaseSlot != INDEX_NONE)
		{
			int32 Slot = BaseSlot;

			// Cylinder wall.
			for (int32 i = 0; i < NumSides; ++i)
			{
				const FVector& R1 = RadialRing[i];
				const FVector& R2 = RadialRing[i + 1];
				const FVector T1 = TopEnd + Radius * R1, T2 = TopEnd + Radius * R2;
				const FVector B1 = BottomEnd + Radius * R1, B2 = BottomEnd + Radius * R2;
				WriteTriangleSlot(*Sub.Pool, Slot++, B1, T1, T2, Sub.PackedColor);
				WriteTriangleSlot(*Sub.Pool, Slot++, B1, T2, B2, Sub.PackedColor);
			}

			// Top hemisphere: latitude theta = 0 at the +AxisZ pole, PI/2 at the seam ring.
			// Point = TopEnd + Radius * (AxisZ * cos(theta) + Radial * sin(theta)).
			// theta_i = (PI/2 / NumLat) * i; encoded by treating (4 * NumLat) as the segment count so theta_i = (2*PI / (4 * NumLat)) * i = PI * i / (2 * NumLat).
			const TConstArrayView<FVector2f> ThetaRing = GetUnitCircleTable(4 * NumLat);
			for (int32 LatIdx = 0; LatIdx < NumLat; ++LatIdx)
			{
				const float CosT1 = ThetaRing[LatIdx].X;
				const float SinT1 = ThetaRing[LatIdx].Y;
				const float CosT2 = ThetaRing[LatIdx + 1].X;
				const float SinT2 = ThetaRing[LatIdx + 1].Y;

				for (int32 LonIdx = 0; LonIdx < NumSides; ++LonIdx)
				{
					const FVector& R1 = RadialRing[LonIdx];
					const FVector& R2 = RadialRing[LonIdx + 1];
					const FVector V00 = TopEnd + Radius * (AxisZ * CosT1 + R1 * SinT1);
					const FVector V01 = TopEnd + Radius * (AxisZ * CosT1 + R2 * SinT1);
					const FVector V10 = TopEnd + Radius * (AxisZ * CosT2 + R1 * SinT2);
					const FVector V11 = TopEnd + Radius * (AxisZ * CosT2 + R2 * SinT2);
					WriteTriangleSlot(*Sub.Pool, Slot++, V00, V01, V11, Sub.PackedColor);
					WriteTriangleSlot(*Sub.Pool, Slot++, V00, V11, V10, Sub.PackedColor);
				}
			}

			// Bottom hemisphere: pole at BottomEnd - Radius * AxisZ.
			// Winding flips relative to top.
			// Reuses the same ThetaRing (theta sweep is identical, only the sign of AxisZ flips in the position math).
			for (int32 LatIdx = 0; LatIdx < NumLat; ++LatIdx)
			{
				const float CosT1 = ThetaRing[LatIdx].X;
				const float SinT1 = ThetaRing[LatIdx].Y;
				const float CosT2 = ThetaRing[LatIdx + 1].X;
				const float SinT2 = ThetaRing[LatIdx + 1].Y;

				for (int32 LonIdx = 0; LonIdx < NumSides; ++LonIdx)
				{
					const FVector& R1 = RadialRing[LonIdx];
					const FVector& R2 = RadialRing[LonIdx + 1];
					const FVector V00 = BottomEnd + Radius * (-AxisZ * CosT1 + R1 * SinT1);
					const FVector V01 = BottomEnd + Radius * (-AxisZ * CosT1 + R2 * SinT1);
					const FVector V10 = BottomEnd + Radius * (-AxisZ * CosT2 + R1 * SinT2);
					const FVector V11 = BottomEnd + Radius * (-AxisZ * CosT2 + R2 * SinT2);
					// Reversed winding so outward normal points away from BottomEnd's hemisphere center.
					WriteTriangleSlot(*Sub.Pool, Slot++, V00, V11, V01, Sub.PackedColor);
					WriteTriangleSlot(*Sub.Pool, Slot++, V00, V10, V11, Sub.PackedColor);
				}
			}
		}

		// Gated by UE.DebugDraw.SolidOutline.
		if (GSolidOutline != 0)
		{
			FColor OutlineColor = Color;
			OutlineColor.A = OpaqueAlpha;
			Capsule(Center, HalfHeight, Radius, Rotation, OutlineColor, HairlineThickness, Depth);
		}
	}

	void SolidCone(const FVector& Origin, const FVector& Direction, const float Length, const float AngleWidth, const float AngleHeight, const int32 NumSides, const FColor& Color, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		// Same vertex parameterization as the wireframe Cone - rim points lie on a unit sphere bounded by the elliptical solid angle defined by full cone angles AngleWidth/AngleHeight; the FMath::Sin(0.5f * Angle) below halves them for the rim math.
		// Keep `NumSides` as the user-facing value; use ScaledSides for fill geometry so the outline call below can re-apply SegmentMultiplier exactly once via Cone().
		const int32 ScaledSides = ScaleSegments(NumSides, MinCircleSides);
		const float Angle1 = FMath::Clamp<float>(AngleHeight, UE_KINDA_SMALL_NUMBER, (UE_PI - UE_KINDA_SMALL_NUMBER));
		const float Angle2 = FMath::Clamp<float>(AngleWidth, UE_KINDA_SMALL_NUMBER, (UE_PI - UE_KINDA_SMALL_NUMBER));
		const float SinX_2 = FMath::Sin(0.5f * Angle1);
		const float SinY_2 = FMath::Sin(0.5f * Angle2);
		const float SinSqX_2 = SinX_2 * SinX_2;
		const float SinSqY_2 = SinY_2 * SinY_2;

		TArray<FVector, TInlineAllocator<64>> ConeVerts;
		ConeVerts.AddUninitialized(ScaledSides);

		// Thi = (2*PI / ScaledSides) * i; cache lookup replaces FMath::Sin(Thi) / FMath::Cos(Thi).
		const TConstArrayView<FVector2f> ThiRing = GetUnitCircleTable(ScaledSides);
		for (int32 i = 0; i < ScaledSides; ++i)
		{
			const float Phi = FMath::Atan2(ThiRing[i].Y * SinY_2, ThiRing[i].X * SinX_2);
			float SinPhi, CosPhi;
			FMath::SinCos(&SinPhi, &CosPhi, Phi);
			const float SinSqPhi = SinPhi * SinPhi;
			const float CosSqPhi = CosPhi * CosPhi;

			const float RSq = SinSqX_2 * SinSqY_2 / (SinSqX_2 * SinSqPhi + SinSqY_2 * CosSqPhi);
			const float R = FMath::Sqrt(RSq);
			const float Sqr = FMath::Sqrt(1 - RSq);
			const float Alpha = R * CosPhi;
			const float Beta = R * SinPhi;

			ConeVerts[i].X = (1 - 2 * RSq);
			ConeVerts[i].Y = 2 * Sqr * Alpha;
			ConeVerts[i].Z = 2 * Sqr * Beta;
		}

		FVector YAxis, ZAxis;
		const FVector DirectionNorm = Direction.GetSafeNormal();
		DirectionNorm.FindBestAxisVectors(YAxis, ZAxis);
		const FMatrix ConeToWorld = FScaleMatrix(FVector(Length)) * FMatrix(DirectionNorm, YAxis, ZAxis, Origin);
		const FVector Apex = ConeToWorld.GetOrigin();

		// Transform rim into world space; compute centroid for the base cap fan.
		// The centroid works for both circular and elliptical cones (and for the spherical-cone case where the rim is on a unit sphere arc rather than a flat plane)
		// - the cap is a triangle fan from this average point even if the underlying surface is slightly curved.
		TArray<FVector, TInlineAllocator<64>> WorldRim;
		WorldRim.AddUninitialized(ScaledSides);
		FVector RimCentroid = FVector::ZeroVector;
		for (int32 i = 0; i < ScaledSides; ++i)
		{
			WorldRim[i] = ConeToWorld.TransformPosition(ConeVerts[i]);
			RimCentroid += WorldRim[i];
		}
		RimCentroid /= static_cast<float>(ScaledSides);

		// 2 triangles per side (lateral + base cap).
		// Single-sided: under WD-Translucent CM_CW back-face culling the cone is visible only from outside.
		// Single batched reservation.
		const int32 NumTris = ScaledSides * 2;
		const FTriangleSubmission Sub = ResolveTriangleSubmission(Color, Depth);
		const int32 BaseSlot = ReserveTriangleSlots(*Sub.Pool, NumTris);
		if (BaseSlot != INDEX_NONE)
		{
			int32 Slot = BaseSlot;
			// Two triangles per slice.
			// The vertex orderings below are chosen so that under WD-Translucent CM_CW back-face culling, both faces are visible from the side a user 
			// typically inspects the cone from (lateral from outside the cone, base cap from past the rim looking back toward the apex).
			// Note that the lateral triangle and the base cap intentionally use OPPOSITE rim vertex orders: (V2, V1) for the lateral and (V1, V2) for the cap.
			// Their outward normals point in different hemispheres - radial outward for the lateral, along +Direction for the cap - and both windings need to be CCW from each face's outward side.
			// FindBestAxisVectors fixes the YAxis/ZAxis basis deterministically, so the empirical winding is stable across runs; if you change the rim parameterization,
			// re-test the cone in WD-Translucent to confirm both faces remain visible from outside.
			for (int32 i = 0; i < ScaledSides; ++i)
			{
				const FVector& V1 = WorldRim[i];
				const FVector& V2 = WorldRim[(i + 1) % ScaledSides];
				WriteTriangleSlot(*Sub.Pool, Slot++, Apex,        V2, V1, Sub.PackedColor); // Lateral surface.
				WriteTriangleSlot(*Sub.Pool, Slot++, RimCentroid, V1, V2, Sub.PackedColor); // Base cap.
			}
		}

		// Wireframe outline matching SolidBox/etc semantics: alpha clamped opaque so a translucent caller still gets a readable cone silhouette.
		// Gated by UE.DebugDraw.SolidOutline.
		// Pass the original `NumSides` (not ScaledSides) so Cone() applies SegmentMultiplier exactly once.
		if (GSolidOutline != 0)
		{
			FColor OutlineColor = Color;
			OutlineColor.A = OpaqueAlpha;
			Cone(Origin, Direction, Length, AngleWidth, AngleHeight, NumSides, OutlineColor, HairlineThickness, Depth);
		}
	}

	void SolidCircle(const FVector& Center, const FVector& UpAxis, const float Radius, const int32 NumSides, const FColor& Color, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		const int32 NumSegments = ScaleSegments(NumSides, MinSphereLatBands);

		FVector AxisZ = UpAxis.GetSafeNormal();
		if (AxisZ.IsNearlyZero())
		{
			AxisZ = FVector::UpVector;
		}
		FVector AxisX, AxisY;
		AxisZ.FindBestAxisVectors(AxisX, AxisY);

		// Triangle fan from Center.
		// CCW from +UpAxis side so the outward normal points along +UpAxis.
		// Single-sided: under WD-Translucent the back face (-UpAxis) is culled.
		// Single batched reservation.
		const FTriangleSubmission Sub = ResolveTriangleSubmission(Color, Depth);
		const int32 BaseSlot = ReserveTriangleSlots(*Sub.Pool, NumSegments);
		if (BaseSlot != INDEX_NONE)
		{
			int32 Slot = BaseSlot;
			// Cached unit-circle table replaces per-iteration FMath::SinCos.
			// Hoist AxisX * Radius / AxisY * Radius out of the loop.
			const TConstArrayView<FVector2f> Ring = GetUnitCircleTable(NumSegments);
			const FVector AxisXScaled = AxisX * Radius;
			const FVector AxisYScaled = AxisY * Radius;
			FVector Prev = Center + AxisXScaled;
			for (int32 i = 0; i < NumSegments; ++i)
			{
				const FVector Curr = Center + AxisXScaled * Ring[i + 1].X + AxisYScaled * Ring[i + 1].Y;
				WriteTriangleSlot(*Sub.Pool, Slot++, Center, Prev, Curr, Sub.PackedColor);
				Prev = Curr;
			}
		}

		// Gated by UE.DebugDraw.SolidOutline.
		// Pass the original `NumSides` so Circle() applies SegmentMultiplier exactly once, matching the fill segment count.
		if (GSolidOutline != 0)
		{
			FColor OutlineColor = Color;
			OutlineColor.A = OpaqueAlpha;
			Circle(Center, UpAxis, Radius, NumSides, OutlineColor, HairlineThickness, Depth);
		}
	}

	void Frustum(const FMatrix& FrustumToWorld, const FColor& Color, const float Thickness, const EDepthTest Depth)
	{
		using namespace UE::DebugDraw::Private;
		if (!IsEnabled())
		{
			return;
		}

		FVector Vertices[2][2][2];
		for (uint32 Z = 0; Z < 2; ++Z)
		{
			for (uint32 Y = 0; Y < 2; ++Y)
			{
				for (uint32 X = 0; X < 2; ++X)
				{
					const FVector4 Unprojected = FrustumToWorld.TransformFVector4(FVector4(
						(X ? -1.0f : 1.0f),
						(Y ? -1.0f : 1.0f),
						(Z ? 0.0f : 1.0f),
						1.0f));
					Vertices[X][Y][Z] = FVector(Unprojected) / Unprojected.W;
				}
			}
		}

		// 12 edges: 4 along Z, 4 along Y, 4 along X.
		// Single batched reservation.
		const FLineSubmission Sub = ResolveLineSubmission(Color, Depth);
		const int32 BaseSlot = ReserveLineSlots(*Sub.Pool, 12);
		if (BaseSlot != INDEX_NONE)
		{
			int32 Slot = BaseSlot;
			WriteLineSlot(*Sub.Pool, Slot++, Vertices[0][0][0], Vertices[0][0][1], Thickness, Sub.PackedColor);
			WriteLineSlot(*Sub.Pool, Slot++, Vertices[1][0][0], Vertices[1][0][1], Thickness, Sub.PackedColor);
			WriteLineSlot(*Sub.Pool, Slot++, Vertices[0][1][0], Vertices[0][1][1], Thickness, Sub.PackedColor);
			WriteLineSlot(*Sub.Pool, Slot++, Vertices[1][1][0], Vertices[1][1][1], Thickness, Sub.PackedColor);

			WriteLineSlot(*Sub.Pool, Slot++, Vertices[0][0][0], Vertices[0][1][0], Thickness, Sub.PackedColor);
			WriteLineSlot(*Sub.Pool, Slot++, Vertices[1][0][0], Vertices[1][1][0], Thickness, Sub.PackedColor);
			WriteLineSlot(*Sub.Pool, Slot++, Vertices[0][0][1], Vertices[0][1][1], Thickness, Sub.PackedColor);
			WriteLineSlot(*Sub.Pool, Slot++, Vertices[1][0][1], Vertices[1][1][1], Thickness, Sub.PackedColor);

			WriteLineSlot(*Sub.Pool, Slot++, Vertices[0][0][0], Vertices[1][0][0], Thickness, Sub.PackedColor);
			WriteLineSlot(*Sub.Pool, Slot++, Vertices[0][1][0], Vertices[1][1][0], Thickness, Sub.PackedColor);
			WriteLineSlot(*Sub.Pool, Slot++, Vertices[0][0][1], Vertices[1][0][1], Thickness, Sub.PackedColor);
			WriteLineSlot(*Sub.Pool, Slot, Vertices[0][1][1], Vertices[1][1][1], Thickness, Sub.PackedColor);
		}
	}

	void Reset()
	{
		using namespace UE::DebugDraw::Private;

		// GT-only: writers in flight (worker threads between fetch_add and slot store) would overwrite slot 0 of the next frame if we zeroed the cursor under them.
		// The public threading contract requires submissions to complete before Reset is called (engine task-graph drain at OnEndFrame provides this for in-frame work).
		check(IsInGameThread());

		// Drop any in-flight game-thread submissions for this frame across all depth tiers.
		for (int32 TierIdx = 0; TierIdx < static_cast<int32>(EPoolTier::Count); ++TierIdx)
		{
			GetLinePool(static_cast<EPoolTier>(TierIdx)).Reset();
			GetTrianglePool(static_cast<EPoolTier>(TierIdx)).Reset();
		}

		// Force the render thread to drop the previously snapshot data so the next view extension pass renders nothing.
		ENQUEUE_RENDER_COMMAND(DebugDrawReset)(
			[](FRHICommandListImmediate&)
			{
				FFrameData_RT& FrameData = GetFrameData_RT();
				for (int32 TierIdx = 0; TierIdx < static_cast<int32>(EPoolTier::Count); ++TierIdx)
				{
					FrameData.Lines[TierIdx].Reset();
					FrameData.Triangles[TierIdx].Reset();
				}
			});
	}

#endif // UE_DEBUG_RENDERING_ENABLED
}

//------------------------------------------------------------------------------------------
// Module lifecycle.
// Inlined into RewindDebuggerVLog: FRewindDebuggerVLogModule::StartupModule calls UE::DebugDraw::Private::Startup(), and ShutdownModule calls Shutdown().
// The module itself holds no DebugDraw state.

namespace UE::DebugDraw::Private
{
	static TSharedPtr<FDebugDrawViewExtension, ESPMode::ThreadSafe> GDebugDrawViewExtension;
	static FDelegateHandle GPostEngineInitHandle;
	static FDelegateHandle GEndFrameHandle;

	static void OnPostEngineInit()
	{
		GDebugDrawViewExtension = FSceneViewExtensions::NewExtension<FDebugDrawViewExtension>();
	}

	// Auto-shrink window state.
	// Tracks the largest demand seen across all tiers since the last grow event, so a quiet window of ShrinkObservationFrames can collapse the CVar back down without thrashing on borderline-saturated workloads.
	// Process-global (matches the GMaxLines / GMaxTriangles CVars they pair with).
	struct FAutoShrinkWindow
	{
		int32 PeakDemandInWindow = 0;
		int32 FramesSinceGrow = 0;
	};
	static FAutoShrinkWindow GLineShrinkWindow;
	static FAutoShrinkWindow GTriangleShrinkWindow;

	// Quiet-frame count before the auto-shrink considers reducing the pool.
	// 60 frames at 60 fps = 1 s; loose enough that brief animations / hover tooltips do not trip a shrink-then-regrow churn.
	static constexpr int32 ShrinkObservationFrames = 60;
	// Headroom multiplier on the observed peak: the post-shrink capacity is ceil(peak * ShrinkHeadroom) so a slightly larger workload next frame does not immediately re-overflow.
	static constexpr float ShrinkHeadroom = 1.5f;

	// Apply the auto-shrink decision to InOutMax (a CVar like GMaxLines / GMaxTriangles).
	// - If the pool grew this frame, reset the window so we don't shrink right after growing.
	// - Otherwise accumulate the peak and, after ShrinkObservationFrames quiet frames, shrink to ceil(peak * Headroom).
	// Returns true when InOutMax was reduced.
	static bool TickAutoShrink(FAutoShrinkWindow& Window, const int32 FrameMaxDemand, const bool bGrewThisFrame, int32& InOutMax, const int32 MinPoolCount, const TCHAR* PoolKindLabel)
	{
		if (bGrewThisFrame)
		{
			// Auto-grow already moved InOutMax up; reset the window so we don't shrink immediately back.
			Window.PeakDemandInWindow = 0;
			Window.FramesSinceGrow = 0;
			return false;
		}

		Window.PeakDemandInWindow = FMath::Max(Window.PeakDemandInWindow, FrameMaxDemand);
		if (++Window.FramesSinceGrow < ShrinkObservationFrames)
		{
			return false;
		}

		// Window expired; decide whether to shrink.
		const int32 HeadroomTarget = FMath::CeilToInt(static_cast<float>(Window.PeakDemandInWindow) * ShrinkHeadroom);
		const int32 ShrinkTarget = FMath::Max(HeadroomTarget, MinPoolCount);
		bool bShrunk = false;
		if (ShrinkTarget < InOutMax)
		{
			UE_LOGF(LogDebugDraw, Log, "%hs: %ls pool auto-shrunk after %d quiet frames; peak demand %d, capacity %d -> %d.",
				__FUNCTION__, PoolKindLabel, ShrinkObservationFrames, Window.PeakDemandInWindow, InOutMax, ShrinkTarget);
			InOutMax = ShrinkTarget;
			bShrunk = true;
		}

		// Reset window in either case so we re-observe peak from scratch (and so a non-shrink decision doesn't log every subsequent frame).
		Window.PeakDemandInWindow = 0;
		Window.FramesSinceGrow = 0;
		return bShrunk;
	}

	static void OnEndFrame()
	{
		// Snapshot, Reset, and pool resize all run on the game thread inside FCoreDelegates::OnEndFrame.
		// The engine task-graph drains in-frame parallel work before this delegate fires, so no writers are in flight here.
		// The submission threading contract (DebugDraw.h) names this barrier.
		check(IsInGameThread());

		// Snapshot all pools and hand off to the render thread.
		// Empty frames intentionally do NOT enqueue (preserves last-known shapes for editor-world recording).
		TArray<FGpuLine> LineSnapshots[static_cast<int32>(EPoolTier::Count)];
		TArray<FGpuTriangle> TriangleSnapshots[static_cast<int32>(EPoolTier::Count)];
		int32 TotalLineCount = 0;
		int32 TotalTriangleCount = 0;

		// Pass 1: per-tier overflow handling, auto-grow, snapshot, reset; collect this frame's peak demand across tiers for the auto-shrink decision below.
		int32 FrameMaxLineDemand = 0;
		int32 FrameMaxTriangleDemand = 0;
		bool bAnyLineGrew = false;
		bool bAnyTriangleGrew = false;

		for (int32 TierIdx = 0; TierIdx < static_cast<int32>(EPoolTier::Count); ++TierIdx)
		{
			FLinePool& LinePool = GetLinePool(static_cast<EPoolTier>(TierIdx));
			// Both ends of bOverflowed are relaxed: it's a one-way "did anyone overflow this frame" flag.
			// The actual data-write happens-before relationship is provided by the OnEndFrame GT-drain barrier (see threading contract in DebugDraw.h), not by this atomic.
			const bool bLineOverflow = LinePool.bOverflowed.exchange(false, std::memory_order_relaxed);
			// WriteCursor keeps advancing past Storage.Num() on overflow, so reading it here gives the actual demand (submissions attempted) including the dropped ones.
			const int32 LineDemand = LinePool.WriteCursor.load(std::memory_order_relaxed);
			if (bLineOverflow)
			{
				// Auto-grow: bump the CVar to the demand. The resize pass below picks this up and reallocates Storage before next frame starts submitting.
				// Capped at GMaxLinesClamp so a runaway pool can't grow unboundedly. Any user-set CVar value is preserved when it is already >= the demand.
				const int32 NewMaxLines = FMath::Clamp(LineDemand, GMaxLines, GMaxLinesClamp);
				UE_LOGF(LogDebugDraw, Warning, "%hs: line pool (tier %d) overflowed; demand %d, capacity %d. Auto-growing UE.DebugDraw.MaxLines to %d (next frame boundary).",
					__FUNCTION__, TierIdx, LineDemand, LinePool.Storage.Num(), NewMaxLines);
				GMaxLines = NewMaxLines;
				bAnyLineGrew = true;
			}
			FrameMaxLineDemand = FMath::Max(FrameMaxLineDemand, LineDemand);

			FTrianglePool& TrianglePool = GetTrianglePool(static_cast<EPoolTier>(TierIdx));
			const bool bTriangleOverflow = TrianglePool.bOverflowed.exchange(false, std::memory_order_relaxed);
			const int32 TriangleDemand = TrianglePool.WriteCursor.load(std::memory_order_relaxed);
			if (bTriangleOverflow)
			{
				const int32 NewMaxTriangles = FMath::Clamp(TriangleDemand, GMaxTriangles, GMaxTrianglesClamp);
				UE_LOGF(LogDebugDraw, Warning, "%hs: triangle pool (tier %d) overflowed; demand %d, capacity %d. Auto-growing UE.DebugDraw.MaxTriangles to %d (next frame boundary).",
					__FUNCTION__, TierIdx, TriangleDemand, TrianglePool.Storage.Num(), NewMaxTriangles);
				GMaxTriangles = NewMaxTriangles;
				bAnyTriangleGrew = true;
			}
			FrameMaxTriangleDemand = FMath::Max(FrameMaxTriangleDemand, TriangleDemand);

			TotalLineCount += LinePool.Snapshot(LineSnapshots[TierIdx]);
			TotalTriangleCount += TrianglePool.Snapshot(TriangleSnapshots[TierIdx]);
			LinePool.Reset();
			TrianglePool.Reset();
		}

		// Auto-shrink decision (process-wide).
		// Runs after Pass 1 so FrameMax*Demand reflects the peak across all tiers; runs before Pass 2 so any shrink lands in the same frame's resize.
		// Auto-grow on overflow keeps WriteCursor correct for steady-state demand (cumulative submissions per frame); auto-shrink reclaims memory after a transient spike subsides.
		if (GAutoShrink != 0)
		{
			TickAutoShrink(GLineShrinkWindow, FrameMaxLineDemand, bAnyLineGrew, GMaxLines, GMinPoolCount, TEXT("line"));
			TickAutoShrink(GTriangleShrinkWindow, FrameMaxTriangleDemand, bAnyTriangleGrew, GMaxTriangles, GMinPoolCount, TEXT("triangle"));
		}

		// Pass 2: resize each tier's Storage to the (possibly auto-grown / auto-shrunk) GMaxLines / GMaxTriangles.
		//
		// SetNumUninitialized reallocates Storage when the new capacity differs from the current one.
		// The resize must run with no writers in flight; otherwise a worker that just claimed a slot via fetch_add and snapshotted the OLD Storage.GetData() pointer would write to that pointer AFTER it has been freed by the reallocation, a classic use-after-free.
		// Quiescence is provided structurally: this is OnEndFrame on the game thread, after the engine task-graph has drained all in-frame parallel work.
		// The public submission threading contract (DebugDraw.h) requires submissions to complete within the same frame's task graph, so no submission can be mid-write at this point.
		const int32 ClampedLines = FMath::Clamp(GMaxLines, GMinPoolCount, GMaxLinesClamp);
		const int32 ClampedTriangles = FMath::Clamp(GMaxTriangles, GMinPoolCount, GMaxTrianglesClamp);
		for (int32 TierIdx = 0; TierIdx < static_cast<int32>(EPoolTier::Count); ++TierIdx)
		{
			FLinePool& LinePool = GetLinePool(static_cast<EPoolTier>(TierIdx));
			if (ClampedLines != LinePool.Storage.Num())
			{
				LinePool.Storage.SetNumUninitialized(ClampedLines);
				UE_LOGF(LogDebugDraw, Log, "%hs: line pool (tier %d) resized to %d.", __FUNCTION__, TierIdx, ClampedLines);
			}

			FTrianglePool& TrianglePool = GetTrianglePool(static_cast<EPoolTier>(TierIdx));
			if (ClampedTriangles != TrianglePool.Storage.Num())
			{
				TrianglePool.Storage.SetNumUninitialized(ClampedTriangles);
				UE_LOGF(LogDebugDraw, Log, "%hs: triangle pool (tier %d) resized to %d.", __FUNCTION__, TierIdx, ClampedTriangles);
			}
		}

		// Edge-detect the data-to-empty transition so RT state matches what was submitted this frame.
		// Naive "skip if empty" leaves the previous frame's snapshots resident on the RT and they keep rendering even after the producer stops
		// (visible when stopping RewindDebugger recording or switching levels - shapes from the prior session ghost into the new one).
		// Naive "always handoff" wastes an enqueue every idle frame.
		// Track the last frame's has-data state and only enqueue while either the previous or current frame had data:
		//
		//   prev   curr   action
		//   data   data   handoff (normal)
		//   data   empty  handoff (clears RT - this is the bug fix)
		//   empty  empty  skip    (RT already empty, no-op)
		//   empty  data   handoff (normal)
		//
		// Process-global: pools are per-process (multi-PIE / standalone-server submissions all merge into the same six tiered pools),
		// so a single edge-detect bit accurately reflects the merged pool state.
		// If pools are ever split per-world, this state moves onto the per-world owner.
		static bool bHadDataLastFrame = false;
		const bool bHasDataThisFrame = (TotalLineCount > 0 || TotalTriangleCount > 0);
		if (!bHasDataThisFrame && !bHadDataLastFrame)
		{
			return;
		}
		bHadDataLastFrame = bHasDataThisFrame;

		ENQUEUE_RENDER_COMMAND(DebugDrawHandoff)(
			[LineDataAOT = MoveTemp(LineSnapshots[static_cast<int32>(EPoolTier::AlwaysOnTop)]),
			LineDataOpaque = MoveTemp(LineSnapshots[static_cast<int32>(EPoolTier::WorldDepthOpaque)]),
			LineDataTransl = MoveTemp(LineSnapshots[static_cast<int32>(EPoolTier::WorldDepthTranslucent)]),
			TriDataAOT = MoveTemp(TriangleSnapshots[static_cast<int32>(EPoolTier::AlwaysOnTop)]),
			TriDataOpaque = MoveTemp(TriangleSnapshots[static_cast<int32>(EPoolTier::WorldDepthOpaque)]),
			TriDataTransl = MoveTemp(TriangleSnapshots[static_cast<int32>(EPoolTier::WorldDepthTranslucent)])](FRHICommandListImmediate&) mutable
			{
				FFrameData_RT& FrameData = GetFrameData_RT();
				FrameData.Lines[static_cast<int32>(EPoolTier::AlwaysOnTop)] = MoveTemp(LineDataAOT);
				FrameData.Lines[static_cast<int32>(EPoolTier::WorldDepthOpaque)] = MoveTemp(LineDataOpaque);
				FrameData.Lines[static_cast<int32>(EPoolTier::WorldDepthTranslucent)] = MoveTemp(LineDataTransl);
				FrameData.Triangles[static_cast<int32>(EPoolTier::AlwaysOnTop)] = MoveTemp(TriDataAOT);
				FrameData.Triangles[static_cast<int32>(EPoolTier::WorldDepthOpaque)] = MoveTemp(TriDataOpaque);
				FrameData.Triangles[static_cast<int32>(EPoolTier::WorldDepthTranslucent)] = MoveTemp(TriDataTransl);
			});
	}

}

//------------------------------------------------------------------------------------------
// FDebugDrawModule.
// Loaded at PostConfigInit so the IMPLEMENT_GLOBAL_SHADER declarations in DebugDrawViewExtension.cpp register their shader types before AreShaderTypesInitialized() is reached during engine bootstrap.
// The view extension itself can only be created at PostEngineInit (FSceneViewExtensions requires the rendering system to be up),
// so the StartupModule schedules it via the OnPostEngineInit delegate.

void FDebugDrawModule::StartupModule()
{
	using namespace UE::DebugDraw::Private;

	// Map this plugin's Shaders/ directory so the IMPLEMENT_GLOBAL_SHADER virtual paths (/Plugin/DebugDraw/Private/DebugDraw/...) resolve at shader compile time.
	if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("DebugDraw")))
	{
		const FString PluginShaderDir = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Shaders"));
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/DebugDraw"), PluginShaderDir);
	}

	for (int32 TierIdx = 0; TierIdx < static_cast<int32>(EPoolTier::Count); ++TierIdx)
	{
		GetLinePool(static_cast<EPoolTier>(TierIdx)).Init(GMaxLines);
		GetTrianglePool(static_cast<EPoolTier>(TierIdx)).Init(GMaxTriangles);
	}

	GPostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddStatic(&OnPostEngineInit);
	GEndFrameHandle = FCoreDelegates::OnEndFrame.AddStatic(&OnEndFrame);
}

void FDebugDrawModule::ShutdownModule()
{
	using namespace UE::DebugDraw::Private;

	FCoreDelegates::OnEndFrame.Remove(GEndFrameHandle);
	FCoreDelegates::GetOnPostEngineInit().Remove(GPostEngineInitHandle);

	GDebugDrawViewExtension.Reset();
}
