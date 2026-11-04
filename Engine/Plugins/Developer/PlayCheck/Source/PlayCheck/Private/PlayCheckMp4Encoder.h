// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include <atomic>

// What one EncodeFrameSequence call produced. Error is empty unless bSuccess is false; a cancelled
// encode is not a success, deletes its own partial file and leaves an existing mp4 in place.
struct FPlayCheckMp4EncodeOutcome
{
	bool bSuccess = false;
	bool bCancelled = false;
	FString Error;
	int32 FramesWritten = 0;
	int32 EncodedWidth = 0;
	int32 EncodedHeight = 0;
	double Seconds = 0.0;
};

// Whether Media Foundation's DLLs load, checked once. They are delay-loaded so that the module still loads
// where they are absent (Windows N editions, Server without the Media Foundation feature); every Media
// Foundation call must be behind this.
bool IsPlayCheckMediaFoundationAvailable();

#if PLATFORM_WINDOWS
// The system's description of a COM or Media Foundation HRESULT, for the encoder's and decoder's errors.
FString GetPlayCheckComErrorMessage(const int32 Result);
#endif

// FPlayCheckMp4Encoder: turns top-down 8-bit BGRA frames into an H.264 .mp4 through a Media Foundation
// IMFSinkWriter, using the Microsoft software H.264 encoder (no hardware transform, so no GPU-vendor
// dependency). Frames are timestamped at a fixed rate. An odd source side is padded by one repeated
// edge pixel, so every source pixel is encoded exactly; a source larger than the encoder's maximum is
// scaled down uniformly to fit.
//
// COM and the sink writer are used from ONE thread: the thread that calls Initialize must make every
// later call. WriteFrame, Finalize and the release behind Abandon assert it. Windows-only; elsewhere
// every call fails with LastError set.
class FPlayCheckMp4Encoder
{
public:
	// The largest frame this encoder emits. Microsoft's "H.264 Video Decoder" page documents 4096 x 2304
	// as the maximum resolution Windows decodes (level 5.1); the "H.264 Video Encoder" page states none.
	static constexpr int32 MaxEncodedWidth = 4096;
	static constexpr int32 MaxEncodedHeight = 2304;

	// Out-of-line because FImpl is an incomplete pimpl here, keeping Media Foundation headers out.
	FPlayCheckMp4Encoder();
	~FPlayCheckMp4Encoder();

	FPlayCheckMp4Encoder(const FPlayCheckMp4Encoder&) = delete;
	FPlayCheckMp4Encoder& operator=(const FPlayCheckMp4Encoder&) = delete;

	// Creates the writer on <name>.partial.mp4 beside AbsoluteMp4Path; a file already at AbsoluteMp4Path
	// is not touched until Finalize replaces it. False, with LastError set, on any failure; the caller
	// then calls Abandon.
	bool Initialize(const FString& AbsoluteMp4Path, const int32 SourceWidth, const int32 SourceHeight, const int32 Fps,
		const int32 KeyframeIntervalFrames);

	// Pixels are Width*Height top-down BGRA. A frame whose size differs from the source size given to
	// Initialize is resized to the encoded content size -- the source size, or the scaled-down size for a
	// source over the encoder's maximum -- then padded to even sides like every frame.
	bool WriteFrame(TConstArrayView<FColor> Pixels, const int32 Width, const int32 Height);

	// Flushes and closes the container, then moves the partial file over AbsoluteMp4Path. Once only.
	// False when either step fails; a container that finalized but could not be moved stays at the
	// partial path, the only copy of the footage, and the error names it.
	bool Finalize();

	// Releases everything without finalizing and deletes the partial file, unless Finalize completed
	// the container. A file at AbsoluteMp4Path is left as it was.
	void Abandon();

	int32 GetEncodedWidth() const { return EncodedWidth; }
	int32 GetEncodedHeight() const { return EncodedHeight; }
	int32 GetFramesWritten() const { return FramesWritten; }
	const FString& GetLastError() const { return LastError; }

private:
	void ReleaseAll();
	bool HoldsResources() const;

	FString OutputPath;
	FString PartialPath;
	FString LastError;
	FString RateControlModeName;
	int32 SourceWidth = 0;
	int32 SourceHeight = 0;
	// The source scaled to fit the maximum (equal to the source when it fits), before even padding.
	int32 ContentWidth = 0;
	int32 ContentHeight = 0;
	int32 EncodedWidth = 0;
	int32 EncodedHeight = 0;
	int32 Fps = 0;
	int32 FramesWritten = 0;
	uint32 StreamIndex = 0;
	uint32 OwningThreadId = 0;
	bool bInitialized = false;
	bool bFinalized = false;
	// The sink writer finalized the partial file, so it plays whether or not it reached OutputPath.
	bool bContainerComplete = false;
	bool bComInitialized = false;
	bool bMediaFoundationStarted = false;
	bool bWarnedMismatchedFrameSize = false;
	TArray<FColor> ResizedPixels;

	struct FImpl;
	TUniquePtr<FImpl> Impl;
};

namespace UE::PlayCheck
{
	// Encodes FrameCount frames, asking ProduceFrame for each in order, into AbsoluteMp4Path at Fps. The
	// encoder is initialized with frame 0's size and writes a sibling partial file that replaces
	// AbsoluteMp4Path only once it is complete. bCancelRequested is read before every frame; once set,
	// only the partial is deleted, any existing mp4 is left as it was, and the outcome reports
	// bCancelled. A genuine failure deletes the partial AND any existing mp4, so an older mp4 never
	// reads as the result of an encode that failed -- except a failure after the container completed
	// (Finalize could not publish it): that partial is the only copy of the footage and is kept, named
	// in the error. Runs entirely on the calling thread, which should be a worker: it blocks for the
	// whole encode.
	FPlayCheckMp4EncodeOutcome EncodeFrameSequence(const FString& AbsoluteMp4Path, const int32 FrameCount, const int32 Fps,
		const int32 KeyframeIntervalFrames,
		TFunctionRef<bool(int32 FrameIndex, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError)> ProduceFrame,
		const std::atomic<bool>& bCancelRequested);

	// EncodeFrameSequence on a background UE::Tasks worker, never cancelled, blocking the caller until it
	// finishes. The producer is moved into the task and called only from the worker. Without worker
	// threads the encode runs inline on the caller.
	FPlayCheckMp4EncodeOutcome EncodeFrameSequenceOnWorker(const FString& AbsoluteMp4Path, const int32 FrameCount, const int32 Fps,
		const int32 KeyframeIntervalFrames,
		TUniqueFunction<bool(int32 FrameIndex, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError)>&& ProduceFrame);
}
