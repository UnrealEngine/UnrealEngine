// Copyright Epic Games, Inc. All Rights Reserved.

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

	/** Realtime timing only: write one PNG still per N frames fed to the encoder (about RecordFps a second). Default 6. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> SampleEvery;

	/** Dense contact-sheet columns. Default 4, 1..64. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> SheetCols;

	/** Dense contact-sheet rows. Default 3, 1..64. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> SheetRows;

	/** Width of the box each dense-sheet tile is fitted into, in pixels. Default 480. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> TileWidth;

	/** Height of the box each dense-sheet tile is fitted into, in pixels. Default 270. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> TileHeight;

	/** Tiles in the single overview sheet spanning the whole run, the sheet to read first. Default 12; 0 writes none. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> OverviewTiles;

	/** Overview tile height in pixels. Default 180. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> OverviewTileHeight;

	/** Overview grid width in tiles. Default 4. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> OverviewCols;

	/** mp4 playback framerate; 0 derives it from the timing. Default 0, at most 240. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> PlaybackFps;

	/** Discard the first N captured frames so temporal history (TSR) converges first. Default 0; bSettleLighting already
	 * settles Lumen before frame 0. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> WarmupFrames;

	/**
	 * Settle Lumen lighting so frames are not washed out or dark after new content appears. Default true: the warm-up
	 * forces Lumen to converge before frame 0 (none of its frames is saved), and lighting that re-settles mid-capture (a
	 * level streaming in, a client leaving Headless) flags its frames "lighting_unsettled" in manifest.json. Leave it on
	 * unless filming Lumen's own convergence.
	 */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<bool> bSettleLighting;

	/**
	 * The size every filmed player's frames and mp4 are, on every timing, as {"x": 1920, "y": 1080}. Default 1920x1080
	 * with bShowUI off; {"x": 0, "y": 0} films each viewport at its own size. Otherwise both even, x 320..4096 and
	 * y 180..2304. The game renders at this size while it is filmed and its window shows the picture scaled, so a UMG HUD
	 * looks larger until the capture ends. Frames hold the 3D view, the HUD canvas, PlayCheck's stamp and input display,
	 * never UMG or debug canvas text (turn bShowUI on for those). A size other than 0,0 is refused with bShowUI on. A
	 * -game window is never resized: it is filmed at its own size (-ResX/-ResY), and an explicit Resolution is refused
	 * there.
	 */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<FIntPoint> Resolution;

	/** Film the viewport as shown, UI included (UMG, ShowDebug text, Slate), at its on-screen size, on every timing, instead of the game's render at Resolution. That size cannot exceed the monitor: a window asked for larger than its monitor is clamped to it, so UI at 3840x2160 needs a monitor that large. Default false. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<bool> bShowUI;

	/** Burn each frame's world and wall clocks into its pixels. Default true. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<bool> bTimecode;

	/** Pixel scale of the burned-in stamp font. Default 3, 1..16. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<int32> TimecodeScale;

	/** Burn the staged camera's lens and the subject's distance and bearing into each frame. Default true; drawn only with timecode on. manifest.json records them either way. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<bool> bCameraTelemetry;

	/** Publish the inputs PlayCheck injected into the filmed player in manifest.json: each frame_timings[] row's input_held, input_events and input_unregistered, and the top-level input object. Default true; false writes them as null. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<bool> bInputData;

	/** Inputs in this capture's pixels. Default true. Realtime timing turns PlayCheck's live input display on for the capture's duration in every filmed window PlayCheck drives, and its mp4 and stills carry it (composited into the frames, or filmed off the screen with bShowUI); Fixed and Dilation timing burn it into the saved frames after capture. */
	UPROPERTY(meta = (PythonReadWrite))
	TOptional<bool> bInputBurnIn;

	/** Player numbers to film, as ListPlayers reports them (Client 2 is 2, 0 is the server or listen host). Default empty, which films the first client. Several write a client_<N> folder each, a cross_client_grid.png and a combined.mp4. A number no live player has, or a player with no viewport (a dedicated server), is refused with the live players listed. */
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

	/** The most recent run delivered; its RunToken is 0 when none has finished yet. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FPlayCheckCaptureResult LastResult;
};

/**
 * Films the running game (PIE or -game) so you can see your own gameplay, animation, camera, VFX or multiplayer change
 * work before calling it done, or record a reported bug. Writes frames, contact sheets, an mp4 and a per-frame
 * manifest.json to read back. Pairs with PlayCheckDriveToolset and PlayCheckCameraToolset; for a plain screenshot or
 * viewport recording use SceneCaptureToolset. In the editor, read the PlayCheck skill (AgentSkillToolset) first.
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
	 * the drive tools, then WaitForCapture. Success only means the files were written: read the manifest and the overview
	 * sheet (GetCaptureImage) to judge what was filmed.
	 * @param Tag Names the run; files land under <Project>/Saved/Capture/<Tag>/<timestamp>[_<Label>]/.
	 * @param Seconds How long to film, greater than 0. Under Fixed timing it is world time: exactly
	 *        Seconds x FixedFps ticks, filming every Every-th one. Under Dilation and Realtime it is wall-clock time.
	 * @param Settings Capture settings to change from their defaults.
	 * @return The run's paths (manifest, overview and contact sheets, mp4, and on Realtime its per-frame index), frame counts, the frames' FrameSize and FrameSource ("render_target" or "on_screen"), and in Clients each filmed player's own files, frame size and source and the staged shots that ended while it was filmed.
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
	 * Completes when the run's files exist -- at once when the run is one of the last 16 delivered.
	 * @param RunToken The token StartCapture returned.
	 * @return The run's result, as Capture returns it.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "PlayCheck")
	static UPlayCheckCaptureAsyncResult* WaitForCapture(int64 RunToken);

	/**
	 * Reports where the capture engine is and the last run it delivered. Starts and changes nothing.
	 * @return The state, the run in flight and the last result.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "PlayCheck")
	static FPlayCheckCaptureStatus GetCaptureStatus();

	/**
	 * Re-composes an existing run's contact sheets, overview and mp4 from the frames already on disk, and
	 * rewrites its manifest.json, e.g. with a different sheet layout. A Fixed or Dilation run's mp4 is re-encoded;
	 * a Realtime run keeps its recorded mp4 and mp4_frames.jsonl untouched (or reports the mp4 missing). Only the
	 * sheet, tile, overview and PlaybackFps settings change the result, though every setting must still be in range.
	 * A run that filmed several players is re-composed one client_<N> folder at a time.
	 * @param RunDirectory A run directory under the project's Saved/Capture directory holding manifest.json: a single-player run, or one client_<N> folder of a multi-player run.
	 * @param Settings Settings to change from their defaults.
	 * @return The re-composed run's result.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Settings = ""), Category = "PlayCheck")
	static UPlayCheckCaptureAsyncResult* Postprocess(const FString& RunDirectory, const TOptional<FPlayCheckCaptureSettings>& Settings = TOptional<FPlayCheckCaptureSettings>());

	/**
	 * Stitches finished runs into one H.264 mp4, re-encoded in-process from their frames: a reel, or two
	 * side by side for a before/after comparison. Blocks until the encode finishes. The output plays at
	 * the first run's rate; a reel takes the first run's size, and side by side scales the second run to
	 * the first's height and holds the shorter run's last frame.
	 * @param Inputs Fixed or Dilation run directories (each holding manifest.json; for a multi-player run, one client_<N> folder), in playback order. An .mp4 file or a Realtime run is refused.
	 * @param bSideBySide False concatenates every input into a reel; true places exactly two side by side.
	 * @param OutputPath Where to write the .mp4, under the project's Saved/Capture directory; empty writes under Saved/Capture/_compose/.
	 * @return The status, the output path, the run directories used, and the frame count, fps and size encoded.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "PlayCheck")
	static FPlayCheckComposeCapturesResult ComposeCaptures(const TArray<FString>& Inputs, bool bSideBySide, const FString& OutputPath = TEXT(""));

	/**
	 * Returns an image a capture wrote -- the overview sheet, a contact sheet or a single frame -- so it
	 * can be looked at directly. An image longer than 2560 pixels on its long edge is scaled down to it,
	 * and its label says so. Read manifest.json and mp4_frames.jsonl as text with a file tool instead.
	 * @param ImagePath Absolute path of a .png or .jpg under the project's Saved/Capture directory, as a capture result reports it.
	 * @return The image, as PNG.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "PlayCheck")
	static FToolsetImage GetCaptureImage(const FString& ImagePath);
};
