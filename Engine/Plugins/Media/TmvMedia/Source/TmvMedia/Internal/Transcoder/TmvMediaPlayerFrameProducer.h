// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Range.h"
#include "Misc/Optional.h"
#include "RenderCommandFence.h"
#include "Transcoder/TmvMediaFrameProducer.h"
#include "Transcoder/TmvMediaTranscodeJob.h"

#include "TmvMediaPlayerFrameProducer.generated.h"

class FTmvMediaPlayerFrameProducerResource;
namespace UE::TmvMedia::Private { class FDeliveredSamplesSink; }
class IMediaTextureSample;
class UMediaPlayer;
class UMediaSource;
class UTmvMediaTranscodeMediaTexture;
enum class EMediaEvent;
struct FRHITextureDesc;
struct FTmvMediaFrameTimeInfo;

/**
 * Transcoding Frame Producer Stage implementation using a media player and media texture.
 * 
 * This will control the player using block on range in order to produce each frame of the sequence.
 * It also uses the media texture rendering callback to capture the rendered media samples and
 * feed it to the following transcoder stage (which should be the converter).
 *
 * The media clock ticks the player and the media texture once per engine frame, so on its own the job reads one frame
 * per tick. For a player whose facade picks one sample per block range (V2 timing), the producer drives both itself
 * within each tick (see PumpFrames), and reads as fast as the player decodes.
 *
 * Refactor notes:
 * - The player controller aspect could be made into its own class to be more reusable.
 * - The media texture sample capture could also be made into its own class, for the same reason.
 */
UCLASS(MinimalAPI)
class UTmvMediaPlayerFrameProducer : public UTmvMediaFrameProducer
{
	GENERATED_BODY()
public:
	UTmvMediaPlayerFrameProducer();

	//~ Begin UTmvMediaTranscodeStage
	virtual bool Start(UTmvMediaTranscodeJob* InParentJob) override;
	virtual void RequestStop(UTmvMediaTranscodeJob* InParentJob) override;
	virtual void Tick(UTmvMediaTranscodeJob* InParentJob, const FTmvMediaTranscodeJobTime& InTime) override;
	//~ End UTmvMediaTranscodeStage

protected:
	/** Sub-Tick function that handles the "playing" state. */
	void HandlePlaying(UTmvMediaTranscodeJob* InParentJob, const FTmvMediaTranscodeJobTime& InTime, float InDeltaTime);

	/**
	 * Within a time budget, fetches the frame of the block range through the player facade, has the media texture render
	 * it, and moves the block range on, frame after frame, instead of waiting for the media clock's next tick. Render
	 * commands run in order, so each frame is captured before the next one replaces it in the media texture.
	 */
	void PumpFrames(UTmvMediaTranscodeJob* InParentJob, const FTmvMediaTranscodeJobTime& InTime);

	/**
	 * Moves the block range to the frame after the one at InSampleTime and reports progress, or completes the media at
	 * the end of the playback range.
	 * @return false once the media is completed.
	 */
	bool MoveToNextFrame(UTmvMediaTranscodeJob* InParentJob, const FTimespan& InSampleTime, const FTimespan& InFrameDuration);

	/** Ends frame production on the player side: the remaining frames finish in the later stages. */
	void CompleteMedia();

	/** Opens the media player on MediaSource, showing its frames in MediaTexture. */
	bool OpenMediaPlayer();

	/** Opens the job's overlay: a still is uploaded once, a video gets a player of its own. */
	bool StartOverlay(UTmvMediaTranscodeJob* InParentJob);

	/**
	 * Whether the video overlay delivered its first frame, which is then drawn over the first frame. Fails the job if the
	 * overlay's player can't be stepped (see StepOverlay).
	 */
	bool TryReadyOverlay(UTmvMediaTranscodeJob* InParentJob);

	/**
	 * Fetches the video overlay's block range frame through its facade and renders it, as PumpFrames does. Needs a player
	 * with V2 timing: with V1, the facade delivers samples only on the media clock's tick.
	 */
	void StepOverlay();

