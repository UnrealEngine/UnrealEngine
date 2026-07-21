// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Features/IModularFeature.h"
#include "UObject/NameTypes.h"

class AActor;

/** Fired by the game whenever replay playback pause state changes (true = paused). */
DECLARE_MULTICAST_DELEGATE_OneParam(FReplaySpectatorPauseChanged, bool /*bPaused*/);

/**
 * Modular feature bridging the engine-side camera-move recording flow to a game's replay system,
 * whose camera types and view-driving actors are game-specific.
 *
 * The bridge serves both ends of the feature:
 *   - Recording: GetCameraActorToRecord() supplies the actor whose transform/camera the recorder
 *     hands to Take Recorder, and OnCameraModeChanged() lets the recorder stop when the spectator
 *     switches modes mid-capture so each recorded move stays bound to a single camera.
 *   - Playback: OnCameraMovePlaybackStarted()/OnCameraMovePlaybackStopped() let the game take whatever
 *     action makes the played-back LevelSequence's camera-cut own the view instead of the game's
 *     spectator camera overwriting it (e.g. switching the spectator into a Sequencer camera mode).
 */
class IReplaySpectatorCameraBridge : public IModularFeature
{
public:
	virtual ~IReplaySpectatorCameraBridge() = default;

	/** Stable name used to register and look up this modular feature. */
	static FName GetFeatureName()
	{
		static const FName Name("ReplaySpectatorCameraBridge");
		return Name;
	}

	/**
	 * The actor backing the spectator's current camera mode, recorded as the camera-move source.
	 * Must carry a UCameraComponent for Take Recorder to emit a camera-cut track. Returns nullptr
	 * when the current mode has no recordable camera actor (the recorder then aborts the capture).
	 */
	virtual AActor* GetCameraActorToRecord() const = 0;

	/** Fired by the game when the spectator camera mode changes; the recorder stops the active capture. */
	virtual FSimpleMulticastDelegate& OnCameraModeChanged() = 0;

	/**
	 * Multicast fired from the game whenever replay pause state changes. The recorder subscribes between
	 * OnCameraRecordingArmed and OnCameraRecordingDisarmed: it starts the capture on unpause, stops on pause.
	 */
	virtual FReplaySpectatorPauseChanged& OnReplayPauseChanged() = 0;

	/**
	 * Called when a camera recording is armed. The game starts watching the spectator and forwards its
	 * pause changes to OnReplayPauseChanged and its camera-mode changes to OnCameraModeChanged.
	 */
	virtual void OnCameraRecordingArmed() = 0;

	/** Called when the camera recording is disarmed (stopped); the game ends the forwarding it began. */
	virtual void OnCameraRecordingDisarmed() = 0;

	/**
	 * Called when playback of a recorded camera move starts. The game should take whatever action makes
	 * the move's camera-cut own the view.
	 */
	virtual void OnCameraMovePlaybackStarted() = 0;

	/** Called when camera-move playback ends; the game restores whatever it changed on start. */
	virtual void OnCameraMovePlaybackStopped() = 0;
};
