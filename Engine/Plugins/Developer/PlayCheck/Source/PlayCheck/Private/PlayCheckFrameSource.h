// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

#include <atomic>

// One frame of a finished recording.
struct FPlayCheckSourceFrame
{
	// Its place in the recording, from 0: in an mp4, its sample number.
	int32 Index = INDEX_NONE;
	// When the recording shows it, from 0, and for how long.
	double TimeSeconds = 0.0;
	double DurationSeconds = 0.0;
	// The row its run recorded for it; null when the run kept none.
	TSharedPtr<FJsonObject> Row;
};

// What reading a source has cost so far.
struct FPlayCheckFrameSourceStats
{
	// Frames handed to callers, and frames decoded to reach them.
	int32 FramesRead = 0;
	int32 FramesDecoded = 0;
	// Seeks tried, and those of them the decoder refused, each answered by a seek to an earlier keyframe.
	int32 Seeks = 0;
	int32 SeeksRefused = 0;
	// Times the recording was reopened to read from its start, where no seek could be trusted.
	int32 Restarts = 0;
};

// A finished recording's frames, decoded on demand to top-down 8-bit BGRA, each with the row its run recorded for it.
// Callers hold this interface only, so a recording in another codec joins as another implementation.
//
// One thread: the thread that opened a source makes every call on it and destroys it.
class IPlayCheckFrameSource
{
public:
	virtual ~IPlayCheckFrameSource() = default;

	virtual FIntPoint GetFrameSize() const = 0;
	virtual const TArray<FPlayCheckSourceFrame>& GetFrames() const = 0;

	// How the pixels were stored, for a caller to pass on: "h264_420" is lossy with half-resolution colour, so a decoded
	// frame is close to the frame that was filmed and never equal to it.
	virtual const TCHAR* GetPixelFormatName() const = 0;

	// Frame Index's pixels, GetFrameSize() in size. Reads in ascending order cost one pass over the recording; a read
	// further back or far ahead costs a seek. False, with OutError, when it cannot be decoded: the source is then spent,
	// and every later read fails with that same error. An Index the recording does not hold fails that read alone.
	virtual bool ReadFrame(int32 Index, TArray<FColor>& OutPixels, FString& OutError) = 0;

	virtual FPlayCheckFrameSourceStats GetStats() const = 0;

	// The frame shown at Seconds, INDEX_NONE before the first frame or after the last one ends. A frame's start rounded
	// to the millisecond names that frame, so frames are taken to last a millisecond or more.
	int32 FindFrameAt(double Seconds) const;
};

// What a run, or one filmed player of it, left to read frames from.
struct FPlayCheckRecording
{
	// The player's folder: its manifest.json's, or the mp4's when there is none.
	FString Directory;
	FString Mp4Path;
	// From the manifest; empty and INDEX_NONE without one.
	FString Tag;
	FString RunTimestamp;
	FString TimingMode;
	int32 Player = INDEX_NONE;
	// The manifest's frame_size, the size the run's frames were captured at; 0,0 without one.
	FIntPoint PictureSize = FIntPoint::ZeroValue;
	// No manifest describes the mp4: a recording cut short, or an mp4 named on its own.
	bool bNoManifest = false;
	// The rows the run recorded for its mp4's frames, as listed, and where they came from: "mp4_frames"
	// (mp4_frames.jsonl) or "frame_timings" (the manifest's frame_timings[]); none and empty when the run kept none.
	TArray<TSharedPtr<FJsonObject>> Rows;
	FString RowSource;
	// Why the run's rows could not be read; empty when they were, or it kept none.
	FString Note;
};

// Whether Name is one file or folder name of the kind a capture writes: not empty, not dots alone, and free of path
// separators and of the characters a tag may not carry. A manifest's names are joined to its run's folder, so any other
// name would be read or written outside it.
bool IsPlayCheckRunFileName(const FString& Name);

// Finds the recording RunPath names: a run directory, one client_<N> folder of it, or an .mp4 in either. Player picks
// the filmed player of a run that filmed several (INDEX_NONE where there is one). File reads only, any thread. False,
// with OutError saying what RunPath holds instead, when it names no single recording, or naming the field when its
// manifest gives a tag, timestamp, folder or file that is not IsPlayCheckRunFileName.
bool ReadPlayCheckRecording(const FString& RunPath, int32 Player, FPlayCheckRecording& OutRecording, FString& OutError);