	/**
	 * Has the video overlay's media texture show its frame at InOutputTime (from the start of the output), by the
	 * overlay's end behaviour. Called when the block range moves to the frame at that time, before the player can
	 * deliver it, so the overlay renders before the frame it is drawn over.
	 */
	void SyncOverlay(const FTimespan& InOutputTime);

	/** Shows or hides the overlay on the frames captured from now on. */
	void SetOverlayVisible(bool bInVisible);

	/** The video overlay player's failure to open. */
	void HandleOverlayMediaEvent(EMediaEvent InEvent);

	/** Releases the overlay's player and texture. */
	void CloseOverlay();

	/**
	 * Caps MaxProcessingFrames to what memory can hold, from the per-frame readback footprint. No-op
	 * until the resource reports a size (after the first frame renders), and applied only once.
	 *
	 * Deliberately one-shot. Free memory has the in-flight frames subtracted from it, so re-measuring
	 * once the job is running reads its own footprint back as external pressure and ratchets the
	 * ceiling down. See the comment on the definition.
	 */
	void TryApplyMemoryAwareConcurrencyLimit(UTmvMediaTranscodeJob* InParentJob);

	/**
	 * MaxProcessingFrames, or the number of frames the job encodes from the playback range when that is fewer: the frames
	 * the encoders share the hardware threads between.
	 */
	int32 GetFramesInFlight(const UTmvMediaTranscodeJob* InParentJob) const;

	/**
	 * When the player delivered a sample without pixels newer than the last rendered one (an image sequence's filled
	 * gap), which the media texture does not render, captures the frame the media texture still shows, as the player
	 * shows it. Without this, the producer would wait for that frame until it times out.
	 */
	void TryCaptureHeldFrame(const FTimespan& InRenderedSampleTime);

	/**
	 * Fails the job if the render thread refused a frame readback for lack of memory. Polled every
	 * tick, though the flag behind it can only be set when the per-frame footprint changes - the first
	 * frame, or a resolution/format change - so this catches a frame that never fit, not pressure that
	 * arrives later. Failing is the only safe response: refusing the readback drops that frame from the
	 * output, and the play head has already advanced past it by this point.
	 * @return true if the job was failed.
	 */
	bool TryFailOnInsufficientMemory(UTmvMediaTranscodeJob* InParentJob);

	/** CLose the player and associated resources. */
	void Close(const UTmvMediaTranscodeJob* InParentJob);

	/**
	 * Stops the stage once the captures queued before the stop have run and the frames it handed to the converter and
	 * encoder are done, as they use the job.
	 * @return true if the stage has stopped.
	 */
	bool TryFinishStopping(UTmvMediaTranscodeJob* InParentJob);

	/** Queries playback range, frame rate, frame duration, from the player if available. */
	void TryUpdateMediaInfo();

	/** Queries the player for the playback range, if it is available, will update local value. */
	void TryUpdatePlaybackRange();

	/** Queries the player for the frame duration, if it is available, will update local value. */
	void TryUpdateFrameDuration();

	/** Internal MediaPlayer's OnMediaClosed callback function. */
	UFUNCTION()
	void OnMediaClosed();

	/** Internal MediaPlayer's OnMediaOpened callback function. */
	UFUNCTION()
	void OnMediaOpened(FString InURL);

	/** Internal MediaPlayer's OnMediaOpenFailed callback function. */
	UFUNCTION()
	void OnMediaOpenFailed(FString InURL);

	/** Internal MediaPlayer's OnEndReached callback function. */
	UFUNCTION()
	void OnMediaEndReached();

	/** Internal MediaPlayer's OnPlaybackResumed callback function. */
	UFUNCTION()
	void OnMediaResumed();

	/** Internal MediaPlayer's OnPlaybackSuspended callback function. */
	UFUNCTION()
	void OnMediaSuspended();

