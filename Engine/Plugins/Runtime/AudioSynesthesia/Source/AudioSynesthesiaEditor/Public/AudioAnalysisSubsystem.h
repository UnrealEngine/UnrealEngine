// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AudioAnalysisTypes.h"
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"
#include "Templates/SharedPointer.h"

#include "AudioAnalysisSubsystem.generated.h"

#define UE_API AUDIOSYNESTHESIAEDITOR_API

class USoundWave;
namespace Audio::AnalysisSubsystem { class FAnalyzeSoundWavesJob; }

/** Scriptable loudness, peak and defect analysis of sounds. */
UCLASS(MinimalAPI)
class UAudioAnalysisSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Measures each wave's imported audio after its transformations (trims, fades, gain, normalize), as it cooks and as
	 * UWaveformEditorSubsystem::AnalyzeLoudness measures it. Nothing is played or rendered, so wave volume, pitch and
	 * sound class don't apply, and neither does codec loss. Reports come back in the order of Waves. Raises before doing
	 * any work if an entry is None, can't be read, or has no imported audio (procedural waves have none), and while the
	 * editor shuts down; the result
	 * fails if a wave's imported audio can't be decoded or its transformations change its sample rate or channel count.
	 */
	UFUNCTION(Category = "Audio|Analysis", meta = (PythonCallable))
	UE_API UAudioAnalysisReportsResult* AnalyzeSoundWaves(const TArray<USoundWave*>& Waves, const FAudioAnalysisSettings& Settings);

	/**
	 * Reads the envelope and spectrum each wave baked when its analysis settings were edited, without playing it, in the
	 * order of Waves. Waves bake when an analysis property (bEnableBakedFFTAnalysis, bEnableAmplitudeEnvelopeAnalysis,
	 * FrequenciesToAnalyze and the FFT and envelope settings) is set through the edit path, as set_editor_property does.
	 * The data is what the last bake produced. A setting changed without the edit path (from C++, or set_editor_property
	 * with notify_mode NEVER) leaves it stale, and the bake keeps no record of its settings, so the only staleness this
	 * can detect is a spectrum with a different number of bands than FrequenciesToAnalyze. Raises once, naming every
	 * problem, if an entry is None, can't be read, has neither analysis enabled, has an enabled analysis it couldn't bake
	 * or that has nothing baked, or has that band-count mismatch.
	 */
	UFUNCTION(Category = "Audio|Analysis", meta = (PythonCallable))
	UE_API TArray<FSoundWaveBakedAnalysis> GetSoundWaveBakedAnalysis(const TArray<USoundWave*>& Waves);

	UE_API virtual void Deinitialize() override;

private:
	bool Tick(float DeltaTime);

	TArray<TSharedPtr<Audio::AnalysisSubsystem::FAnalyzeSoundWavesJob>> Jobs;
	FTSTicker::FDelegateHandle TickerHandle;

	// Set by Deinitialize, so a completion listener can't start new work while jobs are being canceled.
	bool bIsShuttingDown = false;
};

#undef UE_API
