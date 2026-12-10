// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckCaptureSubsystem.h"
#include "PlayCheckCaptureTypes.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ToolsetRegistry/ToolsetImage.h"

#include "PlayCheckCaptureToolset.generated.h"

/** Capture settings to change from their defaults. Every field is optional; leave out the ones to keep. */
USTRUCT(BlueprintType)
struct FPlayCheckCaptureSettings
{
	GENERATED_BODY()

	/** Free text appended to the run directory and written to manifest.json, so before/after runs self-describe. Default empty. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<FString> Label;

	/**
	 * How time advances while frames are collected; set it rather than Timing. WorldTime: every engine frame advances
	 * every world of the session exactly 1/Fps times its time dilation, however long it takes to render, so the video
	 * shows each world at the speed it runs at; what the settings below say of Fixed timing holds for it. It is refused
	 * while a custom time step paces the engine (a Movie Render Queue render, the project's CustomTimeStepClassName)
	 * or the console variable t.OverrideFPS is set.
	 * Realtime: recorded at wall-clock speed at Fps, as Realtime timing is; players are filmed on the same engine frames,
	 * each at the wall clock it began at, and a frame one player's recorder loses is missing from that player's mp4 only.
	 * Once set, Timing, FixedFps and RecordFps are not used.
	 */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<EPlayCheckCapturePacing> Pacing;

	/** Read only with Pacing: frames a second. Default 30, 1..240. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> Fps;

	/**
	 * Deprecated, read only without Pacing: Fixed is WorldTime at FixedFps, Realtime is Realtime at RecordFps, and Dilation
	 * is Realtime with the game's own time dilation (SetTimeDilation) in place of Slomo.
	 * How time advances while frames are collected. Default Dilation. Fixed advances the sim exactly 1/FixedFps per
	 * frame: temporally exact, the one to judge animation and gameplay timing with. Dilation takes screenshots at the
	 * world's own pace (slowed only by a Slomo below 1) with an irregular cadence. Realtime hardware-encodes the live
	 * screen and is the only mode that shows GPU-temporal effects (TAA/TSR, GPU particles, motion blur, auto-exposure).
	 */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<EPlayCheckCaptureTiming> Timing;

	/** Fixed timing only: ticks per world second. Default 30, 1..240. The mp4 plays back at FixedFps / Every (real time when Every divides FixedFps) unless PlaybackFps is set. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> FixedFps;

	/** Dilation timing only: the time dilation applied while capturing (0.25 films a quarter-speed sim). Default 1.0. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<float> Slomo;

	/** Dilation and Fixed timing: capture one frame every N rendered frames. Default 1, at most 3600. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> Every;

	/** Realtime timing only: the mp4 cadence and encoder feed rate. Default 30, 1..240. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> RecordFps;

	/** Realtime timing only: the hardware encoder's target bitrate. Default 12000, 1000..200000. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> BitrateKbps;

	/** Deprecated and ignored: a capture writes its mp4 and manifest only; use ExtractStills or MakeContactSheet. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<EPlayCheckCaptureStills> Stills;

	/** mp4 playback framerate; 0 derives it from the timing. Default 0, at most 240. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> PlaybackFps;

	/** Discard the first N captured frames so temporal history (TSR) converges first. Default 0, which starts filming at
	 * once when the capture neither resizes a filmed viewport nor needs to settle lighting. A capture at a Resolution other
	 * than the viewport's size discards at least 8; one whose lighting must settle discards at least that settle's frames
	 * under Fixed and Dilation timing, and under Realtime starts recording once the settle ends. GetCaptureStatus says while
	 * it warms up, and manifest.json records warmup_frames_requested and warmup_frames. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> WarmupFrames;

	/**
	 * Settle Lumen lighting so frames are not washed out or dark after new content appears. Default true: unless every
	 * filmed world has settled since its last new content (the session's start, a level streaming in), the warm-up forces
	 * Lumen to converge before frame 0 (none of its frames is saved), and lighting that re-settles mid-capture (a level
	 * streaming in, a client leaving Headless) flags its frames "lighting_unsettled" in manifest.json. Leave it on unless
	 * filming Lumen's own convergence.
	 */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<bool> bSettleLighting;

