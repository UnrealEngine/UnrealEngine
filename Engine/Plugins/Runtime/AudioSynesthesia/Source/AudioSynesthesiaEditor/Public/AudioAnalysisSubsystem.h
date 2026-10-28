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

	UE_API virtual void Deinitialize() override;

private:
	bool Tick(float DeltaTime);

	TArray<TSharedPtr<Audio::AnalysisSubsystem::FAnalyzeSoundWavesJob>> Jobs;
	FTSTicker::FDelegateHandle TickerHandle;

	// Set by Deinitialize, so a completion listener can't start new work while jobs are being canceled.
	bool bIsShuttingDown = false;
};

#undef UE_API
