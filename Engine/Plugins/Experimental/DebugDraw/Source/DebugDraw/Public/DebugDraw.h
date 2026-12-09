// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/StringFwd.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Misc/CoreMiscDefines.h"
#include "VisualLogger/VisualLoggerDefines.h"

#define UE_API DEBUGDRAW_API

class FSceneInterface;
class UWorld;

namespace UE::DebugDraw
{
	/**
	 * Every submission below takes the FSceneInterface the primitive was drawn for (UWorld::Scene) as its first argument.
	 * Such a primitive renders only into view families of that scene;
	 * nullptr submits a scene-agnostic primitive that renders into every scene -
	 * level editor viewports, PIE windows, asset-editor previews and thumbnails alike.
	 * A caller with no world in scope should pass nullptr explicitly, which says "this is deliberately scene-agnostic"
	 * rather than there being a shorthand default that hides the choice.
	 *
	 * The scene is a key, not a reference: it is compared by pointer against FSceneViewFamily::Scene on the render
	 * thread and never dereferenced.
	 * Primitives live one frame, so the only aliasing window is a scene destroyed and another allocated at the same
	 * address within that frame, and it costs one frame of misplaced shapes.
	 *
	 * GetSceneKey(World) is the canonical World-to-Scene derivation (null-safe both ways) for callers that have a UWorld rather
	 * than an FSceneInterface in scope; defined out-of-line so this header does not need UWorld's full definition.
	 *
	 * DebugDraw is an Experimental plugin (see DebugDraw.uplugin): this API can and does change without a deprecation
	 * period, so a signature change lands in place rather than growing a UE_DEPRECATED shim overload.
	 */

	/**
	 * Depth behavior for a submitted primitive.
	 * Selects which of the three render tiers the primitive routes to.
	 *
	 * AlwaysOnTop submissions render with no depth attachment, CF_Always, no depth write - the primitive ignores world depth and is always visible.
	 * WorldDepth submissions render against a copy of the scene depth buffer with CF_GreaterEqual reverse-Z; opaque (alpha == 255) primitives
	 * also depth-write so they occlude each other, while translucent (alpha < 255) primitives depth-test only and stack via alpha blend.
	 * See FDebugDrawViewExtension and the three-tier pool routing in DebugDrawModule.cpp for the exact render-state mapping.
	 *
	 * UE.DebugDraw.WorldDepthEnabled=0 is a runtime override that reroutes every WorldDepth submission to AlwaysOnTop, useful for cheap "render everything on top" debugging.
	 */
	enum class EDepthTest : uint8
	{
		/** Legacy SDPG_Foreground equivalent. Primitive ignores world depth and renders on top of everything. */
		AlwaysOnTop = 0,
		/** Legacy SDPG_World equivalent. Primitive respects the scene depth buffer; alpha decides between the depth-write opaque tier and the depth-test-only translucent tier. */
		WorldDepth = 1,
	};

	/**
	 * Whether a submission honors the engine's GT-side frustum cull or bypasses it.
	 * Bypass is intended for callers that have already culled against a known-correct view (e.g. an editor canvas's FSceneView)
	 * and want to avoid the multi-view-family publish race in CaptureFrameContext (whichever PostRenderViewFamily fired last wins the racing slot).
	 */
	enum class EFrustumCullPolicy : uint8
	{
		Apply = 0,
		Skip = 1,
	};

#if UE_DEBUG_RENDERING_ENABLED