	/**
	 * The size every filmed player's frames and mp4 are, on every timing, as {"x": 1920, "y": 1080}. Default 1920x1080
	 * with bShowUI off; {"x": 0, "y": 0} films each viewport at its own size. Otherwise both even, x 320..4096 and
	 * y 180..2304. The game renders at this size while it is filmed and its window shows the picture scaled, so a UMG HUD
	 * looks larger until the capture ends. Frames hold the 3D view, the HUD canvas and PlayCheck's input display,
	 * never UMG or debug canvas text (turn bShowUI on for those). A size other than 0,0 is refused with bShowUI on. A
	 * -game window is never resized: it is filmed at its own size (-ResX/-ResY), and an explicit Resolution is refused
	 * there.
	 */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<FIntPoint> Resolution;

	/** Film the viewport as shown, UI included (UMG, ShowDebug text, Slate), at its on-screen size, on every timing, instead of the game's render at Resolution. That size cannot exceed the monitor: a window asked for larger than its monitor is clamped to it, so UI at 3840x2160 needs a monitor that large. Default false. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<bool> bShowUI;

	/** Publish the inputs PlayCheck injected into the filmed player in manifest.json: each frame_timings[] row's input_held, input_events and input_unregistered, and the top-level input object. Default true; false writes them as null. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<bool> bInputData;

	/** Inputs in this capture's pixels. Default false, so reviewers never take it for game UI; bInputData records the inputs either way. Realtime timing turns PlayCheck's live input display on for the capture's duration in every filmed window PlayCheck drives, and its mp4 carries it (composited into the frames, or filmed off the screen with bShowUI). Fixed and Dilation timing film it the same way; with capture.GpuRecorder 0 they burn it into the saved frames after capture. Off, frames at Resolution leave it out even while a window shows it, but footage filmed off the screen (bShowUI, -game) shows what the window shows: SetInputDisplay false hides it there. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<bool> bInputBurnIn;

	/** Player numbers to film, as ListPlayers reports them (Client 2 is 2, 0 is the server or listen host). Default empty, which films the first client. Several write a client_<N> folder each. A number no live player has, or a player with no viewport (a dedicated server), is refused with the live players listed. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<TArray<int32>> Players;

	void ApplyTo(FPlayCheckCaptureOptions& Options) const;
};

/** Where the capture engine is, and the last run it delivered. */
USTRUCT(BlueprintType)
struct FPlayCheckCaptureStatus
{
	GENERATED_BODY()

	/** The capture engine's lifecycle state. Idle only once the last run's files are complete on disk. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	EPlayCheckCaptureState State = EPlayCheckCaptureState::Idle;

	/** The run in flight, or 0 when nothing is. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int64 ActiveRunToken = 0;

	/** Whether the run in flight is still discarding warm-up frames: it has kept no frame yet, so nothing driven now is filmed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bWarmingUp = false;

	/** The warm-up frames the run in flight discards: its WarmupFrames, raised to 8 when it resized a filmed viewport and, under Fixed and Dilation timing, to the lighting settle's frames when lighting had to settle (a Realtime run instead waits for the settle, while bWarmingUp stays true). 0 when nothing is in flight. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 WarmupFrames = 0;

	/** The WarmupFrames the run in flight was started with. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 WarmupFramesRequested = 0;

	/** The most recent run delivered; its RunToken is 0 when none has finished yet. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FPlayCheckCaptureResult LastResult;
};

/** One screenshot: its file and the frame it shows. */
USTRUCT(BlueprintType)
struct FPlayCheckScreenshotInfo
{
	GENERATED_BODY()

	/** The player whose view it is; -1 for a render target. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 Player = INDEX_NONE;

	/** What was read: "render_target" (the player's viewport as rendered: the 3D view and HUD canvas, no UMG), "on_screen" (the viewport as its window showed it, UI included) or "texture_render_target". */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Source;

	/** The render target's object path; empty for a player's view. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString RenderTarget;

	/** The PNG, under the project's Saved/Capture directory; GetCaptureImage returns it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString PngPath;

	/** The image's size in pixels, which is the source's own: nothing is scaled. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FIntPoint Size = FIntPoint::ZeroValue;

	/** The engine frame the pixels were drawn on: engine_frame in a capture's frame_timings[] rows and mp4_frames.jsonl lines, and the counter drive frames use. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int64 EngineFrame = -1;

	/** A capture row's wall_clock_time for that draw. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double WallClockTime = -1.0;

	/** A capture row's world_elapsed_time; -1 without a world clock. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double WorldElapsedTime = -1.0;

	/** A capture row's world_tick_counter; -1 without a world clock. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 WorldTickCounter = -1;

	/** A capture row's world_time_seconds; -1 without a world. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double WorldTimeSeconds = -1.0;
};

/** What Screenshot and ScreenshotRenderTarget return. */
USTRUCT(BlueprintType)
struct FPlayCheckScreenshotResult
{
	GENERATED_BODY()

