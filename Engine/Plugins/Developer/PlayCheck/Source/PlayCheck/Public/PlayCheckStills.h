// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Tasks/Pipe.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include <atomic>

#define UE_API PLAYCHECK_API

// Which frames of a recording to take. Frames and Times name frames one by one; Every adds a stride over a range. The
// selections add up, and a frame named twice is taken once.
struct FPlayCheckFrameSelection
{
	// Frame numbers in the recording's mp4, from 0.
	TArray<int32> Frames;
	// Seconds into the mp4: the frame shown at each.
	TArray<double> Times;
	// Above 0: every Nth frame of the range below, from its first frame.
	int32 Every = 0;
	// The range Every strides over, seconds into the mp4, both ends included; an unset end is the recording's own.
	TOptional<double> FromSeconds;
	TOptional<double> ToSeconds;
};

// The recording a stills call read.
struct FPlayCheckStillsSource
{
	FString Mp4Path;
	// The filmed player's folder, which the stills folder sits in.
	FString Directory;
	// From the run's manifest; empty and INDEX_NONE when no manifest describes the mp4.
	FString Tag;
	FString RunTimestamp;
	FString TimingMode;
	int32 Player = INDEX_NONE;
	// What the mp4 holds: every frame of each whole fragment.
	int32 Mp4FrameCount = 0;
	double Mp4DurationSeconds = 0.0;
	FIntPoint FrameSize = FIntPoint::ZeroValue;
	// How the mp4 stores pixels. "h264_420" is lossy with half-resolution colour: its stills are close to the frames
	// that were filmed, never equal to them.
	FString PixelFormat;
	// Where each still's row came from: "mp4_frames", "frame_timings", or empty when the run kept no row per mp4 frame.
	FString RowSource;
	// No manifest describes the mp4: a recording cut short, or an mp4 named on its own. Its stills carry no rows.
	bool bNoManifest = false;
	// What the join of rows to frames left out: rows are joined by their mp4_frame, or in the order listed when the run
	// is older than that field. Empty when every frame has its row.
	FString Note;
};

// One frame taken from a recording, with what its run recorded for that frame. The clocks keep a capture's sentinels
// (-1) where the row has none.
struct FPlayCheckStill
{
	int32 Mp4Frame = INDEX_NONE;
	double Mp4TimeSeconds = 0.0;
	// The PNG written; empty for a contact sheet's tile.
	FString PngPath;
	int64 EngineFrame = -1;
	double WallClockSeconds = -1.0;
	double WorldElapsedTime = -1.0;
	int32 WorldTickCounter = -1;
	double WorldTimeSeconds = -1.0;
	// The run's own PNG of this frame, in Source.Directory: the row's "file" or "still". Empty unless that file exists,
	// so a run that kept no frame PNG gives none though its rows still name them.
	FString RunFrameFile;
	// The whole row as JSON text; empty when the run kept none for this frame.
	FString RowJson;
};

struct FPlayCheckStillsRequest
{
	// A run directory, one client_<N> folder of it, or an .mp4 in either. Absolute.
	FString Run;
	// The filmed player to read from a run that filmed several; INDEX_NONE where there is one.
	int32 Player = INDEX_NONE;
	FPlayCheckFrameSelection Selection;
};

struct FPlayCheckStillsResult
{
	// Empty when every selected still was written.
	FString Error;
	FPlayCheckStillsSource Source;
	// <Source.Directory>/stills, and the index.json there, which lists what the last call on the recording wrote.
	FString OutputDirectory;
	FString IndexPath;
	// Ascending by frame; on an Error, the stills written before it.
	TArray<FPlayCheckStill> Stills;
};

struct FPlayCheckContactSheetRequest
{
	FString Run;
	// INDEX_NONE on a run directory that filmed several players draws them side by side: a column per player, ascending,
	// and Rows rows, each a moment of the first player's recording with every other player's frame nearest it in wall
	// clock (in each mp4's own time for a moment with no wall clock, or a player with none), in its own shape. Columns
	// is ignored, the sheet is written under the run's own stills folder, and the result's Source is the first player's
	// recording.
	int32 Player = INDEX_NONE;
	// The grid; Columns x Rows tiles at most, spread evenly over the range, fewer when the range holds fewer frames.
	int32 Columns = 4;
	int32 Rows = 3;
	// Seconds into the mp4, both ends included; an unset end is the recording's own.
	TOptional<double> FromSeconds;
	TOptional<double> ToSeconds;
};

struct FPlayCheckContactSheetResult
{
	FString Error;
	FPlayCheckStillsSource Source;
	FString PngPath;
	FString IndexPath;
	FIntPoint Size = FIntPoint::ZeroValue;
	// The grid as drawn: Rows counts the rows used.
	int32 Columns = 0;
	int32 Rows = 0;
	FIntPoint TileSize = FIntPoint::ZeroValue;
	// Row by row from the top left.
	TArray<FPlayCheckStill> Tiles;
};

// Stills and contact sheets decoded from a finished recording's mp4, each frame with the row its run recorded for it.
// The work runs on worker threads, one call at a time; a future completes on the game thread, from Tick. Works on a
// run of any timing mode, and on a recording cut short by a crash, which yields the frames of its whole fragments.
class FPlayCheckStills
{
public:
	UE_API FPlayCheckStills();
	UE_API ~FPlayCheckStills();

	FPlayCheckStills(const FPlayCheckStills&) = delete;
	FPlayCheckStills& operator=(const FPlayCheckStills&) = delete;

	// Game thread. Neither waits for the recording to be read; the first sheet of a session builds the label font's
	// glyph atlas before it returns. A request made with MaxPending waiting, or after Shutdown, completes at once with
	// the reason; anything else at fault in it fails the future later.
	UE_API TFuture<FPlayCheckStillsResult> ExtractStills(const FPlayCheckStillsRequest& Request);
	UE_API TFuture<FPlayCheckContactSheetResult> MakeContactSheet(const FPlayCheckContactSheetRequest& Request);

	// Stops the call in progress at its next frame and every waiting call before it opens its recording, completes every
	// future and refuses every later request.
	UE_API void Shutdown();

	// Completes the futures of finished calls. Game thread.
	UE_API void Tick();

	int32 GetPendingCount() const { return Pending.Num(); }

	static constexpr int32 MaxPending = 16;
	// The most stills one call names or writes.
	static constexpr int32 MaxStillsPerCall = 1000;
	static constexpr int32 MaxGridSide = 16;

private:
	struct FPending;

	// Queues the work MakeWork() returns, or refuses the call at once. MakeWork runs here, only for a call that is queued.
	template <typename ResultType, typename MakeWorkType>
	TFuture<ResultType> Enqueue(const TCHAR* What, const FString& Run, MakeWorkType&& MakeWork);

	TArray<TUniquePtr<FPending>> Pending;
	// One call decodes at a time: each holds a decoder and full frames, and two calls on one recording share its index.
	UE::Tasks::FPipe Pipe;
	TSharedRef<std::atomic<bool>> bCancelRequested;
	bool bShutDown = false;
};

#undef UE_API
