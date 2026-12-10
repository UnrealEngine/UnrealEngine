// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "PlayCheckPlayers.h"
#include "PlayCheckSessionTypes.h"
#include "UObject/WeakObjectPtr.h"

class FPlayCheckViewExtension;
class FRenderTarget;
class FViewport;
class UGameViewportClient;
class USkinnedMeshComponent;
class UWorld;
enum class EVisibilityBasedAnimTickOption : uint8;

// Per-client render modes for a multi-client play session, built only on existing engine settings and hooks:
//
//   Full      the client renders as it always has.
//   Light     LumenGlobalIllumination, LumenReflections and VirtualShadowMapPersistentData are off in that client's
//             own EngineShowFlags, re-asserted every frame, and its secondary screen fraction is capped by
//             playcheck.LightMaxRenderWidth (FPlayCheckViewExtension).
//   Headless  two tiny frames (Light at a 0.05 fraction, which shrinks TSR and fog history), then
//             bDisableWorldRendering and the game instance's local players' view states released; the flag is
//             re-asserted before every world render and once a frame (a minimized window never draws), so a loading
//             screen or SetEnableWorldRendering writing false is undone. HUD and UMG keep drawing. Every skinned mesh
//             of that client's world whose pose or bone refresh depends on being rendered (every tick option but
//             AlwaysTickPoseAndRefreshBones) is lifted to AlwaysTickPoseAndRefreshBones and its update rate
//             optimisations are held off, so it simulates like a rendered one; input is never touched.
//
// The first SetMode to Light or Headless in a play session engages per-window scene-buffer sizing
// (r.SceneRenderTargetResizeMethodForceOverride 1 and r.SceneRenderTargetResizeMethod 0 at ECVF_SetByTemp under this
// controller's tag). Until then nothing is set, bound or changed. A client keeps its mode across map loads
// and seamless travel: its state is keyed by its viewport client, which survives them, and only world-scoped state
// (lifted meshes, tiny frames) goes with the old world. The session ends, and every prior value comes back, when PIE
// ends, the module shuts down, or (outside the editor) no tracked client is left. Every prior is restored only while
// the setting still holds PlayCheck's value; a value some other writer set since is kept. Leaving Headless while a
// loading screen holds bDisableWorldRendering true hands back false: PlayCheck can't see a true written over its own.
//
// Creation-time setups: StartSession, or a saved UPlayCheckSessionPreset on a plain Play, hands over per-player setups,
// and AddClient adds one for the late-joining client it requests.
// As each PIE client's viewport is created (UGameViewportClient::OnViewportCreated, before BeginPlay and before its
// first frame) its render mode is applied -- a Headless client's world rendering goes off at once, with no tiny frames,
// since it never rendered -- then its window is placed and, when Headless, minimized. Windows are never closed.
//
// A fixed render size is not a render mode: FSceneViewport::SetFixedViewportSize fixes only the 3D and HUD canvas, so a
// show-UI frame stays window-sized. A capture applies its Resolution itself while it films (PlayCheckViewportSizing.h),
// and StartSession's window rects set each client's window size.
//
// Owned by FPlayCheckModule; game thread only.
class FPlayCheckRenderModes
{
public:
	FPlayCheckRenderModes();
	~FPlayCheckRenderModes();

	FPlayCheckRenderModes(const FPlayCheckRenderModes&) = delete;
	FPlayCheckRenderModes& operator=(const FPlayCheckRenderModes&) = delete;

	// Switches Player to Mode. False, with an error naming the player, for a player with no viewport. At window creation
	// a Headless client's world rendering goes off at once, without the tiny frames.
	bool SetMode(const FPlayCheckPlayer& Player, EPlayCheckRenderMode Mode, FString& OutError, bool bAtWindowCreation = false);

	// StartSession's setups for the session it is about to request, applied to each client as its window is created.
	void SetPendingSetups(TConstArrayView<FPlayCheckSessionClient> Setups);

	// AddClient's setup for the late-joining client it is about to request, applied as that client's window is created.
	// Added to the pending setups, replacing any for the same player, without touching what is already applied.
	void AddPendingSetup(const FPlayCheckSessionClient& Setup);

	// Whether Player's pending setup has been fully applied: its client's window was created, and any rect it had was
	// for a floating window.
	bool IsSetupFullyApplied(int32 Player) const;

	// For an AddClient that failed before the editor created a world context with Player's number: drops its pending
	// setup, so a client that arrives later with that number (the toolbar's Add Client) doesn't inherit it. A setup
	// already applied, or one AddClient did not add, is left. True when one was dropped.
	bool RemoveUnappliedAddClientSetup(int32 Player, const TCHAR* Reason);

	// Forgets the pending setups (StartSession's or the preset's); the play session ended or never started.
	void ClearPendingSetups(const TCHAR* Reason);

	// The player numbers of pending setups not fully applied so far: no client with that number has had its window
	// created, or its rect was for the client in the level editor's viewport.
	TArray<int32> GetUnappliedSetupPlayers() const;

	// The player numbers whose pending setup is Headless.
	TArray<int32> GetPendingHeadlessPlayers() const;

	// The client's live mode; Full for a client no SetMode has touched.
	EPlayCheckRenderMode GetMode(const UGameViewportClient& ViewportClient) const;

	// The secondary screen fraction last applied to the client's view family; 1 for a Full client.
	float GetLastSecondaryFraction(const UGameViewportClient& ViewportClient) const;

	// True from the first SetMode of a play session until the session ends.
	bool IsManagingSession() const { return bManagingSession; }

	// For FPlayCheckViewExtension. Whether Viewport is a PIE or -game client's game viewport.
	bool IsPlayViewport(const FViewport& Viewport) const;

