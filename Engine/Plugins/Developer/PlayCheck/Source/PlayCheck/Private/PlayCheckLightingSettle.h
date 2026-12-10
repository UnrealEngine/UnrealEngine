// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Delegates/Delegate.h"

class UWorld;

// Settles Lumen's lighting on demand. Lumen builds its surface cache, bounce lighting and radiance cache over many frames
// under per-frame budgets and blends them with temporal filters, so after new content enters the scene (a session start, a
// level or World Partition cell streaming in, a Headless client starting to render) frames come out washed out or dark
// for hundreds of frames. Measured with 4 PIE clients and Lumen with hardware ray tracing: default settings were still
// 3-8/255 off the settled image 25 frames after a stream-in; with this recipe the 4th frame was within about 1-2/255, and
// the history frames after it bring the noise down further (about 1.7 -> 1.3/255 over two frames).
//
// The recipe, applied until every affected world has rendered SettleFrames frames under it, then handed back,
// process-wide (every PIE world settles together):
//   r.LumenScene.SurfaceCache.CardCaptureFactor 4     -- capture 1/4 of the surface cache's texels per frame instead of
//                                                        1/64, so SettleFrames frames recapture all of it
//   r.LumenScene.SurfaceCache.CardCapturesPerFrame 1200 -- 4x the card count cap, so the texel budget above is the limit
//   r.LumenScene.Lighting.ForceLightingUpdate 1       -- relight every surface every frame
//   r.Lumen.RadianceCache.ForceFullUpdate 1           -- retrace every radiance cache probe every frame (kept on for all
//                                                        frames: one frame alone caches the still-empty surface cache)
//   r.Lumen.ScreenProbeGather.Temporal 0, r.LumenScene.Radiosity.Temporal 0, r.Lumen.Reflections.Temporal 0
//                                                     -- no history blending, so stale frames do not linger
// Then HistoryFrames more frames run with the cvars handed back, so the temporal filters hold converged history before the
// settle reports done. CardCaptureFactor 1 with an unlimited card count crashed the GPU with 4 PIE clients;
// CardCaptureFactor 4 bounds each frame's capture work by area whatever the card count; once the GPU has been over its
// video memory budget (paging) the recipe stays off until the play session ends, since its extra work can hang the
// device and the budget swings back and forth across its limit as worlds stream. The recipe is
// applied whatever the project's default GI method, since a post-process volume can turn Lumen on for a view; with Lumen
// off nothing reads these cvars. A fixed frame count is a measured heuristic: Lumen's pending-work counts are not
// exposed outside the renderer, so "every card captured" cannot be checked from here.
// Camera cuts do not need it: every loaded level is already in Lumen's world caches, and only per-view history (TSR,
// screen probes) resets, which recovers in 1-2 frames on its own. For the same reason a capture requests no settle of its
// own while every world it films is still settled (IsSettled): nothing new has entered it since the last settle ended.
//
// The settle is shared: StartSession, a capture and a render-mode switch all request the same one, which runs once, so
// overlapping requests never fight over the cvars. OnSettle and OnSettleEnded tell a running capture about every settle,
// whoever asked, so the frames it spans can be flagged.
namespace UE::PlayCheck::LightingSettle
{
	// Frames each affected world's scene renders under the recipe, counted after the request.
	inline constexpr int32 SettleFrames = 4;
	// Frames each affected world's scene renders after the recipe is handed back, while the temporal filters accumulate
	// settled history.
	inline constexpr int32 HistoryFrames = 2;
	// Engine frames each phase waits for a world that does not render (a minimized window, world rendering off) before
	// giving up on it.
	inline constexpr int32 MaxWaitFrames = 120;

	// Starts the settle, or restarts it when one is running (every affected world's count starts again). Reason names the
	// cause in logs and manifests ("capture_start", "session_start", "level_streamed", "render_mode_changed"). Worlds are
	// the worlds the new content is in; when no game viewport draws any of them (a dedicated server, a Headless client)
	// nothing happens. Otherwise the settle lasts until every world a game viewport draws has rendered SettleFrames
	// frames under the recipe, since the recipe changes them all. Requests after the first in one engine frame join it.
	void Request(const TCHAR* Reason, TConstArrayView<const UWorld*> Worlds);

	// Whether a settle is running: the recipe applied, or its history frames still accumulating.
	bool IsActive();

	// Whether no settle is running and every world in Worlds that a game viewport draws has settled since its last new
	// content: a settle ended with it counted, and no level has been added to it since. False until the first settle of a
	// play session ends, and for a world no viewport drew while one ran. Content that arrives without a level (an actor
	// spawned) is not tracked.
	bool IsSettled(TConstArrayView<const UWorld*> Worlds);

	// Whether settles run without the recipe: true from the first over-budget reading until the play session ends.
	bool IsRecipeSuppressed();

	// Turns the recipe back on: a new play session starts with a fresh memory budget. Bound to the editor's PIE begin.
	void BeginPlaySession();

	// The reason of the settle running now, so a listener subscribing mid-settle can record it; null when none runs.
	const FString* GetActiveReason();

	// OnSettle is broadcast on every Request that starts or restarts the settle, with its reason and engine frame (counted
	// as under it, since that frame may already show the new content). OnSettleEnded gives the first engine frame no
	// longer under it.
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSettle, const FString& /*Reason*/, int64 /*FirstEngineFrame*/);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnSettleEnded, int64 /*EndEngineFrame*/);
	FOnSettle& OnSettle();
	FOnSettleEnded& OnSettleEnded();

	// Accepts requests again after a Shutdown. Called at module startup: the service's state is function-static, so it
	// outlives a module unload and reload in the same process.
	void Startup();

	// Hands the recipe back, stops the settle and refuses every later Request. Called at the end of module shutdown, so
	// nothing torn down after it can leave a ticker or delegate pointing into the unloaded module.
	void Shutdown();
}
