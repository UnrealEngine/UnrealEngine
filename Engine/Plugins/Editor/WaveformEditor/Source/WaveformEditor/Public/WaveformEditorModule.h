// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IWaveformEditorModule.h"
#include "Audio/AudioSpeakers.h"
#include "AudioMixerChannel.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"

class IWaveformEditorInstantiator;
class USoundWave;

namespace WaveformAnalysis
{
	/** Analyzes loudness of a sound wave and sets LUFS/SamplePeakDB values.
	 *  Returns true if a soundwave was analyzed.
	 */
	bool AnalyzeSoundWaveLoudness(UObject* Object, bool bMarkDirty = true);

	/** Speaker layout for GetLUFS from a wave's imported channel order. Empty for ambisonics, whose channels aren't speaker feeds. */
	TArray<EAudioMixerChannel::Type> GetLoudnessChannelLayout(const USoundWave& SoundWave, TConstArrayView<EAudioSpeakers> ImportedChannelOrder);
}

class FWaveformEditorModule : public IWaveformEditorModule
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	virtual void RegisterContentBrowserExtensions(IWaveformEditorInstantiator* Instantiator) override;

	TSharedPtr<IWaveformEditorInstantiator> WaveformEditorInstantiator = nullptr;

	FDelegateHandle OnPostEngineInitHandle;
	FDelegateHandle OnAssetPostImportHandle;
	FDelegateHandle OnSoundBasePreviewHandle;
	FDelegateHandle OnPackageReloadedHandle;
};