	// For FPlayCheckViewExtension. The cap on the secondary screen fraction of the view family drawn into
	// RenderTarget (a Light client: LightMaxRenderWidth over the viewport width; a Headless client's tiny frames:
	// 0.05), or 1 when the client is not capped.
	float GetSecondaryFractionCap(const FRenderTarget& RenderTarget, int32 LightMaxRenderWidth) const;

	// For FPlayCheckViewExtension. The fraction the family drawn into RenderTarget ended up with.
	void RecordAppliedSecondaryFraction(const FRenderTarget& RenderTarget, float AppliedFraction);

	// A world is being torn down (PIE end, LoadMap, seamless travel): only what belongs to that world is dropped (its
	// lifted meshes, the tiny frames and recorded fraction of the clients drawing it). Each client keeps its mode, held
	// on its viewport client, which outlives the world. Clients whose viewport client is gone are forgotten, and
	// outside the editor the session ends once none is left.
	void OnWorldBeginTearDown(const UWorld& World);

	// Restores every client and the managed cvars and unbinds everything. Idempotent.
	void EndSession(const TCHAR* Reason);

	// The secondary fraction a Headless client's two tiny frames render at.
	static constexpr float TinyFrameSecondaryFraction = 0.05f;

	// The frames a client switched to Headless renders at TinyFrameSecondaryFraction before its world rendering is off.
	static constexpr int32 TinyFrameCount = 2;

private:
	struct FClientState
	{
		TWeakObjectPtr<UGameViewportClient> ViewportClient;
		int32 PlayerNumber = INDEX_NONE;
		EPlayCheckRenderMode Mode = EPlayCheckRenderMode::Full;

		// The three Light show flags as they were before PlayCheck turned them off, while it holds them off.
		bool bShowFlagsHeld = false;
		bool bPriorLumenGlobalIllumination = true;
		bool bPriorLumenReflections = true;
		bool bPriorVirtualShadowMapPersistentData = true;
		bool bShowFlagOverrideLogged = false;

		// bDisableWorldRendering as some other writer last wanted it, while PlayCheck holds it true.
		bool bWorldRenderingHeld = false;
		bool bPriorDisableWorldRendering = false;
		bool bWorldRenderingOverrideLogged = false;

		// Tiny frames left before a Headless client's world rendering goes off.
		int32 TinyFramesRemaining = 0;

		float LastSecondaryFraction = 1.0f;
		bool bAnimTickWalkLogged = false;
		FDelegateHandle BeginDrawHandle;
	};

	int32 FindClientIndex(const UGameViewportClient& ViewportClient) const;
	int32 FindClientIndexByRenderTarget(const FRenderTarget& RenderTarget) const;

	void BeginManagedSession();
	void ReleaseManagedCVars();

	void HoldLightShowFlags(FClientState& State, UGameViewportClient& ViewportClient);
	void ReassertLightShowFlags(FClientState& State, UGameViewportClient& ViewportClient);
	void RestoreLightShowFlags(FClientState& State, UGameViewportClient& ViewportClient);

	void EngageHeadless(FClientState& State, UGameViewportClient& ViewportClient);
	void ReassertWorldRenderingOff(FClientState& State, UGameViewportClient& ViewportClient);
	void RestoreWorldRendering(FClientState& State, UGameViewportClient& ViewportClient);

	// Restores everything the client's state holds and unbinds its draw hook; the caller removes the state.
	void RestoreClient(FClientState& State, const TCHAR* Reason);

	void OnClientBeginDraw(TWeakObjectPtr<UGameViewportClient> WeakViewportClient);

	// UGameViewportClient::OnViewportCreated: GEngine->GameViewport is the new client.
	void OnViewportCreated();

	// Binds the per-tick mesh walk while any client is Headless, and unbinds it otherwise.
	void UpdateAnimTickHook();
	void OnWorldPreActorTick(UWorld* World, ELevelTick TickType, float DeltaSeconds);

	// Gives every mesh lifted in World (every world when null) its prior tick option and update rate optimisations
	// back, each only while it still holds the forced value.
	void RestoreForcedAnimTicks(const UWorld* World, const TCHAR* Reason);

	TArray<FClientState> Clients;

	bool bManagingSession = false;
	const FName ManagedCVarTag;
	TArray<FString> ManagedCVarPriorValues;

	TSharedPtr<FPlayCheckViewExtension, ESPMode::ThreadSafe> ViewExtension;

	// What the Headless mesh walk forced on one skinned mesh, and the value it found there before.
	struct FForcedMeshPriors
	{
		bool bTickOptionForced = false;
		EVisibilityBasedAnimTickOption PriorTickOption{};
		bool bUpdateRateOptimizationsForced = false;
	};

	FDelegateHandle PreActorTickHandle;
	TMap<TWeakObjectPtr<USkinnedMeshComponent>, FForcedMeshPriors> ForcedMeshPriors;
	// GFrameCounter of the last mesh walk: one walk a frame covers every Headless world.
	uint64 LastMeshWalkFrame = MAX_uint64;

#if WITH_EDITOR
	FDelegateHandle PieEndHandle;
#endif

	enum class EPendingSetupSource : uint8
	{
		None,
		StartSession,
		Preset,
		// Only AddClient's setups: the session itself started with none.
		AddClient
	};
	EPendingSetupSource PendingSetupSource = EPendingSetupSource::None;
	TArray<FPlayCheckSessionClient> PendingSetups;
	TSet<int32> FullyAppliedSetupPlayers;
	// The players whose pending setup AddClient added, whatever the session's own setups came from.
	TSet<int32> AddClientSetupPlayers;
	FDelegateHandle ViewportCreatedHandle;
};
