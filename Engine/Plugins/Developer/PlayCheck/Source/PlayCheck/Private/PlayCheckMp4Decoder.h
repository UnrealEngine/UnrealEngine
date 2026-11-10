// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

// FPlayCheckMp4Decoder: reads an .mp4 back into top-down 8-bit BGRA frames with their presentation times, through
// a Media Foundation IMFSourceReader whose Video Processor MFT converts the first video stream to RGB32. It exists to
// tile a Realtime run's per-client NVENC mp4s into one combined.mp4, so it only ever opens mp4s that run wrote.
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
	// OutError, when it cannot be read as video; everything opened so far is released again.
	bool Open(const FString& AbsoluteMp4Path, FString& OutError);

	int32 GetWidth() const { return Width; }
	int32 GetHeight() const { return Height; }

	// Seconds; a fragmented mp4's runs to the end of its last complete fragment, else the container's (0 if none).
	double GetDurationSeconds() const { return DurationSeconds; }

	// The next frame, GetWidth() x GetHeight() top-down BGRA, and its presentation time in seconds. At the end of
	// the stream it returns true with bOutEndOfStream set and no frame. False, with OutError, on a read error.
	bool ReadNextFrame(TArray<FColor>& OutPixels, double& OutPresentationSeconds, bool& bOutEndOfStream, FString& OutError);

	// Releases the reader, Media Foundation and COM. Safe to call more than once.
	void Close();

private:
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
	int32 FramesRead = 0;
	uint32 OwningThreadId = 0;
	bool bOpen = false;
	bool bComInitialized = false;
	bool bMediaFoundationStarted = false;
	bool bWarnedFrameRateConversion = false;

	struct FImpl;
	TUniquePtr<FImpl> Impl;
};
