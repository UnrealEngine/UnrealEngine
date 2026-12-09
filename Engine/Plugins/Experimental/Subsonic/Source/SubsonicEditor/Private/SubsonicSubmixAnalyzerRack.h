// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioDefines.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class FSpawnTabArgs;
class SBox;
class SDockTab;
class SWidget;
class USoundSubmix;

namespace Audio
{
	class FMixerSubmix;
	typedef TWeakPtr<FMixerSubmix, ESPMode::ThreadSafe> FMixerSubmixWeakPtr;
}

namespace AudioWidgets { class FAudioAnalyzerRack; }


namespace UE::Subsonic::Editor
{
	/**
	 * Hosts an audio analyzer rack against a single submix on the Event Collection Editor's preview
	 * audio device.
	 *
	 * The rack analyzes a transient audio bus, not a submix, so the monitored submix is bridged into
	 * that bus: a mixer submix pushes its post-output-volume buffer into every audio bus registered
	 * on it once per render callback, downmixing to the bus channel count on the way. Registering and
	 * unregistering are audio-thread only, so both are marshalled.
	 *
	 * Deliberately not a widget, and held weakly by the one that hosts it. The toolkit destroys this
	 * ahead of the preview scene so the patch is unregistered while the device still exists; a host
	 * holding it strongly would defer that to Slate's schedule instead. What MakeWidget hands back is
	 * therefore emptied from here rather than left parented past the units backing it.
	 */
	class FSubsonicSubmixAnalyzerRack
	{
	public:
		explicit FSubsonicSubmixAnalyzerRack(::Audio::FDeviceId InAudioDeviceId);
		~FSubsonicSubmixAnalyzerRack();

		UE_NONCOPYABLE(FSubsonicSubmixAnalyzerRack)

		// The submix the preview device treats as its main output. Null when the device is gone, and
		// also when the device answers with the class default rather than a submix of its own, which is
		// what a device with no main submix returns and which cannot be monitored.
		USoundSubmix* GetDefaultSubmix() const;

		USoundSubmix* GetMonitoredSubmix() const;

		// The returned widget is built from rack units this object owns, so it is emptied when this
		// object goes away. Only one hosted widget is tracked: building a second tears the first
		// down, leaving the widget inert wherever it is still parented.
		TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> InOwnerTab, const FSpawnTabArgs& InSpawnTabArgs);

		void SetAudioDeviceId(::Audio::FDeviceId InAudioDeviceId);
		void SetMonitoredSubmix(USoundSubmix* InSoundSubmix);

	private:
		// Builds the rack against the current monitored submix and patches that submix into its bus.
		// Stops unconditionally first: Init rebuilds the bus and units, which is only valid on a rack
		// that is not processing, so an already-monitoring rack is unwound and built again rather than
		// retargeted in place.
		void StartMonitoring();

		void StopMonitoring();

		TSharedRef<AudioWidgets::FAudioAnalyzerRack> AnalyzerRack;
		::Audio::FDeviceId AudioDeviceId;

		// Wrapper around the rack's own widget, which is kept so its content can be dropped.
		TWeakPtr<SBox> HostedContentBox;

		TWeakObjectPtr<USoundSubmix> MonitoredSubmix;

		// The bus the patch was requested under. Set when the registering command is queued rather than
		// when it runs, since the command reports nothing back, so this records that a registration was
		// asked for and not that one was made. Read only to unwind that request -- never as proof that a
		// submix is being analyzed.
		TOptional<uint32> RegisteredAudioBusId;

		// The submix instance that request went to, remembered rather than re-derived: unregistering has
		// to reach the submix that was monitored at the time, and resolving it again by then depends on
		// the asset and the device both still answering. A pin failure on this is the one case where the
		// registration is provably gone with it.
		::Audio::FMixerSubmixWeakPtr RegisteredMixerSubmix;

		bool bIsProcessing = false;
	};
} // namespace UE::Subsonic::Editor
