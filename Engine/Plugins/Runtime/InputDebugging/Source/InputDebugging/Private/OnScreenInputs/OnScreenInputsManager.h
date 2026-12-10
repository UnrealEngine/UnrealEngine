// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "CommonInputBaseTypes.h"

#include "Tickable.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AHUD;
class FOnScreenInputProcessor;
class SOnScreenInputsOverlay;
class SWidget;
class UGameViewportClient;
class UCommonInputSubsystem;
struct FOnScreenInputState;

/**
 * Lifecycle owner for the OnScreenInputs debug overlay.
 *
 * A single process-wide FTickableGameObject that:
 *   1. Reconciles the current HUD's DebugDisplay against our "OnScreenInputs"
 *      category once per game-thread tick.  Rising-edge → create state,
 *      register the input processor, add the overlay widget to the game
 *      viewport.  Falling-edge → tear all of that down (see Hide() for the
 *      teardown ordering contract).
 *   2. Drives per-frame state maintenance for the widgets: PruneTrails()
 *      culls thumbstick trail points older than TrailDuration, and
 *      PruneKeyboardLinger() evicts released keycaps whose linger window
 *      has elapsed — the widgets are pure renderers and read the results.
 *
 * NOTE: the tick-once-per-frame boolean check against the HUD is *lifecycle*
 * reconciliation, not input polling.  Actual input capture is fully event
 * driven via FOnScreenInputProcessor.
 *
 * Bootstrap is handled by a FDelayedAutoRegisterHelper in the .cpp
 */
class FOnScreenInputsManager : public FTickableGameObject
{
public:
	/** Access the process-wide instance. Created on first call. */
	static FOnScreenInputsManager& Get();

	/**
	 * Terminal teardown for module shutdown: hides the overlay, clears visibility
	 * intent, and stops ticking. Does nothing if the manager was never constructed,
	 * so it never creates the singleton on the teardown path.
	 */
	static void Shutdown();

	//~ Begin FTickableGameObject interface
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override { return !bShutDown; }
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual bool IsTickableInEditor() const override { return true; }
	virtual ETickableTickType GetTickableTickType() const override { return ETickableTickType::Conditional; }
	//~ End FTickableGameObject interface

private:
	FOnScreenInputsManager();
	~FOnScreenInputsManager();

	/** Non-copyable / non-movable. */
	FOnScreenInputsManager(const FOnScreenInputsManager&) = delete;
	FOnScreenInputsManager& operator=(const FOnScreenInputsManager&) = delete;

	/** Locate the primary HUD in the first game/PIE world.  Returns nullptr if none. */
	AHUD* FindPrimaryHUD() const;

	/** Rising-edge: allocate state, create widget, register processor. */
	void Show();

	/** Falling-edge: unregister processor, remove widget, destroy state. */
	void Hide();

	/** Subscribe the overlay state to CommonInput's authoritative input-method changes. */
	void BindInputMethodChanged();

	/** Remove the CommonInput input-method subscription. */
	void UnbindInputMethodChanged();

	/** Update the overlay panel selection from CommonInput. */
	void HandleInputMethodChanged(ECommonInputType NewInputType);

	/** Drop trail samples older than FOnScreenInputsStyle::TrailDuration seconds. */
	void PruneTrails();

	/** Evict keyboard keys whose linger window has elapsed (see FOnScreenInputState). */
	void PruneKeyboardLinger();

	// Live only while shown.  State is solely owned here (TUniquePtr).  The
	// Overlay and Processor are TSharedPtr because Slate co-owns them while
	// they're registered: the Processor is held by FSlateApplication's
	// pre-processor list until UnregisterInputPreProcessor, and the widget
	// tree is referenced by the viewport until RemoveViewportWidgetContent.
	TUniquePtr<FOnScreenInputState>            State;
	TSharedPtr<FOnScreenInputProcessor>        Processor;
	TSharedPtr<SOnScreenInputsOverlay>         Overlay;

	/**
	 * The outer wrapper widget we built in Show() (an SOverlay containing the
	 * SOnScreenInputsOverlay in a corner-anchored slot) and passed to
	 * AddViewportWidgetContent.  Stored so Hide() can pass the identical
	 * TSharedRef back to RemoveViewportWidgetContent — that call requires the
	 * same shared reference we handed in, not a fresh one.
	 */
	TSharedPtr<SWidget>                        AttachedContainer;

	/**
	 * Weak ref to the viewport we ADDED the overlay to.  Hide() removes from
	 * THIS viewport, not GEngine->GameViewport, so a viewport swap between
	 * Show() and Hide() (PIE restart, viewport recreation) can't cause us to
	 * remove-from-the-wrong-viewport and orphan a widget that still holds a
	 * raw FOnScreenInputState* — see Hide() for the full teardown contract.
	 * TWeakObjectPtr lets us safely detect "the attach-time viewport is gone"
	 * without needing lifetime coordination with UGameViewportClient.
	 */
	TWeakObjectPtr<UGameViewportClient>        AttachedViewport;

	TWeakObjectPtr<UCommonInputSubsystem>     CommonInputSubsystem;
	FDelegateHandle                           InputMethodChangedHandle;

	/**
	 * Persistent "user wants overlay on" flag — survives HUD respawns caused by
	 * map load, seamless travel, or PlayerController re-init.  We restore this
	 * onto every fresh HUD instance we see so the overlay stays visible across
	 * level transitions.  Updated in Tick from the HUD's current DebugDisplay
	 * state so `showdebug OnScreenInputs` still toggles both directions.
	 */
	bool bIntendedVisible = false;

	/** Number of consecutive ticks without a live HUD. */
	int32 NumTicksWithoutHUD = 0;

	/** Set by Shutdown() so no further tick can rebuild the overlay. */
	bool bShutDown = false;

	/**
	 * Last HUD instance we reconciled against.  Comparing the current HUD to
	 * this pointer detects "HUD identity changed" events (map load / respawn)
	 * cheaply — no need for a delegate hook.
	 */
	TWeakObjectPtr<AHUD>                       LastSeenHUD;
};

#endif // !UE_BUILD_SHIPPING
