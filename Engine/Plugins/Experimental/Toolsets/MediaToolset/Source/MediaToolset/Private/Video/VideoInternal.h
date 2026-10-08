// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/Optional.h"
#endif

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

/** Where a video request's work runs once it has been admitted. */
enum class EVideoWorkerDispatch : uint8
{
	/** On a thread of its own. */
	Thread,
	/** On the calling thread, which is all a platform without threads can offer. */
	Inline,
#if WITH_DEV_AUTOMATION_TESTS
	/** Nowhere: no work is started. */
	None
#endif
};

#if WITH_DEV_AUTOMATION_TESTS
void SetVideoReaderFactoryForTesting(TFunction<TUniquePtr<IVideoFrameReader>()> Factory);

/**
 * Overrides where an admitted video request runs its work.
 *
 * An unset value follows the platform. The override exists because the alternatives are otherwise
 * reachable only on a host configured differently from the one running the tests.
 */
void SetVideoWorkerDispatchForTesting(TOptional<EVideoWorkerDispatch> Dispatch);
#endif
}
