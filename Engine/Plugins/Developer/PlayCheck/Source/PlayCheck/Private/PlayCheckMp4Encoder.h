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
	// ClaimPlayCheckPartialPath's note on an earlier run's partial file.
	FString Note;
	int32 FramesWritten = 0;
	int32 EncodedWidth = 0;
	int32 EncodedHeight = 0;
	double Seconds = 0.0;
};

// Whether Media Foundation's DLLs load from System32, checked once. They are delay-loaded so that the module still loads
// where they are absent (Windows N editions, Server without the Media Foundation feature); every Media
// Foundation call must be behind this.
bool IsPlayCheckMediaFoundationAvailable();

// What the mp4 at Path holds, read from its top-level boxes.
enum class EPlayCheckMp4Contents : uint8
{
	// Missing, or held open for writing.
	Unreadable,
	// No sample data: empty or header only.
	NoFrame,
	// Sample data in neither a fragment nor a moov-indexed file, as a regular mp4 cut short leaves it: footage players may not open.
	Unindexed,
	// Fragments but no mfra index, as a crash leaves it: plays up to about where it was cut, even within the first fragment.
	Fragments,
	// Finished: fragmented with its mfra index, or a regular mp4.
	Complete,
};
EPlayCheckMp4Contents ReadPlayCheckMp4Contents(const FString& Path);
const TCHAR* DescribePlayCheckMp4Contents(EPlayCheckMp4Contents Contents);

// The new partial path for AbsoluteMp4Path, normally <name>.partial.mp4. An earlier run's file there is deleted if it
// holds no frame, else moved aside to <name>.partial.<date-time>.mp4 without retrying; one that cannot be read, deleted
// or moved stays, and the new file gets a timestamped name instead. OutNote says what was kept; logged as OwnerName.
FString ClaimPlayCheckPartialPath(const FString& AbsoluteMp4Path, const TCHAR* OwnerName, FString& OutNote);
// Whether Filename is one of Tag's partial files as ClaimPlayCheckPartialPath names them, and not a published mp4 whose tag
// happens to contain ".partial.".
bool IsPlayCheckPartialMp4Filename(const FString& Filename, const FString& Tag);

#if PLATFORM_WINDOWS
// The system's description of a COM or Media Foundation HRESULT, for the encoder's and decoder's errors.
FString GetPlayCheckComErrorMessage(const int32 Result);
#endif

// What an FPlayCheckMp4Encoder is opened for beyond its size and rate.
struct FPlayCheckMp4EncoderOptions
{
	// WriteSample blocks while the encoder is behind, so frames queue in the caller, which can count what it drops, rather
	// than without bound inside Media Foundation.
	bool bThrottleWrites = false;
	// The encoder holds no frames back for quality.
	bool bLowLatency = false;
};

// FPlayCheckMp4Encoder: turns top-down 8-bit BGRA frames into an H.264 .mp4 through a Media Foundation
// IMFSinkWriter, using the Microsoft software H.264 encoder (no hardware transform, so no GPU-vendor
// dependency). Frames are timestamped at a fixed rate, or with WriteFrameAt at the caller's times. An odd source side is
// padded by one repeated edge pixel, so every source pixel is encoded exactly; a source larger than the encoder's maximum is
// scaled down uniformly to fit. Frames reach the writer as BT.709 I420, as the container says, so no video processor
// recolours or retimes them. The container is a fragmented mp4, a fragment per keyframe interval, so a process killed
// mid-encode leaves a partial file that plays up to its last complete fragment.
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

	// Creates the writer on a partial file beside AbsoluteMp4Path (ClaimPlayCheckPartialPath); a file already at AbsoluteMp4Path
	// is not touched until Finalize replaces it. False, with LastError set, on any failure; the caller
	// then calls Abandon.
	bool Initialize(const FString& AbsoluteMp4Path, const int32 SourceWidth, const int32 SourceHeight, const int32 Fps,
		const int32 KeyframeIntervalFrames, const FPlayCheckMp4EncoderOptions& Options = FPlayCheckMp4EncoderOptions());

	// Pixels are Width*Height top-down BGRA. A frame whose size differs from the source size given to
	// Initialize is resized to the encoded content size -- the source size, or the scaled-down size for a
	// source over the encoder's maximum -- then padded to even sides like every frame.
	bool WriteFrame(TConstArrayView<FColor> Pixels, const int32 Width, const int32 Height);

	// WriteFrame at the caller's time and duration (100 ns units) rather than the frame index's at the fixed rate. Times must
	// rise. bForceKeyframe starts a GOP at the next frame the encoder takes: this one, or with frames queued ahead of it an
	// earlier one. ReadPlayCheckMp4SyncSamples says where keyframes landed.
	bool WriteFrameAt(TConstArrayView<FColor> Pixels, const int32 Width, const int32 Height, const int64 SampleTimeHns, const int64 DurationHns,
		const bool bForceKeyframe = false);

	// WriteFrameAt with Fill writing the Width x Height top-down BGRA pixels, rows Width apart, into a buffer reused from
	// frame to frame.
	bool WriteFrameInPlaceAt(const int32 Width, const int32 Height, TFunctionRef<void(FColor* OutPixels)> Fill, const int64 SampleTimeHns,
		const int64 DurationHns, const bool bForceKeyframe);

	// WriteFrame of a source-size frame a row at a time, as ConvertBgraRowsToI420 reads it; the source must fit unscaled.
	bool WriteFrameRows(TFunctionRef<const FColor*(int32 Row, FColor* Scratch)> GetRow);

	// Flushes and closes the container, then moves the partial file over AbsoluteMp4Path. Once only.
	// False when either step fails; a container that finalized but could not be moved stays at the
	// partial path, the only copy of the footage, and the error names it.
	bool Finalize();

	// Releases everything without finalizing and deletes the partial file, unless Finalize completed
	// the container. A file at AbsoluteMp4Path, or a partial file an earlier run left, is left as it was.
	void Abandon();

	// Abandon, but the partial file stays whatever it holds, for a caller that reports it (GetPartialPath).
	void AbandonKeepingPartial();

	const FString& GetPartialNote() const { return PartialNote; }
	int32 GetEncodedWidth() const { return EncodedWidth; }
	int32 GetEncodedHeight() const { return EncodedHeight; }
	int32 GetFramesWritten() const { return FramesWritten; }
	const FString& GetLastError() const { return LastError; }
	// Empty until Initialize created the partial file.
	const FString& GetPartialPath() const { return PartialPath; }
	// Samples the H.264 encoder emitted, read as Finalize completes the container; -1 until then or when unknown. Any count
	// but GetFramesWritten means the mp4 does not hold the frames as they were written.
	int64 GetSamplesEncoded() const { return SamplesEncoded; }
	// Whether bForceKeyframe reaches the encoder.
	bool CanForceKeyframes() const { return bCanForceKeyframes; }