	/** Internal MediaPlayer's OnSeekCompleted callback function. */
	UFUNCTION()
	void OnMediaSeekCompleted();

	/** Internal MediaPlayer's OnTracksChanged callback function. */
	UFUNCTION()
	void OnMediaTrackChanged();

	/** Internal MediaPlayer's OnBufferingStart callback function. */
	UFUNCTION()
	void OnMediaBuffering();

	/** Internal MediaPlayer's OnBufferingCompleted callback function. */
	UFUNCTION()
	void OnMediaBufferingCompleted();

	/**
	 * Handler for the player's low-level event multicast (FOnMediaEvent). Unlike the UFUNCTION
	 * OnMediaOpened, this fires early enough during media open processing that a Seek issued
	 * here lands before any auto-emitted first sample. Mirrors the seek-on-open pattern used by
	 * FMovieSceneMediaData::HandleMediaPlayerEvent.
	 */
	void HandleMediaPlayerEvent(EMediaEvent Event);

	/** Used to read in media. */
	UPROPERTY()
	TObjectPtr<UMediaPlayer> MediaPlayer;

	/** Media Texture for the player. */
	UPROPERTY()
	TObjectPtr<UTmvMediaTranscodeMediaTexture> MediaTexture;

	/** Source for the player. */
	UPROPERTY()
	TObjectPtr<UMediaSource> MediaSource;

	/** A video overlay's player, stepped by SyncOverlay to each frame's time. */
	UPROPERTY()
	TObjectPtr<UMediaPlayer> OverlayPlayer;

	/** Media texture the video overlay's player renders into. */
	UPROPERTY()
	TObjectPtr<UTmvMediaTranscodeMediaTexture> OverlayTexture;

	/** Source for the overlay's player. */
	UPROPERTY()
	TObjectPtr<UMediaSource> OverlaySource;

	/** Render Resource for the frame producer. */
	TSharedPtr<FTmvMediaPlayerFrameProducerResource> ProducerResource;

	/** The render resource of a stopping stage, until the frames it submitted are done. */
	TSharedPtr<FTmvMediaPlayerFrameProducerResource> StoppingResource;

	/** Passed once the render thread has run the commands queued before the stop, captures and their cancellation. */
	FRenderCommandFence StoppingFence;

	/** How long a frame is. */
	FTimespan MediaFrameDuration;

	/** Media Frame Rate */
	FFrameRate MediaFrameRate;

	/** The job's frame rate override, which the frames are output at instead of MediaFrameRate. */
	TOptional<FFrameRate> FrameRateOverride;

	/** Copy of the job's settings, taken when the stage starts. */
	FTmvMediaTranscodeJobSettings JobSettings;

	/** Part of the media the job reads: its playback range, narrowed to the job's trim window. */
	TRange<FTimespan> MediaPlaybackRange;

	/** What we consider to be the start time of the media (derived from the first decoded sample). */
	FTimespan MediaStartTime;
	
	/** The current time we are processing. */
	FTimespan CurrentTime;
	
	/** Keep track of the previous tick's rendered sample time to detect when new frames are rendered. */
	FTimespan PreviousRenderedSampleTime;

	/** Records the samples the player delivers: the last one, and the last one without pixels (see TryCaptureHeldFrame). */
	TSharedPtr<UE::TmvMedia::Private::FDeliveredSamplesSink, ESPMode::ThreadSafe> DeliveredSamplesSink;

	/**
	 * Whether the player reported its end. The media duration can run past the last video frame (a longer audio track
	 * sets a container's duration), so the playback range alone would wait for a frame that never comes.
	 */
	bool bMediaEndReached = false;

	/** Whether the player, having reported its end short of the playback range, was seeked to ask again for the next frame (see HandlePlaying). */
	bool bAskedAgainAfterEnd = false;

	/** Time of the last sample the player had delivered when it was asked again: a later one is the frame asked for. */
	FTimespan AskedAgainAfterSampleTime = FTimespan::MinValue();

