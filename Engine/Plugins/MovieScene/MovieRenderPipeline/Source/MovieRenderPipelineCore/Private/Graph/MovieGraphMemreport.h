// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class UMovieGraphPipeline;
struct FMovieGraphTimeStepData;

namespace UE::MovieGraph::Private
{
#if !UE_BUILD_SHIPPING
	/**
	 * Writes a memreport for this frame if the Debug node requests one for it. Synchronous game-thread work that
	 * garbage collects and flushes rendering when it fires, so it must run after the frame's rendering is submitted.
	 */
	void CaptureMemreportForFrame(UMovieGraphPipeline* Pipeline, const FMovieGraphTimeStepData& TimeStepData);
#endif
}