private:
	void ReleaseAll();
	bool HoldsResources() const;
	// Writes one sample of the ContentWidth x ContentHeight rows GetRow gives, its right column and bottom row repeated out to the
	// encoded size, converted to I420 straight into the sample's buffer.
	bool WriteSample(const int64 SampleTimeHns, const int64 DurationHns, const bool bForceKeyframe,
		TFunctionRef<const FColor*(int32 Row, FColor* Scratch)> GetRow);

	FString OutputPath;
	// Set only once this encoder created the file, so it never deletes one an earlier run left.
	FString PartialPath;
	FString PartialNote;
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
	bool bCanForceKeyframes = false;
	bool bWarnedForceKeyframeFailed = false;
	int64 SamplesEncoded = -1;
	TArray<FColor> ResizedPixels;
	TArray<FColor> InPlacePixels;

	struct FImpl;
	TUniquePtr<FImpl> Impl;
};

namespace UE::PlayCheck
{
	// Converts ContentWidth x ContentHeight top-down BGRA pixels, rows SourcePitch pixels apart, to limited-range BT.709 I420
	// of the even EncodedWidth x EncodedHeight, repeating the content's right column and bottom row into the rest: at OutI420
	// the luma plane, rows EncodedWidth bytes apart, then the Cb and the Cr planes, rows EncodedWidth / 2 bytes apart, a byte
	// per 2x2 block.
	void ConvertBgraToI420(const FColor* Source, int32 SourcePitch, int32 ContentWidth, int32 ContentHeight, int32 EncodedWidth, int32 EncodedHeight,
		uint8* OutI420);

	// ConvertBgraToI420 of GetRow's rows, each where it is or written into Scratch; GetRow is called from several threads at once.
	void ConvertBgraRowsToI420(TFunctionRef<const FColor*(int32 Row, FColor* Scratch)> GetRow, int32 ContentWidth, int32 ContentHeight,
		int32 EncodedWidth, int32 EncodedHeight, uint8* OutI420);
}

// Whether each sample of the fragmented mp4 at Path is a sync sample (keyframe), in decode order, from its fragments' sample
// flags. False when the file is not a readable single-track fragmented mp4.
bool ReadPlayCheckMp4SyncSamples(const FString& Path, TArray<bool>& OutIsSync);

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

	// EncodeFrameSequence of Width x Height frames: ProduceFrame readies frame FrameIndex, then WriteFrameRows reads it through GetRow.
	FPlayCheckMp4EncodeOutcome EncodeFrameRowsSequence(const FString& AbsoluteMp4Path, const int32 FrameCount, const int32 Fps,
		const int32 KeyframeIntervalFrames, const int32 Width, const int32 Height, TFunctionRef<bool(int32 FrameIndex, FString& OutError)> ProduceFrame,
		TFunctionRef<const FColor*(int32 Row, FColor* Scratch)> GetRow, const std::atomic<bool>& bCancelRequested);

	// EncodeFrameSequence on a background UE::Tasks worker, never cancelled, blocking the caller until it
	// finishes. The producer is moved into the task and called only from the worker. Without worker
	// threads the encode runs inline on the caller.
	FPlayCheckMp4EncodeOutcome EncodeFrameSequenceOnWorker(const FString& AbsoluteMp4Path, const int32 FrameCount, const int32 Fps,
		const int32 KeyframeIntervalFrames,
		TUniqueFunction<bool(int32 FrameIndex, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError)>&& ProduceFrame);
}
