// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#if WITH_CEF3 && WITH_ENGINE

#include "CEFLibCefIncludes.h"
#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "Templates/Function.h"
#include "UObject/StrongObjectPtr.h"

#include <atomic>

class UAudioComponent;
class USoundWaveProcedural;

/**
 * Plays the audio of a browser created with FCreateBrowserWindowSettings::bRouteAudioThroughEngine through the engine's
 * audio mixer instead of letting CEF output it to the OS device, so that main volume, sound class mixes and unfocused-app
 * muting apply to web content. It plays with the audio settings' default media sound class, like media players.
 * If the engine has no audio device, capture is declined and CEF plays the audio directly.
 */
class FCEFAudioHandler
	: public CefAudioHandler
{
public:

	FCEFAudioHandler();
	virtual ~FCEFAudioHandler();

	/** Stops playback and releases the engine audio objects. Call on the game thread once the browser is closed. */
	void Shutdown();

	// CefAudioHandler interface
	virtual bool GetAudioParameters(CefRefPtr<CefBrowser> Browser, CefAudioParameters& Params) override;
	virtual void OnAudioStreamStarted(CefRefPtr<CefBrowser> Browser, const CefAudioParameters& Params, int Channels) override;
	virtual void OnAudioStreamPacket(CefRefPtr<CefBrowser> Browser, const float** Data, int Frames, int64_t Pts) override;
	virtual void OnAudioStreamStopped(CefRefPtr<CefBrowser> Browser) override;
	virtual void OnAudioStreamError(CefRefPtr<CefBrowser> Browser, const CefString& Message) override;

private:

	USoundWaveProcedural* CreateSoundWave() const;

	/** Starts the voice on the active audio device, or restarts it there if the engine stopped it or the active device changed. */
	void StartPlayback();
	void StopPlayback();

	/** Runs Task on the game thread, which is CEF's UI thread and the only one audio components can be driven from. */
	void PostToGameThread(TFunction<void()> Task);

	int32 GetBytesPerSecond() const;

	/** Starts or stops the voice from whether the packet just received is silent. Returns whether to queue the packet. */
	bool UpdateVoiceForPacket(int32 Frames, bool bIsSilent);

	/** Guards SoundWave, which CEF's audio stream thread queues into while the game thread may release it. */
	FCriticalSection SoundWaveLock;
	TStrongObjectPtr<USoundWaveProcedural> SoundWave;

	TStrongObjectPtr<UAudioComponent> AudioComponent;

	/** Format requested from CEF in GetAudioParameters, which the sound wave is configured for. */
	int32 NumChannels = 0;
	int32 SampleRate = 0;

	/** False when CEF started a stream in a format other than the one requested, in which case its packets are dropped. */
	std::atomic<bool> bStreamFormatMatches = false;

	/** Whether the voice should be playing, checked when a deferred start or stop runs. */
	std::atomic<bool> bPlaybackWanted = false;

	/** Consecutive silent frames received while the voice plays. Only used on CEF's audio threads. */
	int32 SilentFrames = 0;

	/** Frames received since the game thread was last asked to check the voice. Only used on CEF's audio threads. */
	int32 FramesSincePlaybackCheck = 0;

	/** Scratch buffer for converting CEF's planar float packets to interleaved 16-bit PCM. Only used on CEF's audio stream thread. */
	TArray<int16> InterleavedPCM;

	IMPLEMENT_REFCOUNTING(FCEFAudioHandler);
};

#endif // WITH_CEF3 && WITH_ENGINE