	/** Seconds left to wait for the frame asked for again before the media is taken to end at the last one delivered. */
	float AskedAgainTimeRemaining = 0.0f;

	/**
	 * Whether PumpFrames may drive the player: it uses V2 timing and the pump is enabled. The pump starts once the player
	 * can block on a fetch, which it may not while it buffers at the first frame.
	 */
	bool bCanPumpFrames = false;

	/** Whether PumpFrames drives the player. */
	bool bPumpFrames = false;

	/** Time of the last sample moved on to the next frame, by PumpFrames or one frame per tick. */
	FTimespan LastMovedSampleTime = FTimespan::MinValue();

	/** Times of the samples PumpFrames had rendered that the render thread has not captured yet. */
	TArray<FTimespan> PumpedSampleTimesInFlight;

	/** Records the samples the overlay's player delivers. */
	TSharedPtr<UE::TmvMedia::Private::FDeliveredSamplesSink, ESPMode::ThreadSafe> OverlaySamplesSink;

	/** Time of the video overlay's first frame, which plays at the start of the output. */
	FTimespan OverlayStartTime = FTimespan::Zero();

	/**
	 * Where the video overlay ends, from its first frame: its duration, until the player finds no frame before that (a
	 * longer sound track sets a container's duration).
	 */
	FTimespan OverlayEnd = FTimespan::MaxValue();

	/** Output time the looping overlay's current repetition started at. */
	FTimespan OverlayLoopStart = FTimespan::Zero();

	/** Samples the overlay's player had delivered when it last seeked: the ones after are from the new position. */
	uint64 OverlaySeekCount = 0;

	/** Media time of the frame the overlay's player was seeked to: its first after a loop, the one asked for again after a retry. */
	FTimespan OverlayResumeTime = FTimespan::Zero();

	/** Whether the overlay's player was seeked to ask again for a frame it stopped short of (see SyncOverlay). */
	bool bOverlayRetrying = false;

	/** Whether the player delivered the overlay's last frame. */
	bool bOverlayEndFound = false;

	/** Whether the overlay is ready to draw: a still, or a video that delivered its first frame. The player opens after. */
	bool bOverlayReady = true;

	/** Whether the overlay shows on the frames captured from now on, as last sent to the render thread. */
	bool bOverlayVisible = true;

	/** Time of the last sample without pixels a held frame was captured for. */
	FTimespan HeldFrameSampleTime = FTimespan::MinValue();

	/** Maximum number of concurrently processing frames. */
	int32 MaxProcessingFrames = 1;

	/**
	 * Settings-requested ceiling on concurrent in-flight frames (core-capped). MaxProcessingFrames
	 * starts at 1 and opens up to this once the memory-aware limit is computed.
	 */
	int32 RequestedMaxProcessingFrames = 1;

	/** True once TryApplyMemoryAwareConcurrencyLimit has run (needs the first frame's readback size). */
	bool bConcurrencyLimitApplied = false;

	/**
	 * Once the media is completed (MediaCompleted state), this counter keeps track of how many frames still in flight
	 * we are waiting on before the job is completed (other stages).
	 */
	int32 LastSubmittedCount = 0;

	/**
	 * Passed once the render thread has run what was enqueued before the media completed. PumpFrames completes the media
	 * as soon as it has enqueued the last frame's render, and a frame counts as submitted only once that render ran.
	 */
	FRenderCommandFence MediaCompletedFence;

	/** Enum for the frame producer's states. */
	enum class EState
	{
		Closed,
		Opening,
		Open,
		Preparing,
		Playing,
		MediaCompleted,
		NotSupported,
		Failed,
		TimedOut,
		Errored
	};

	/** Current state of the frame producer. */
	EState CurrentState = EState::Closed;

	/** Why the source can't be read, reported as the job's error in place of the generic message when set. */
	FText FailureReason;

	/** Watch dog counter for states that can get stuck and time out. */
	float WatchdogTimeRemaining = 0.0f;
};
