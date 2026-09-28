// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

#include "VideoFrameReader.h"

class UAsyncFunctionResult;

namespace UE::MediaToolset::Private
{
/**
 * Seconds of composition time the file's edit list places before its first presented frame.
 *
 * An MP4 muxer shifts composition times positive for reordered video and writes an edit list
 * saying where presentation starts. Media Foundation reports the shifted times and ignores the
 * edit, so its timestamps run late by this amount and its final frames land past the duration
 * it reports for the same file. Subtracting this from reported times, and adding it to seek
 * targets, restores the timeline the file describes. Returns zero whenever no usable edit is
 * readable, which leaves a timeline needing no correction untouched. Only the first edit
 * backed by real media is honoured.
 */
double ReadMp4VideoPresentationOffsetSeconds(const FString& FilesystemPath);

bool MakeSampleTimes(double Start, double End, double Duration, double FrameRate, int32 MaxFrames, TArray<double>& OutTimes, FString& OutError);

enum class EVideoOperation : uint8
{
	Info,
	Skim,
	Sample
};

void StartVideoRequest(
	const FString& FullPath,
	EVideoOperation Operation,
	double Start,
	double End,
	int32 MaxFrames,
	int32 MaxEdge,
	UAsyncFunctionResult* Result);

#if WITH_DEV_AUTOMATION_TESTS
void SetVideoReaderFactoryForTesting(TFunction<TUniquePtr<IVideoFrameReader>()> Factory);
#endif
}
