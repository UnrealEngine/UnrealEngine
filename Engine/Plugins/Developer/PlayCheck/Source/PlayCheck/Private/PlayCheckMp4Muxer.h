// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

// FPlayCheckMp4Muxer: a minimal, self-contained Media Foundation IMFSinkWriter wrapper that
// muxes an already-encoded H.264 elementary stream (Annex-B NAL units, as produced by the
// NVENC encoder) into a real .mp4 container WITHOUT transcoding. Modeled on the engine's
// FWmfMp4Writer (WindowsPlatformFeatures) but with no dependency on the deprecated AVEncoder
// module -- it takes raw NAL bytes + a timestamp + a keyframe flag and writes them through.
//
// All calls must come from a single thread (the realtime recorder drives it from the game
// thread). Windows-only; on other platforms every method is a no-op returning false so the
// recorder soft-fails the mp4 and still delivers PNG frames + contact sheets.
class FPlayCheckMp4Muxer
{
public:
	// Constructor/destructor are out-of-line (defined in the .cpp) because FImpl is an
	// incomplete pimpl here -- TUniquePtr<FImpl> must be instantiated where FImpl is complete.
	FPlayCheckMp4Muxer();
	~FPlayCheckMp4Muxer();

	FPlayCheckMp4Muxer(const FPlayCheckMp4Muxer&) = delete;
	FPlayCheckMp4Muxer& operator=(const FPlayCheckMp4Muxer&) = delete;

	// Create the sink writer on <name>.partial.mp4 beside AbsoluteMp4Path and declare a single H.264
	// video stream of the given dimensions. Returns false on any COM failure (logged); the caller
	// treats false as "mp4 unavailable" and continues with the PNG path. Once per muxer: a failed one
	// is not retried on the same instance.
	bool Initialize(const FString& AbsoluteMp4Path, int32 Width, int32 Height, int32 Fps, int32 BitrateBitsPerSecond);

	// Write one encoded frame. TimestampHns / DurationHns are in 100-nanosecond units (MF native).
	bool WriteFrame(const uint8* Data, int32 NumBytes, int64 TimestampHns, int64 DurationHns, bool bIsKeyframe);

	// Flush and close the container, then move it over AbsoluteMp4Path. Safe to call once; subsequent
	// calls are no-ops. A muxer destroyed before its container finalized deletes the partial file; one
	// that finalized but could not be moved keeps it, and Finalize returns false naming it in the log.
	bool Finalize();

	bool IsInitialized() const { return bInitialized; }

private:
	void ReleaseAll();

	bool bInitialized = false;
	bool bMediaFoundationStarted = false;
	bool bFinalized = false;
	// The sink writer finalized the partial file, so it plays whether or not it reached FinalPath.
	bool bContainerComplete = false;
	uint32 StreamIndex = 0;
	FString FinalPath;
	FString PartialPath;

	// Opaque to keep MF headers out of this public header; defined in the .cpp.
	struct FImpl;
	TUniquePtr<FImpl> Impl;
};