	/**
	 * Submit a single-frame line segment for debug rendering.
	 *
	 * Threading contract:
	 *   Submission is safe to call from the game thread and from worker tasks scheduled within the same frame's task graph
	 *   - i.e., any work that completes before the frame's publish point.
	 *   That point is normally the frame's first NON-CAPTURE FDebugDrawViewExtension::BeginRenderViewFamily, which is
	 *   after UWorld::Tick has returned (so every tick group, and any work a tick joined via DontCompleteUntil, has
	 *   finished) and before that family's scene render is enqueued. Scene-capture / reflection / planar-reflection
	 *   families are skipped because they can render from inside the world tick, so they cannot offer that guarantee.
	 *   Otherwise the frame publishes at FCoreDelegates::OnEndFrame - that covers frames with no view family, families
	 *   with a null Scene, families whose feature level cannot run the shaders, and frames whose families are ALL
	 *   captures. Either way the publish happens once per frame, on the game thread.
	 *   Set UE.DebugDraw.PublishAtViewFamily 0 to force the OnEndFrame timing.
	 *   Submitting after the publish point still works, but those shapes render one frame later - which is why anything
	 *   drawn from AHUD::PostRender or a UDebugDrawService callback lands a frame behind a tick-time submission.
	 *   Long-running async tasks that submit across frame boundaries are NOT currently supported
	 *   (the snapshot, Reset, and CVar-driven pool resize all run on the game thread at the publish point and rely on the task-graph drain to provide quiescence).
	 *
	 * Submission across multiple in-frame threads is lock-free (atomic slot-claim via fetch_add).
	 *
	 * Submitted primitives render after post-processing (post-tonemap, post-TAA, post-upscale), so they are unaffected by bloom, color grading, temporal AA jitter, or dynamic resolution.
	 *
	 * Thickness > 0: world units (UE cm).
	 * Expands the line into a line-aligned billboard - the quad is perpendicular to the line direction and the endpoints extend HalfThickness along the line.
	 * Renders uniformly Thickness-wide regardless of the line's screen-space angle; joints between segments overlap as line-aligned rectangles.
	 * The line gets thinner on screen as the camera pulls back (world-space billboard convention).
	 *
	 * Thickness == 0 (default): hairline (1-pixel screen-space, perspective-independent).
	 * Thickness < 0 is not a documented input; it renders as a hairline rather than being dropped.
	 *
	 * Lifetime is implicitly one frame (persistent primitives not yet supported).
	 * See EDepthTest for the Depth parameter and the scene-key contract at the top of this namespace for Scene.
	 */
	UE_API void Line(const FSceneInterface* Scene,
		const FVector& Start,
		const FVector& End,
		const FColor& Color,
		float Thickness = 0.0f,
		EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/** One entry in a batched Lines() submission. Each entry can route to a different pool (mixed alpha tiers or mixed Depth modes); the batched implementation buckets by destination pool internally. */
	struct FLineSubmission
	{
		FVector Start;
		FVector End;
		FColor Color;
		float Thickness;
		EDepthTest Depth;
	};

	/**
	 * Submit a batch of single-frame line segments, all keyed to the same Scene.
	 * Amortizes the atomic slot reservation: one fetch_add per destination pool (bucketed by alpha tier x depth mode) instead of one per line.
	 * Per-line routing (CVar overrides + RouteTier) still runs once per line; the win is the atomic, not the CVar reads.
	 * Same threading contract as Line(); empty input is a no-op.
	 */
	UE_API void Lines(const FSceneInterface* Scene, TArrayView<const FLineSubmission> InLines);

	/**
	 * Submit a single-frame wireframe box (12 line segments along the edges).
	 * Center + half-extents + rotation in world space.
	 * Same threading contract as Line().
	 */
	UE_API void Box(const FSceneInterface* Scene,
		const FVector& Center,
		const FVector& Extent,
		const FQuat& Rotation,
		const FColor& Color,
		float Thickness = 0.0f,
		EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/**
	 * Submit a single-frame wireframe sphere as a UV grid (parallels and meridians).
	 *
	 * NumSegments is clamped internally to UE.DebugDraw.SphereMaxSides (default 12) so the per-sphere line count stays bounded regardless of the value the caller passes.
	 * Without this cap the wireframe scales quadratically in Segments and dominates the line pool budget; callers passing S=16 / S=32 saturate visually but do not blow the budget.
	 * The cap is applied after UE.DebugDraw.SegmentMultiplier.
	 * Segments >= 4 recommended; clamped to >= MinCircleSides internally.
	 *
	 * Same threading contract as Line().
	 */
	UE_API void Sphere(const FSceneInterface* Scene,
		const FVector& Center,
		float Radius,
		int32 Segments,
		const FColor& Color,
		float Thickness = 0.0f,
		EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/**
	 * Line from Start to End with an arrowhead (2 fins) at End.
	 * Head extents = sqrt(ArrowSize); producers pass area-like values and get length-like heads.
	 */
	UE_API void Arrow(const FSceneInterface* Scene,
		const FVector& Start,
		const FVector& End,
		float ArrowSize,
		const FColor& Color,
		float Thickness = 0.0f,
		EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/** Three colored axis lines (red/green/blue) at Location, rotated by Rotation, of length Scale. */
	UE_API void CoordinateSystem(const FSceneInterface* Scene,
		const FVector& Location,
		const FRotator& Rotation,
		float Scale,
		float Thickness = 0.0f,
		EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/** Three perpendicular lines centered at Location, rotated by Rotation, total length ~Scale on each axis. */
	UE_API void Crosshairs(const FSceneInterface* Scene,
		const FVector& Location,
		const FRotator& Rotation,
		float Scale,
		const FColor& Color,
		EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/** Wireframe capsule: two rim circles + 4 half-circle arcs (domes) + 4 vertical connector lines. */
	UE_API void Capsule(const FSceneInterface* Scene, const FVector& Center, float HalfHeight, float Radius, const FQuat& Rotation, const FColor& Color, float Thickness = 0.0f, EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/**
	 * Wireframe cone from Origin along Direction, length Length, full cone angles AngleWidth/AngleHeight (radians).
	 * The implementation halves the angle internally for the rim-vertex parameterization, matching the FMath::DrawConeLines convention.
	 */
	UE_API void Cone(const FSceneInterface* Scene, const FVector& Origin, const FVector& Direction, float Length, float AngleWidth, float AngleHeight, int32 NumSides, const FColor& Color, float Thickness = 0.0f, EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/** Wireframe frustum: 8 corners from NDC-unit-cube transformed by FrustumToWorld, 12 edges. */
	UE_API void Frustum(const FSceneInterface* Scene, const FMatrix& FrustumToWorld, const FColor& Color, float Thickness = 0.0f, EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/** Wireframe cylinder from Start to End with given Radius: 2 circle caps + N vertical connectors. */
	UE_API void Cylinder(const FSceneInterface* Scene, const FVector& Start, const FVector& End, float Radius, int32 Segments, const FColor& Color, float Thickness = 0.0f, EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/** Wireframe circle on the plane perpendicular to UpAxis, centered at Center, NumSides line segments. */
	UE_API void Circle(const FSceneInterface* Scene, const FVector& Center, const FVector& UpAxis, float Radius, int32 NumSides, const FColor& Color, float Thickness = 0.0f, EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/** Wireframe ellipse spanned by the semi-axis vectors MajorAxis / MinorAxis (radius baked in), centered at Center, NumSides line segments: Center + MajorAxis*cos(t) + MinorAxis*sin(t). */
	UE_API void Ellipse(const FSceneInterface* Scene, const FVector& Center, const FVector& MajorAxis, const FVector& MinorAxis, int32 NumSides, const FColor& Color, float Thickness = 0.0f, EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/**
	 * Single point rendered as a filled camera-facing sprite.
	 *
	 * Size is in SCREEN PIXELS, not world units: under a perspective projection the sprite keeps a constant on-screen
	 * footprint as the camera pulls back. Strictly the extent is Size scaled by the horizontal projection scale - exact
	 * at a 90-degree horizontal FOV, FOV-scaled otherwise. This matches ULineBatchComponent::DrawPoint / FBatchedPoint
	 * which is what every DrawDebugPoint caller already assumes (KISMET_TRACE_DEBUG_IMPACTPOINT_SIZE is a pixel count).
	 * One deliberate divergence from legacy: a point behind the eye (clip w <= 0) is culled here, where legacy transforms
	 * it anyway and lets the mirrored quad reach the clipper.
	 * Inherited limitation, identical on the legacy path: the expansion scales by clip.w, so under an ORTHOGRAPHIC
	 * projection Size collapses to world units and the sprite is effectively invisible.
	 */
	UE_API void Point(const FSceneInterface* Scene, const FVector& Position, float Size, const FColor& Color, EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/**
	 * Single filled triangle (V0->V1->V2, CCW front-face convention).
	 * Alpha-blended.
	 */
	UE_API void Triangle(const FSceneInterface* Scene, const FVector& V0, const FVector& V1, const FVector& V2, const FColor& Color, EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/**
	 * Filled triangle mesh.
	 * Each 3-index group produces one filled, alpha-blended triangle.
	 * Submitted vertices/indices are taken at face value: the caller is responsible for winding.
	 * Both WD-Opaque and WD-Translucent tiers cull CW (CM_CW), so wrong-wound triangles disappear from one side and closed shapes are invisible from inside.
	 * Use MeshDoubleSided for user-supplied geometry of unknown winding.
	 * Use UE::DebugDraw::Line in a loop if a wireframe rendering is desired instead.
	 */
	UE_API void Mesh(const FSceneInterface* Scene,
		TArrayView<const FVector> Verts,
		TArrayView<const int32> Indices,
		const FColor& Color,
		EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/**
	 * Like Mesh, but emits each triangle in both windings so the surface is visible from both sides regardless of submitted winding.
	 * Costs 2x triangle pool slots per submitted triangle.
	 * Use for arbitrary user-supplied geometry where the winding convention of the producer is unknown
	 * and the WorldDepth back-face cull would otherwise leave holes when viewed from the inward-facing side.
	 */
	UE_API void MeshDoubleSided(const FSceneInterface* Scene,
		TArrayView<const FVector> Verts,
		TArrayView<const int32> Indices,
		const FColor& Color,
		EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/** Solid box: 6 faces (12 triangles) plus the 12 edge lines for outline definition. */
	UE_API void SolidBox(const FSceneInterface* Scene,
		const FVector& Center,
		const FVector& Extent,
		const FQuat& Rotation,
		const FColor& Color,
		EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/**
	 * Solid sphere rendered as a UV sphere (Segments longitudes x Segments/2 latitudes triangles) plus the UV-grid wireframe outline that UE::DebugDraw::Sphere emits.
	 * Outline alpha is clamped to 255 internally so wireframe-on-fill renders as opaque.
	 */
	UE_API void SolidSphere(const FSceneInterface* Scene, const FVector& Center, float Radius, int32 Segments, const FColor& Color, EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/**
	 * Solid cylinder from Start to End with given Radius.
	 * Emits the cylindrical wall, top cap, and bottom cap (triangle fans) plus the wireframe outline (rim circles + N vertical connectors) with outline alpha clamped to 255.
	 */
	UE_API void SolidCylinder(const FSceneInterface* Scene,
		const FVector& Start,
		const FVector& End,
		float Radius,
		int32 Segments,
		const FColor& Color,
		EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/**
	 * Solid capsule: cylindrical wall between the two hemisphere bases plus two end hemispheres, plus the wireframe outline (two rim circles + 4 half-circle domes + 4 vertical connectors) with outline alpha clamped to 255.
	 */
	UE_API void SolidCapsule(const FSceneInterface* Scene,
		const FVector& Center,
		float HalfHeight,
		float Radius,
		const FQuat& Rotation,
		const FColor& Color,
		EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/**
	 * Solid disc on the plane perpendicular to UpAxis, centered at Center, NumSides segments.
	 * Emits a triangle fan from the center plus the wireframe ring outline with outline alpha clamped to 255.
	 * Single-sided: visible from the +UpAxis direction; the back face is culled on both WorldDepth tiers.
	 */
	UE_API void SolidCircle(const FSceneInterface* Scene,
		const FVector& Center,
		const FVector& UpAxis,
		float Radius,
		int32 NumSides,
		const FColor& Color,
		EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/**
	 * Solid cone from Origin along Direction with length Length and full elliptical cone angles AngleWidth/AngleHeight (radians).
	 * Same vertex parameterization as the wireframe Cone (rim points lie on the unit sphere bounded by the elliptical solid angle; the implementation halves each angle internally).
	 * Emits the lateral surface as a triangle fan from the apex plus the base cap as a triangle fan from the rim centroid, then the wireframe outline (slant lines + rim) with outline alpha clamped to 255.
	 */
	UE_API void SolidCone(const FSceneInterface* Scene, const FVector& Origin, const FVector& Direction, float Length, float AngleWidth, float AngleHeight, int32 NumSides, const FColor& Color, EDepthTest Depth = EDepthTest::AlwaysOnTop);

	/**
	 * Submit a single-frame world-anchored screen-aligned billboard text string. Same threading contract as Line() / Triangle().
	 *
	 * String is rasterized via a BITMAP atlas baked at module init from Slate's font cache (NOT SDF / MTSDF, despite the
	 * "Sdf" prefix on the FSdfGlyphFontAtlasData storage type - see DebugDrawModule.cpp). The atlas is rasterized at
	 * UE.DebugDraw.Text.FontSize pixels and resampled to ScreenSizePx at draw time; rendering far from the bake size
	 * aliases / blurs (use ReBakeGlyphTable to rebake when the target on-screen size changes).
	 * Each glyph becomes one instance of a screen-space quad in the post-PP view extension pass.
	 * Submission is lock-free: one fetch_add(NumGlyphs) per string + N slot writes.
	 *
	 * ShadowColor defaults to fully transparent (alpha=0) so callers opt in to the drop shadow explicitly.
	 * Pass FColor::Black (or any opaque color) to enable the shadow pass; transparent skips it.
	 * FrustumCullPolicy controls the GT-side frustum check. See EFrustumCullPolicy.
	 *
	 * Limitations:
	 *   - ASCII Latin-1 only; non-ASCII codepoints render as `?`.
	 *   - Bitmap rasterization (not resolution-independent): visible quality is best at the bake's FontSize.
	 *   - Embedded `\n` is supported (advances cursor by ~1.2 * ScreenSizePx and resets X); `\r` is silently dropped for `\r\n` line endings. No word wrap.
	 *   - PackedColor applies to the entire string (no per-glyph color).
	 *   - SM5+ desktop / consoles only; mobile / ES3.1 falls through to the no-op stub.
	 */
	UE_API void Text(const FSceneInterface* Scene,
		const FVector& WorldPosition,
		FStringView InText,
		const FColor& Color,
		float ScreenSizePx = 9.0f,
		EDepthTest Depth = EDepthTest::AlwaysOnTop,
		FVector2f ScreenSpaceOffsetPx = FVector2f::ZeroVector,
		FColor ShadowColor = FColor(0, 0, 0, 0),
		EFrustumCullPolicy FrustumCullPolicy = EFrustumCullPolicy::Apply);

	/**
	 * Snapshot of the GT-side per-frame state shared by label producers (distance / frustum culls, text sizing).
	 *
	 * The double-buffered fields (the published view set) are read from a single acquire-load of the publish index;
	 * capturing them via CaptureFrameContext() once per frame guarantees they all come from the same RT publish and
	 * avoids torn reads across separate accessor calls.
	 *
	 * TextMaxDistance / TextFontSize are CVar-backed (not double-buffered); they ride along for caller ergonomics
	 * so a typical drain pipeline only needs one FFrameContext value.
	 *
	 * The view set carries one entry per single-view family rendered in the current or previous render-thread frame,
	 * so multi-viewport sessions cull against the union of every viewport's frustum instead of a single view.
	 * Frustum cull policy:
	 *   - bBypassFrustumCull or an empty set: treat all anchors as visible (no view yet, a stereo / split-screen family, or more families than MaxPublishedViews).
	 *   - otherwise: visible when inside ANY view's NDC bounds with 10% margin. Clip.W <= 0 counts as outside that view (stricter than Text()'s GT cull, which lets W <= 0 through for the GPU to clip).
	 */
	struct FFrameContext
	{
		/** Upper bound on the published view set; covers a 4-pane editor layout plus a PIE window across two frames. Sessions beyond it bypass the frustum cull. */
		static constexpr int32 MaxPublishedViews = 8;

		/** View origin of the primary (first-published) family. Distance ORDERING (e.g. the label pool's top-N keep-nearest) keys off this one; use MinDistSquaredToViews for distance CULLING. */
		FVector3f ViewOrigin = FVector3f::ZeroVector;

		/** Per-view view-projection matrices and origins of the published set. */
		FMatrix44f ViewProjs[MaxPublishedViews];
		FVector3f ViewOrigins[MaxPublishedViews];
		int32 NumViews = 0;

		/** True when the frustum cull cannot be represented (stereo / split-screen family, or more families than MaxPublishedViews). */
		bool bBypassFrustumCull = false;

		/** UE.DebugDraw.Text.MaxDistance value (cm). <= 0 means no distance cull. Shared so upstream label producers reuse the same ceiling Text() applies at submission. */
		float TextMaxDistance = 0.0f;

		/** UE.DebugDraw.Text.FontSize value (px). Upstream label producers pass this as Text()'s ScreenSizePx so the CVar drives both bake resolution and display size. */
		int32 TextFontSize = 9;

		UE_API bool IsInFrustum(const FVector& Anchor) const;

		/** Squared distance from Anchor to the NEAREST published view origin; 0 when the set is empty. Distance culls must use this so a label near any viewport survives. */
		UE_API double MinDistSquaredToViews(const FVector& Anchor) const;
	};

	UE_API FFrameContext CaptureFrameContext();

	/**
	 * Drop any in-flight game-thread submissions and immediately clear the render-thread frame data so the next view-extension pass renders nothing.
	 * Use when switching debug rendering mode (e.g. handing off from the shader path to a scene-proxy path) to avoid the previous frame's residue lingering on screen.
	 *
	 * The publish point's edge detect DOES clear the render thread on the first data->empty transition; it only skips the
	 * handoff once the pools have been empty for two consecutive frames, from which point the render thread keeps whatever
	 * was last handed to it. Use this when you need the drop to happen now rather than at the next publish.
	 *
	 * GAME THREAD ONLY.
	 * Concurrent submissions are not drained: a worker that has fetch_add'd a slot but not yet stored data into it will overwrite slot 0 of the next frame if Reset zeros the cursor mid-write.
	 * The submission threading contract above ensures all in-frame submissions have completed before the GT calls Reset (or the publish point's snapshot).
	 */
	UE_API void Reset();

	/** World-to-Scene derivation for callers with a UWorld rather than an FSceneInterface in scope. Null-safe both ways. */
	UE_API const FSceneInterface* GetSceneKey(const UWorld* World);

#else

	FORCEINLINE const FSceneInterface* GetSceneKey(const UWorld*) { return nullptr; }

	FORCEINLINE void Line(const FSceneInterface*, const FVector&, const FVector&, const FColor&, float = 0.0f, EDepthTest = EDepthTest::AlwaysOnTop) {}
	struct FLineSubmission
	{
		FVector Start;
		FVector End;
		FColor Color;
		float Thickness;
		EDepthTest Depth;
	};
	FORCEINLINE void Lines(const FSceneInterface*, TArrayView<const FLineSubmission>) {}
	FORCEINLINE void Box(const FSceneInterface*, const FVector&, const FVector&, const FQuat&, const FColor&, float = 0.0f, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void Sphere(const FSceneInterface*, const FVector&, float, int32, const FColor&, float = 0.0f, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void Arrow(const FSceneInterface*, const FVector&, const FVector&, float, const FColor&, float = 0.0f, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void CoordinateSystem(const FSceneInterface*, const FVector&, const FRotator&, float, float = 0.0f, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void Crosshairs(const FSceneInterface*, const FVector&, const FRotator&, float, const FColor&, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void Capsule(const FSceneInterface*, const FVector&, float, float, const FQuat&, const FColor&, float = 0.0f, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void Cone(const FSceneInterface*, const FVector&, const FVector&, float, float, float, int32, const FColor&, float = 0.0f, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void Frustum(const FSceneInterface*, const FMatrix&, const FColor&, float = 0.0f, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void Cylinder(const FSceneInterface*, const FVector&, const FVector&, float, int32, const FColor&, float = 0.0f, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void Circle(const FSceneInterface*, const FVector&, const FVector&, float, int32, const FColor&, float = 0.0f, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void Ellipse(const FSceneInterface*, const FVector&, const FVector&, const FVector&, int32, const FColor&, float = 0.0f, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void Point(const FSceneInterface*, const FVector&, float, const FColor&, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void Triangle(const FSceneInterface*, const FVector&, const FVector&, const FVector&, const FColor&, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void Mesh(const FSceneInterface*, TArrayView<const FVector>, TArrayView<const int32>, const FColor&, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void MeshDoubleSided(const FSceneInterface*, TArrayView<const FVector>, TArrayView<const int32>, const FColor&, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void SolidBox(const FSceneInterface*, const FVector&, const FVector&, const FQuat&, const FColor&, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void SolidSphere(const FSceneInterface*, const FVector&, float, int32, const FColor&, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void SolidCylinder(const FSceneInterface*, const FVector&, const FVector&, float, int32, const FColor&, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void SolidCapsule(const FSceneInterface*, const FVector&, float, float, const FQuat&, const FColor&, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void SolidCircle(const FSceneInterface*, const FVector&, const FVector&, float, int32, const FColor&, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void SolidCone(const FSceneInterface*, const FVector&, const FVector&, float, float, float, int32, const FColor&, EDepthTest = EDepthTest::AlwaysOnTop) {}
	FORCEINLINE void Text(const FSceneInterface*, const FVector&, FStringView, const FColor&, float = 9.0f, EDepthTest = EDepthTest::AlwaysOnTop, FVector2f = FVector2f::ZeroVector, FColor = FColor(0, 0, 0, 0), EFrustumCullPolicy = EFrustumCullPolicy::Apply) {}

	struct FFrameContext
	{
		static constexpr int32 MaxPublishedViews = 8;
		FVector3f ViewOrigin = FVector3f::ZeroVector;
		int32 NumViews = 0;
		bool bBypassFrustumCull = true;
		float TextMaxDistance = 0.0f;
		int32 TextFontSize = 9;

		// No-render build: cull is bypassed.
		// Upstream callers using IsInFrustum for memory-pressure relief (e.g. label pools) still pay the full pool footprint on non-SM5 platforms - apply a manual cap there.
		FORCEINLINE bool IsInFrustum(const FVector&) const
		{
			return true;
		}

		FORCEINLINE double MinDistSquaredToViews(const FVector&) const
		{
			return 0.0;
		}
	};

	FORCEINLINE FFrameContext CaptureFrameContext()
	{
		return FFrameContext{};
	}

	FORCEINLINE void Reset() {}

#endif // UE_DEBUG_RENDERING_ENABLED
}

#undef UE_API
