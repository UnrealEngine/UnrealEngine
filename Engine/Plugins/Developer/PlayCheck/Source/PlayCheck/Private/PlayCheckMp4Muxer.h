// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

// What FPlayCheckMp4Muxer::WriteFrame did with one frame.
enum class EPlayCheckMp4MuxWrite : uint8
{
	Written,
	// Before the first keyframe with SPS and PPS, so undecodable; not a failure.
	SkippedBeforeKeyframe,
	// Writing failed (logged); later frames fail too.
	Failed,
};

// FPlayCheckMp4Muxer: a minimal, self-contained Media Foundation IMFSinkWriter wrapper that
// muxes an already-encoded H.264 elementary stream (Annex-B NAL units, as produced by the
// NVENC encoder) into a real .mp4 container WITHOUT transcoding. Modeled on the engine's
// FWmfMp4Writer (WindowsPlatformFeatures) but with no dependency on the deprecated AVEncoder
// module -- it takes raw NAL bytes + a timestamp + a keyframe flag and writes them through.
//
// The container is a FRAGMENTED mp4, a fragment per GOP: a process killed mid-recording leaves a file
// that plays up to its last complete fragment. The sink ignores sample timestamps, so each frame lasts
// until the next one's timestamp.
//
// All calls must come from one thread at a time, in order (the realtime recorder drives it from the
// game thread). Windows-only; on other platforms every method is a no-op that fails, so the
// recorder soft-fails the mp4.
class FPlayCheckMp4Muxer
{
public:
	// Constructor/destructor are out-of-line (defined in the .cpp) because FImpl is an
	// incomplete pimpl here -- TUniquePtr<FImpl> must be instantiated where FImpl is complete.
	FPlayCheckMp4Muxer();
	// Without Finalize, completes the container in its partial file and leaves it unpublished.
	~FPlayCheckMp4Muxer();

	FPlayCheckMp4Muxer(const FPlayCheckMp4Muxer&) = delete;
	FPlayCheckMp4Muxer& operator=(const FPlayCheckMp4Muxer&) = delete;

	// Create the partial file beside AbsoluteMp4Path (ClaimPlayCheckPartialPath). Returns false on any
	// failure (logged); the caller treats false as "mp4 unavailable" and continues with the PNG path.
	// Once per muxer: a failed one is not retried on the same instance.
	bool Initialize(const FString& AbsoluteMp4Path, int32 Width, int32 Height, int32 Fps, int32 BitrateBitsPerSecond);

	// Write one encoded frame; TimestampHns is in 100 ns units. A frame lasts until the next one's timestamp,
	// so DurationHns only sets the last frame's. A timestamp that does not rise is moved just after the
	// previous one (OutWrittenTimestampHns). Frames before the first keyframe with SPS and PPS are skipped, not failed.
	EPlayCheckMp4MuxWrite WriteFrame(const uint8* Data, int32 NumBytes, int64 TimestampHns, int64 DurationHns, bool bIsKeyframe,
		int64* OutWrittenTimestampHns = nullptr);

	// Flush and close the container, then move it over AbsoluteMp4Path. Safe to call once; subsequent
	// calls are no-ops. On failure, including any frame that failed to write, the partial file is kept, and named in the
	// log, unless no frame reached it.
	bool Finalize();

	bool IsInitialized() const { return bInitialized; }
	// True once Finalize flushed a container holding every Written frame, whether or not it then reached AbsoluteMp4Path.
	bool IsContainerComplete() const { return bContainerComplete; }
	// The partial file this muxer created, the only one it deletes; empty once Finalize publishes it.
	const FString& GetPartialPath() const { return PartialPath; }
	const FString& GetPartialNote() const { return PartialNote; }
	// Frames the sink took: the file holds the first this many Written frames. Final once Finalize writes the held one.
	int32 GetFramesWritten() const { return FramesWritten; }
	int32 GetFramesSkippedBeforeKeyframe() const { return FramesSkippedBeforeKeyframe; }
	// Frames moved after the frame before them.
	int32 GetFramesRetimed() const { return FramesRetimed; }

private:
	bool CreateWriter(const uint8* KeyframeData, int32 NumBytes);
	bool HoldFrame(const uint8* Data, int32 NumBytes, int64 TimestampHns, int64 DurationHns, bool bIsKeyframe);
	bool WriteHeldSample(int64 DurationHns);
	bool CompleteContainer();
	void ReleaseAll();

	bool bInitialized = false;
	bool bMediaFoundationStarted = false;
	bool bFinalized = false;
	// The sink writer finalized the partial file with every Written frame, so it plays whole whether or not it reached FinalPath.
	bool bContainerComplete = false;
	// Excludes the held frame; while 0, the partial file holds no footage and is deleted.
	int32 FramesWritten = 0;
	int32 FramesSkippedBeforeKeyframe = 0;
	int32 FramesRetimed = 0;
	// Keyframes refused for lacking SPS and PPS; the first is logged.
	int32 KeyframesWithoutParameterSets = 0;
	// Set once the writer failed after it may have written; no later frame is written.
	bool bWriterFailed = false;
	int32 StreamWidth = 0;
	int32 StreamHeight = 0;
	int32 StreamFps = 0;
	int32 StreamBitrateBitsPerSecond = 0;
	FString FinalPath;
	FString PartialPath;
	FString PartialNote;

	// Opaque to keep MF headers out of this public header; defined in the .cpp.
	struct FImpl;
	TUniquePtr<FImpl> Impl;
};