	/** One entry per player asked for, ascending by number, or the one render target. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckScreenshotInfo> Screenshots;
};

/** Completes once every PNG of a Screenshot or ScreenshotRenderTarget call is written, or fails naming each one that was not. */
UCLASS(BlueprintType)
class UPlayCheckScreenshotAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	bool SetValue(const FPlayCheckScreenshotResult& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(FPlayCheckScreenshotResult(InValue), Value);
	}

	/** The screenshots written. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckScreenshotResult Value;
};

/** The recording an ExtractStills or MakeContactSheet call read. */
USTRUCT(BlueprintType)
struct FPlayCheckRecordingInfo
{
	GENERATED_BODY()

	/** The mp4 the frames were decoded from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Mp4Path;

	/** The filmed player whose recording it is; -1 when no manifest says. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 Player = INDEX_NONE;

	/** The run's timing mode from its manifest ("fixed", "dilation", "realtime"); empty when no manifest describes the mp4. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString TimingMode;

	/** Frames the mp4 holds: every frame of each fragment that is whole, so a recording cut short by a crash counts what can be read. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 Mp4FrameCount = 0;

	/** Seconds the mp4 plays for. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double Mp4DurationSeconds = 0.0;

	/** The size of every still, the mp4's own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FIntPoint FrameSize = FIntPoint::ZeroValue;

	/** How the mp4 stores pixels. "h264_420" is lossy with half-resolution colour: stills from it are close to the frames that were filmed, never equal to them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString PixelFormat;

	/** Where each still's Row came from: "mp4_frames" (the run's mp4_frames.jsonl), "frame_timings" (manifest.json), or empty when the run kept no row per mp4 frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString RowSource;

	/** True when no manifest describes the mp4 (a recording cut short, or an mp4 named on its own): its stills carry no rows. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bNoManifest = false;

	/** Anything to know about how rows were joined to frames, such as a row count that differs from the frame count; empty when they agree. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Note;
};

/** One frame taken from a recording's mp4, with what its run recorded for that frame. */
USTRUCT(BlueprintType)
struct FPlayCheckStillInfo
{
	GENERATED_BODY()

	/** The frame's number in the mp4, from 0: on Realtime the line of mp4_frames.jsonl with the same mp4_frame, on Fixed and Dilation the frame_timings[] row with the same mp4_frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 Mp4Frame = INDEX_NONE;

	/** When the mp4 shows the frame, in seconds from its start. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double Mp4TimeSeconds = 0.0;

	/** The PNG, under the run's stills folder; GetCaptureImage returns it. Empty for a contact sheet's tile. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString PngPath;

	/** The row's engine_frame; -1 when the run kept no row for this frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int64 EngineFrame = -1;

	/** The row's wall_clock_time; -1 without one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double WallClockTime = -1.0;

	/** The row's world_elapsed_time; -1 without one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double WorldElapsedTime = -1.0;

	/** The row's world_tick_counter; -1 without one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 WorldTickCounter = -1;

	/** The row's world_time_seconds; -1 without one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double WorldTimeSeconds = -1.0;

	/** The run's own frame PNG of the same frame (the row's "file" or "still"), which holds the exact pixels; empty when the run kept none, as once its mp4 is ok. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString RunFrameFile;

	/** The frame's whole row as JSON text: the clocks above, the camera and the input fields. Empty when the run kept none. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Row;
};

/** What ExtractStills returns. */
USTRUCT(BlueprintType)
struct FPlayCheckExtractStillsResult
{
	GENERATED_BODY()

	/** The recording that was read. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FPlayCheckRecordingInfo Recording;

	/** The stills folder: <the player's run folder>/stills. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString OutputDirectory;

	/** index.json in the stills folder: this call's stills, each with its row. The next call on the recording replaces it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString IndexPath;

	/** One entry per frame selected, ascending by frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckStillInfo> Stills;
};

/** What MakeContactSheet returns. */
USTRUCT(BlueprintType)
struct FPlayCheckMakeContactSheetResult
{
	GENERATED_BODY()

