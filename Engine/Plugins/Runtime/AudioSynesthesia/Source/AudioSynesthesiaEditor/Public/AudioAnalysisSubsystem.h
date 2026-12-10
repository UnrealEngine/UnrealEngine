// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioAnalysisTypes.h"
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"
#include "Templates/SharedPointer.h"

#include "AudioAnalysisSubsystem.generated.h"

#define UE_API AUDIOSYNESTHESIAEDITOR_API

class USoundBase;
class USoundWave;
namespace Audio::AnalysisSubsystem { class FAnalysisJob; }

/** Scriptable loudness, peak and defect analysis of sounds, and offline renders of them. */
UCLASS(MinimalAPI)
class UAudioAnalysisSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Measures each wave's imported audio after its transformations (trims, fades, gain, normalize), as it cooks and as
	 * UWaveformEditorSubsystem::AnalyzeLoudness measures it. Nothing is played or rendered, so wave volume, pitch and
	 * sound class don't apply, and neither does codec loss. Reports come back in the order of Waves. Raises before doing
	 * any work if an entry is None, can't be read, or has no imported audio (procedural waves have none; AnalyzeRenderedSounds
	 * measures what they play), and while the editor shuts down; the result fails, naming the reason, if a wave's imported
	 * audio can't be loaded or is damaged, or if its transformations change its sample rate or channel count.
	 */
	UFUNCTION(Category = "Audio|Analysis", meta = (PythonCallable))
	UE_API UAudioAnalysisReportsResult* AnalyzeSoundWaves(const TArray<USoundWave*>& Waves, const FAudioAnalysisSettings& Settings);

	/**
	 * Renders each sound offline as RenderSounds does, then measures the render: what the mixer outputs for the sound,
	 * including its volume, pitch, sound class, submix effects (the main submix's unless RenderSettings.bBypassMainSubmixEffects
	 * is set) and MetaSound graph, rather than a wave's imported audio as AnalyzeSoundWaves measures it. The render is
	 * measured in float, before any conversion to 16 bits, so a peak over full scale reads as it is. Nothing is saved or
	 * created. Reports come back in the order of Sounds, with bRendered set.
	 * In these reports NumFrames and DurationSeconds are the render's length, a peak over 0 dBFS is mixer output over full
	 * scale, Channels and the loudness weights follow the mixer's output channels, and LoopSeamJumpDb compares the
	 * render's last frame with its first, which says nothing about how the sound loops.
	 *
	 * Raises before doing any work for the reasons RenderSounds raises without a DestinationFolder, for an out-of-range
	 * setting, and while the editor shuts down. The result fails, naming each sound, for the reasons a RenderSounds result
	 * fails, and for a render with more than two channels or with samples that aren't finite numbers (NaN or infinity).
	 */
	UFUNCTION(Category = "Audio|Analysis", meta = (PythonCallable))
	UE_API UAudioAnalysisReportsResult* AnalyzeRenderedSounds(const TArray<USoundBase*>& Sounds, const FAudioRenderSettings& RenderSettings, const FAudioAnalysisSettings& Settings);

	/**
	 * Null test: subtracts Reference from Other sample by sample and measures what's left, to tell whether two renders or
	 * versions of a sound are the same, and where they differ. Both are measured as AnalyzeSoundWaves measures them: imported
	 * audio after transformations. Raises before doing any work if either is None, can't be read or has no imported audio,
	 * if their sample rates or channel counts differ, if a setting is out of range, and while the editor shuts down; the
	 * result fails if either's imported audio can't be loaded or is damaged (naming the reason), their transformations
	 * change their sample rate or channel count, or their speaker layouts differ (an ambisonic and a quad sound do).
	 */
	UFUNCTION(Category = "Audio|Analysis", meta = (PythonCallable))
	UE_API UAudioDifferenceResult* AnalyzeSoundWaveDifference(USoundWave* Reference, USoundWave* Other, const FAudioDifferenceSettings& Settings);

	/**
	 * Renders each sound offline, faster than realtime, to a new Sound Wave: what the mixer outputs for it, including its
	 * volume, pitch, sound class, submix effects and MetaSound graph, captured from the main submix after its effects. Each
	 * sound plays from its start on its own private audio device, with no other sounds, sound mixes or modulation, so a
	 * render is the same every time, apart from random choices (Sound Cue random nodes are repeatable only with -FixedSeed).
	 * The waves hold 16-bit PCM at the mixer's sample rate and channel count, so anything
	 * over full scale clips. The render's length is DurationSeconds (or until the sound finishes, rounded up to the next
	 * render block of 256 frames) plus TailSeconds.
	 *
	 * An empty DestinationFolder gives transient waves, which go away when nothing references them. Otherwise each wave is
	 * a new unsaved asset in DestinationFolder (internal or virtual path), named R_<sound name> with a number appended if
	 * that name is taken. Waves come back in the order of Sounds.
	 *
	 * Raises before doing any work if an entry is None or can't be read, a setting is out of range, a parameter has no name
	 * or type or isn't an input a MetaSound declares, DurationSeconds is 0 for a looping sound, audio is disabled
	 * (-nosound), the process runs an audio thread, a device behaviour the render needs is switched off by its
	 * killswitch, or, with a DestinationFolder, the folder can't take new Sound Waves or a sound is read-only (render it
	 * without a DestinationFolder instead). The result fails, naming each sound, if a render can't start, a sound doesn't
	 * play, a sound with DurationSeconds 0 doesn't finish within MaxRenderSeconds, or it finishes before a parameter
	 * event, and fails if one of those killswitches is switched off during the render; waves already created are kept and
	 * named in the message.
	 *
	 * Don't change, reimport or delete a sound while it renders: the editor stops a sound's playback on every device when
	 * it does, so the render goes on as though the sound had finished.
	 */
	UFUNCTION(Category = "Audio|Analysis", meta = (PythonCallable))
	UE_API UAudioRenderResult* RenderSounds(const TArray<USoundBase*>& Sounds, const FAudioRenderSettings& Settings, const FString& DestinationFolder);

	UE_API virtual void Deinitialize() override;

private:
	bool Tick(float DeltaTime);
	void AddJob(TSharedPtr<Audio::AnalysisSubsystem::FAnalysisJob>&& Job);

	TArray<TSharedPtr<Audio::AnalysisSubsystem::FAnalysisJob>> Jobs;
	FTSTicker::FDelegateHandle TickerHandle;

	// Set by Deinitialize, so a completion listener can't start new work while jobs are being canceled.
	bool bIsShuttingDown = false;
};

#undef UE_API