// Opens Recording's mp4 on the calling thread; see OpenPlayCheckMp4FrameSource. OutNote is Recording's note, or what the
// join left out. Null, with OutError, when it cannot be read.
TUniquePtr<IPlayCheckFrameSource> OpenPlayCheckFrameSource(const FPlayCheckRecording& Recording, FString& OutNote, FString& OutError);

// An mp4's frames on the calling thread: every sample of each fragment that is whole, so a recording cut short yields
// what it holds and nothing after. Each of Rows joins the frame its mp4_frame names; when no row carries one, as in a
// run older than that field, they join in the order listed. OutNote says which rows or frames were left without a
// partner, and is untouched when none was. A frame is PictureSize when the mp4 is that size padded to even sides, as
// the encoder pads an odd capture, else the mp4's own size. Null, with OutError, when the mp4 cannot be read, a file
// still being written included.
TUniquePtr<IPlayCheckFrameSource> OpenPlayCheckMp4FrameSource(const FString& Mp4Path, const TArray<TSharedPtr<FJsonObject>>& Rows, FIntPoint PictureSize,
	FString& OutNote, FString& OutError);

class IImageWrapperModule;

// What WritePlayCheckFramePngs did with the frames it was given, by their place in Frames, ascending.
struct FPlayCheckFramePngsOutcome
{
	// Frames that could not be decoded, and why the first was not. Once one fails, every frame after it does.
	TArray<int32> NotDecoded;
	FString DecodeError;
	// Frames decoded whose PNG could not be written, and why the first was not.
	TArray<int32> NotWritten;
	FString WriteError;
	// The cancel flag stopped the pass: places from FirstNotReached on were not looked at.
	bool bCancelled = false;
	int32 FirstNotReached = INDEX_NONE;
	// Where the time went: decoding, and waiting for a PNG write to finish.
	double DecodeSeconds = 0.0;
	double WriteWaitSeconds = 0.0;
};

// Writes Source's frame Frames[i] as the PNG Paths[i], for each i, Frames ascending: decoded on the calling thread, which
// must not be the game thread, while PNGs compress on worker tasks, as many at once as the workers and a fixed amount of
// memory allow. bCancel, when given and set, stops the pass before its next frame; PNGs already written stay.
void WritePlayCheckFramePngs(IPlayCheckFrameSource& Source, TConstArrayView<int32> Frames, TConstArrayView<FString> Paths,
	IImageWrapperModule& ImageWrapperModule, const std::atomic<bool>* bCancel, FPlayCheckFramePngsOutcome& Out);

// What WritePlayCheckMp4Stills came to.
struct FPlayCheckMp4StillsOutcome
{
	// Why the mp4 could not be opened, which loses every still; empty when it was, or was not tried.
	FString OpenError;
	FPlayCheckFramePngsOutcome Pngs;
	// The size the stills were written at; 0,0 when the mp4 was not opened.
	FIntPoint FrameSize = FIntPoint::ZeroValue;
	FPlayCheckFrameSourceStats Stats;
	double Seconds = 0.0;
};

// WritePlayCheckFramePngs over Mp4Path, opened here as OpenPlayCheckMp4FrameSource opens it. With bCancel already set
// nothing is opened or decoded, so a task that runs this may be cancelled and then waited for on any thread.
FPlayCheckMp4StillsOutcome WritePlayCheckMp4Stills(const FString& Mp4Path, TConstArrayView<int32> Frames, TConstArrayView<FString> Paths,
	FIntPoint PictureSize, IImageWrapperModule& ImageWrapperModule, const std::atomic<bool>& bCancel);

struct FPlayCheckFrameSelection;

// The frames of Source that Selection names, ascending and each once. False, with OutError naming what is at fault, when
// a frame number or time names no frame of Source, a range holds none, nothing is selected, or more than MaxFrames are.
bool ResolvePlayCheckFrameSelection(const FPlayCheckFrameSelection& Selection, const IPlayCheckFrameSource& Source, int32 MaxFrames,
	TArray<int32>& OutFrames, FString& OutError);

// Up to TileCount frames of Source spread evenly over FromSeconds..ToSeconds, the range's first and last frame among
// them; every frame of a range holding no more than TileCount. False, with OutError, when the range holds no frame.
bool ChoosePlayCheckSheetFrames(const IPlayCheckFrameSource& Source, const TOptional<double>& FromSeconds, const TOptional<double>& ToSeconds,
	int32 TileCount, TArray<int32>& OutFrames, FString& OutError);
