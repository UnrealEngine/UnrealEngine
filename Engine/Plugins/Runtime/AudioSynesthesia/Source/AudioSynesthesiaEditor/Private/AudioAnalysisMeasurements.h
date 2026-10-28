// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <atomic>

#include "Audio/AudioSpeakers.h"
#include "Containers/ArrayView.h"

struct FAudioAnalysisReport;
struct FAudioAnalysisSettings;
namespace Audio { class FOnsetNRTSettings; }

namespace Audio::AnalysisSubsystem
{
	/**
	 * Measures interleaved float audio into OutReport, leaving Sound and bRendered to the caller. ChannelOrder gives each
	 * channel's speaker, which sets its BS.1770 weight. OnsetSettings is required when Settings.bAnalyzeOnsets is set.
	 * Safe to call off the game thread. Returns false, with OutReport incomplete, once bCanceled is set.
	 */
	bool Analyze(
		TConstArrayView<float> Interleaved,
		float SampleRate,
		TConstArrayView<EAudioSpeakers> ChannelOrder,
		const FAudioAnalysisSettings& Settings,
		const FOnsetNRTSettings* OnsetSettings,
		const std::atomic<bool>& bCanceled,
		FAudioAnalysisReport& OutReport);
}