	/** The recording that was read. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FPlayCheckRecordingInfo Recording;

	/** The sheet, under the run's stills folder; GetCaptureImage returns it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString PngPath;

	/** index.json in the stills folder: this sheet with its tiles' rows. The next call on the recording replaces it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString IndexPath;

	/** The sheet's size in pixels. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FIntPoint Size = FIntPoint::ZeroValue;

	/** Tiles across. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 Columns = 0;

	/** Rows that hold a tile. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 Rows = 0;

	/** Each tile's size: the frame fitted into 480x270 with its shape kept. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FIntPoint TileSize = FIntPoint::ZeroValue;

	/** The frame each tile shows, row by row from the top left. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckStillInfo> Tiles;
};

/** Completes once every selected still is written, or fails saying why and how many were written. */
UCLASS(BlueprintType)
class UPlayCheckStillsAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	bool SetValue(const FPlayCheckExtractStillsResult& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(FPlayCheckExtractStillsResult(InValue), Value);
	}

	/** The stills written. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckExtractStillsResult Value;
};

/** Completes once the contact sheet is written, or fails saying why. */
UCLASS(BlueprintType)
class UPlayCheckContactSheetAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	bool SetValue(const FPlayCheckMakeContactSheetResult& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(FPlayCheckMakeContactSheetResult(InValue), Value);
	}

	/** The sheet written. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckMakeContactSheetResult Value;
};

/**
 * Films the running game (PIE or -game) so you can see your own gameplay, animation, camera, VFX or multiplayer change
 * work before calling it done, or record a reported bug. Writes an mp4 and a per-frame
 * manifest.json to read back, takes single screenshots of what each player sees without stalling the game, and cuts
 * stills and contact sheets out of a finished run's mp4. Pairs
 * with PlayCheckDriveToolset and PlayCheckCameraToolset; for renderer diagnostic views or an editor viewport use
 * SceneCaptureToolset. In the editor, read the PlayCheck skill (AgentSkillToolset) first.
 */
UCLASS(MinimalAPI)
class UPlayCheckCaptureToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Films the running game for a fixed length and completes once its files exist. Needs a running game (PIE, which
	 * PlayCheckSessionToolset.StartSession starts, or -game): with none, a capture naming no players fails as
	 * no_frames_delivered and one naming players is refused. To drive the player while filming, use StartCapture, then
	 * the drive tools, then WaitForCapture. Success only means the files were written: read the manifest, and a sheet
	 * made with MakeContactSheet (GetCaptureImage), to judge what was filmed.
	 * @param Tag Names the run; files land under <Project>/Saved/Capture/<Tag>/<timestamp>[_<Label>]/.
	 * @param Seconds How long to film, greater than 0. Under Fixed timing it is world time: exactly
	 *        Seconds x FixedFps ticks, filming every Every-th one. Under Dilation and Realtime it is wall-clock time.
	 * @param Settings Capture settings to change from their defaults.
	 * @return The run's paths (manifest, mp4 and its per-frame index), frame counts, the frames' FrameSize and FrameSource ("render_target" or "on_screen"), and in Clients each filmed player's own files, frame size and source and the staged shots that ended while it was filmed.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Settings = ""), Category = "PlayCheck")
	static UPlayCheckCaptureAsyncResult* Capture(const FString& Tag, float Seconds, const TOptional<FPlayCheckCaptureSettings>& Settings = TOptional<FPlayCheckCaptureSettings>());

