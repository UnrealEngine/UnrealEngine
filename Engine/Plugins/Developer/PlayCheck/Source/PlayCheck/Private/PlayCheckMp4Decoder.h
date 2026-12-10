// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

// One video sample of a fragmented mp4, as its fragment boxes describe it.
struct FPlayCheckMp4Sample
{
	// Presentation time and duration, 100 ns units.
	int64 TimeHns = 0;
	int64 DurationHns = 0;
	// The first sample of its fragment; every mp4 PlayCheck writes starts a fragment on a keyframe.
	bool bFragmentStart = false;
};

// The samples of every fragment of a single-track fragmented mp4 whose mdat is whole, in presentation order: a file cut
// short lists nothing of the fragment it was cut in. Empty when Path is not such a file, and off Windows; also, with
// OutRefusal saying so, when its boxes list more samples than a file of its size can hold, or when its index times a
// fragment apart from where the fragments before it end: Media Foundation times frames by the index, so they could not
// be matched to these samples.
TArray<FPlayCheckMp4Sample> ReadPlayCheckMp4Samples(const FString& Path, FString* OutRefusal = nullptr);

// FPlayCheckMp4Decoder: reads an .mp4 back into top-down 8-bit BGRA frames with their presentation times, through
// a Media Foundation IMFSourceReader whose Video Processor MFT converts the first video stream to RGB32. It only ever
// opens mp4s PlayCheck wrote, to hand back their frames.
// A frame is cropped to the stream's display aperture, so a decoder that pads to whole macroblocks still hands back
// the size that was encoded.
//
// COM and the source reader are used from ONE thread: the thread that calls Open must make every later call, and
// ReadNextFrame and Close assert it. Every Media Foundation call is behind IsPlayCheckMediaFoundationAvailable.
// Windows-only; elsewhere Open fails with the reason.
class FPlayCheckMp4Decoder
{
public:
	// Out-of-line because FImpl is an incomplete pimpl here, keeping Media Foundation headers out.
	FPlayCheckMp4Decoder();
	~FPlayCheckMp4Decoder();

	FPlayCheckMp4Decoder(const FPlayCheckMp4Decoder&) = delete;
	FPlayCheckMp4Decoder& operator=(const FPlayCheckMp4Decoder&) = delete;

	// Opens AbsoluteMp4Path for reading. False, with the failing step and Media Foundation's own words in
	// OutError, when it cannot be read as video, or when ReadPlayCheckMp4Samples refuses it; everything opened so far is
	// released again.
	bool Open(const FString& AbsoluteMp4Path, FString& OutError);

	int32 GetWidth() const { return Width; }
	int32 GetHeight() const { return Height; }

	// Seconds; a fragmented mp4's runs to the end of its last complete fragment, else the container's (0 if none).
	double GetDurationSeconds() const { return DurationSeconds; }

	// ReadPlayCheckMp4Samples of the file as it was at Open.
	const TArray<FPlayCheckMp4Sample>& GetSamples() const { return Samples; }

	// Why GetSamples lists nothing of a file whose index and fragments disagree, which Open still reads; else empty.
	const FString& GetSamplesRefusal() const { return SamplesRefusal; }

	// The next frame, GetWidth() x GetHeight() top-down BGRA, and its presentation time in seconds. At the end of
	// the stream it returns true with bOutEndOfStream set and no frame. False, with OutError, on a read error.
	bool ReadNextFrame(TArray<FColor>& OutPixels, double& OutPresentationSeconds, bool& bOutEndOfStream, FString& OutError);

	// ReadNextFrame without the copy out of the decoder's buffer, for frames read past.
	bool SkipNextFrame(double& OutPresentationSeconds, bool& bOutEndOfStream, FString& OutError);

	// Moves the reader so the next frame read is a keyframe at or before Seconds, or any frame up to the one shown at
	// Seconds: Media Foundation chooses, so the caller reads on by presentation time. False, with OutError, when Media
	// Foundation refuses, as it does a time at or past the duration it reports, which in a fragmented file is the start
	// of the last fragment; the reader's place is then not known.
	bool Seek(double Seconds, FString& OutError);

	// Releases the reader, Media Foundation and COM. Safe to call more than once.
	void Close();

private:
	bool ReadFrame(TArray<FColor>* OutPixels, double& OutPresentationSeconds, bool& bOutEndOfStream, FString& OutError);
	// Reads the reader's current output type: buffer size, default stride and display aperture.
	bool ReadCurrentFormat(FString& OutError);
	// So every frame keeps its own time; warns once when it cannot.
	void DisableFrameRateConversion();
	bool HoldsResources() const;

	FString Path;
	int32 Width = 0;
	int32 Height = 0;
	// The decoded buffer's own size and stride, which the aperture above is cropped from.
	int32 BufferWidth = 0;
	int32 BufferHeight = 0;
	int32 DefaultStride = 0;
	int32 ApertureX = 0;
	int32 ApertureY = 0;
	double DurationSeconds = 0.0;
	TArray<FPlayCheckMp4Sample> Samples;
	FString SamplesRefusal;
	int32 FramesRead = 0;
	uint32 OwningThreadId = 0;
	bool bOpen = false;
	bool bComInitialized = false;
	bool bMediaFoundationStarted = false;
	bool bWarnedFrameRateConversion = false;

	struct FImpl;
	TUniquePtr<FImpl> Impl;
};