	/**
	 * Starts a capture and returns at once, so drive and camera tools can run while it films; WaitForCapture
	 * completes once its files exist. Only one run can be in flight, including one still composing its files.
	 * @param Tag Names the run; files land under <Project>/Saved/Capture/<Tag>/<timestamp>[_<Label>]/.
	 * @param Seconds How long to film before it stops itself (see Capture), or 0 to film until StopCapture.
	 * @param Settings Capture settings to change from their defaults.
	 * @return The run token itself, a plain integer rather than an object: keep it and pass it to WaitForCapture, whose result holds the run's files.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Settings = ""), Category = "PlayCheck")
	static int64 StartCapture(const FString& Tag, float Seconds, const TOptional<FPlayCheckCaptureSettings>& Settings = TOptional<FPlayCheckCaptureSettings>());

	/**
	 * Stops the capture in flight. Its files are still being written when this returns; WaitForCapture
	 * completes once they exist.
	 * @return True when a capture was in flight.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "PlayCheck")
	static bool StopCapture();

	/**
	 * Completes when the run's files exist -- at once when the run is one of the last 16 delivered -- or once MaxWaitSeconds
	 * have passed, whichever is first. A run still filming or still writing its mp4 then returns a result
	 * with bStillRunning true and StillRunningState saying where it is, and nothing else filled in: that is not a failure,
	 * so check bStillRunning before reading the files and call WaitForCapture again with the RunToken it returned. Keep each
	 * wait shorter than your tool client's own timeout, since nothing is sent while it waits.
	 * @param RunToken The token StartCapture returned; unset waits on the run in flight, or else the last run delivered.
	 * @param MaxWaitSeconds The longest this call waits, 0..240; 0 reports at once.
	 * @return The run's result, as Capture returns it, or the still-running result.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_RunToken = ""), Category = "PlayCheck")
	static UPlayCheckCaptureAsyncResult* WaitForCapture(TOptional<int64> RunToken, double MaxWaitSeconds = 60.0);

	/**
	 * Reports where the capture engine is, whether the run in flight is still discarding its warm-up frames (drive the
	 * action you film once it is not, or its opening is lost), and the last run it delivered. Starts and changes nothing.
	 * @return The state, the run in flight, its warm-up and the last result.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "PlayCheck")
	static FPlayCheckCaptureStatus GetCaptureStatus();

	/**
	 * Takes a screenshot of what one or several players see, at full size, without stalling the game: the pixels are
	 * copied behind the player's next frame and read back and compressed off the game thread, so it can be called often,
	 * mid-drive and while a capture films. Needs a running game. Fails, writing what it could and naming each failure,
	 * when a player's frame does not come within the timeout.
	 * @param Tag Names the files: <Project>/Saved/Capture/_screenshots/<Tag>_player<N>[_ui]_<pid>_<time>_<n>.png. <time> is
	 *        this editor's first screenshot, and n counts that player's screenshots under the tag from 001, so a tag used
	 *        again and again leaves consecutive frames; a screenshot that fails keeps its number.
	 * @param Players Player numbers as ListPlayers reports them; empty is the first client. One PNG each.
	 * @param bShowUI False: the viewport as rendered, the 3D view and HUD canvas at its render size, which a minimized or
	 *        hidden window still gives. True: the viewport as its window showed it, with UMG, debug text and PlayCheck's
	 *        input display, at its on-screen size; a window that presents nothing (minimized, hidden) times out, and the
	 *        error says where the window is. Such a window holds up no other screenshot.
	 * @param TimeoutSeconds How long to wait for each player's next frame, 0.1..60.
	 * @return Each PNG's path, size and source, and the engine frame and clocks it shows, which join it to a capture's rows.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static UPlayCheckScreenshotAsyncResult* Screenshot(const FString& Tag, const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>(),
		bool bShowUI = false, float TimeoutSeconds = 5.0f);

	/**
	 * Takes a screenshot of a render target texture (a scene capture's, an offscreen camera's) at its own size, as it
	 * stands at the end of the engine frame, without stalling the game. RGBA8, RGB10A2 and RGBA16f targets, any other
	 * format is refused at once; a multisampled target is read as resolved; alpha is written opaque. Linear colour is
	 * sRGB-encoded whatever the format, so one image looks the same in an RGBA8 and an RGBA16f target; colour the target
	 * already holds encoded for display (an sRGB target, a set target gamma) is written as stored.
	 * @param Tag Names the file: <Project>/Saved/Capture/_screenshots/<Tag>_<render target name>_<pid>_<time>_<n>.png,
	 *        <time> and n as for Screenshot.
	 * @param RenderTarget Object path of a loaded UTextureRenderTarget2D (/Game/UI/RT_Minimap.RT_Minimap, or a live object's
	 *        path). Nothing is loaded for it: a path that names no loaded object is refused.
	 * @param TimeoutSeconds How long to wait for a free readback, 0.1..60.
	 * @return One entry: the PNG's path and size, and the engine frame it shows with the first client's world clocks.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "PlayCheck")
	static UPlayCheckScreenshotAsyncResult* ScreenshotRenderTarget(const FString& Tag, const FString& RenderTarget, float TimeoutSeconds = 5.0f);

	/**
	 * Writes single frames of a finished run's mp4 as PNGs, each with the row the run recorded for that frame (clocks,
	 * camera, input), so any moment of a recording can be looked at after the fact. Works on a run of any timing, on one
	 * player of a multi-player run at a time, and on a recording cut short by a crash (the <tag>.partial.mp4 a run leaves
	 * with no manifest), which yields every frame of its whole fragments and no rows. Decodes off the game thread and needs
	 * no running game. Frames, Times and Every add up; a frame named twice is written once; at most 1000 stills a call.
	 * The stills are decoded from lossy H.264 with half-resolution colour (4:2:0): close to the filmed frame, fine for
	 * judging what happened, never pixel-exact, and small coloured UI text stays readable but washed out. For exact
	 * pixels use Screenshot while the game runs, or the run's own frame PNGs (a still's RunFrameFile names one when the
	 * run kept it).
	 * @param Run A run directory under the project's Saved/Capture directory, one client_<N> folder of it, or an .mp4 in either.
	 * @param Player The filmed player to read, for a run directory that filmed several; -1 where there is one.
	 * @param Frames Frame numbers in the mp4, from 0.
	 * @param Times Seconds into the mp4; the frame shown at each is written. A time read off a contact sheet label names that label's frame.
	 * @param Every Above 0, also writes every Nth frame from FromSeconds to ToSeconds.
	 * @param FromSeconds Where Every starts, in seconds into the mp4; negative starts at the first frame. A range given with Every 0 takes every frame of it.
	 * @param ToSeconds Where Every ends, included; negative, or past the end, ends at the last frame.
	 * @return The recording read, the stills folder and its index.json, and each still's path, mp4 frame and time, clocks and whole row.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Frames = "", CPP_Default_Times = ""), Category = "PlayCheck")
	static UPlayCheckStillsAsyncResult* ExtractStills(const FString& Run, int32 Player = -1, const TOptional<TArray<int32>>& Frames = TOptional<TArray<int32>>(),
		const TOptional<TArray<double>>& Times = TOptional<TArray<double>>(), int32 Every = 0, double FromSeconds = -1.0, double ToSeconds = -1.0);

	/**
	 * Composes one contact sheet from a finished run's mp4: up to Columns x Rows frames spread evenly over a time range,
	 * first and last frame of the range included, each fitted into a 480x270 tile and labelled with its mp4 frame number
	 * and time (and its world time when the run recorded one). On a run directory that filmed several players, with
	 * Player -1, the sheet has one column per filmed player, ascending, and Rows rows: each row is one moment, spread
	 * evenly over the first player's recording, and shows every player's frame nearest it in wall clock (in each mp4's
	 * own time for a moment with no wall clock, or a player with none), in its own shape and labelled with the player's
	 * number. Same sources and the same lossy pixels as ExtractStills.
	 * The first sheet of an editor session builds the label font on the game thread before the call returns (about 0.2 s).
	 * @param Run A run directory under the project's Saved/Capture directory, one client_<N> folder of it, or an .mp4 in either.
	 * @param Player The filmed player to read, for a run directory that filmed several; -1 where there is one, or for every player side by side.
	 * @param Columns Grid width in tiles, 1..16; ignored when every player is drawn.
	 * @param Rows Grid height in tiles, 1..16; a range with fewer frames than tiles draws fewer rows.
	 * @param FromSeconds Start of the range in seconds into the mp4; negative starts at the first frame.
	 * @param ToSeconds End of the range, included; negative, or past the end, ends at the last frame.
	 * @return The sheet's path and size, the grid drawn, and each tile's mp4 frame, time, clocks and row.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "PlayCheck")
	static UPlayCheckContactSheetAsyncResult* MakeContactSheet(const FString& Run, int32 Player = -1, int32 Columns = 4, int32 Rows = 3,
		double FromSeconds = -1.0, double ToSeconds = -1.0);

	/**
	 * Returns an image PlayCheck wrote -- a contact sheet, a still or a screenshot -- so it
	 * can be looked at directly. An image longer than 2560 pixels on its long edge is scaled down to it,
	 * and its label says so. Read manifest.json and mp4_frames.jsonl as text with a file tool instead.
	 * @param ImagePath Absolute path of a .png or .jpg under the project's Saved/Capture directory, as a capture result reports it.
	 * @return The image, as PNG.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "PlayCheck")
	static FToolsetImage GetCaptureImage(const FString& ImagePath);
};
