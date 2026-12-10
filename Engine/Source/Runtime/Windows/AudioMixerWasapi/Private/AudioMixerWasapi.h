// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioMixer.h"
#include "AudioMixerWasapiRenderStream.h"
#include "Containers/MpscQueue.h"
#include "IAudioMixerWasapiDeviceManager.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include <atomic>

#include "Windows/AllowWindowsPlatformTypes.h"
#include "Windows/AllowWindowsPlatformAtomics.h"

#include "Microsoft/COMPointer.h"

THIRD_PARTY_INCLUDES_START
#include <mmdeviceapi.h>			// IMMNotificationClient
#include <audiopolicy.h>			// IAudioSessionEvents
THIRD_PARTY_INCLUDES_END

#include "Windows/HideWindowsPlatformAtomics.h"
#include "Windows/HideWindowsPlatformTypes.h"

namespace Audio
{
	class FWasapiDefaultRenderStream;
	class FWasapiServiceWatcher;

	struct FWasapiDeviceSwapContext : public FDeviceSwapContext
	{
		FWasapiDeviceSwapContext() = delete;
		FWasapiDeviceSwapContext(const FString& InRequestedDeviceID, const FString& InReason) :
			FDeviceSwapContext(InRequestedDeviceID, InReason)
		{}
		
		FAudioPlatformSettings PlatformSettings;
		TArray<FWasapiRenderStreamParams> StreamParams;
		TFunction<void()> ReadNextBufferCallback;
		TUniquePtr<IAudioMixerWasapiDeviceManager> OldDeviceManager;
		bool bIsAggregateDevice = false;
	};

	struct FWasapiDeviceSwapResult : public FDeviceSwapResult
	{
		virtual bool IsNewDeviceReady() const override
		{
			return NewDeviceManager.IsValid();
		}

		TUniquePtr<IAudioMixerWasapiDeviceManager> NewDeviceManager;
		bool bIsAggregateDevice = false;
	};

	/** What produced a deferred device-swap request, carried through the lock-free queue so the
	 *  audio-thread drain has full context. All kinds except FormatChanged are absolute desired targets,
	 *  so coalescing to the latest is correct; FormatChanged is conditional (the drain only honors it if
	 *  the device is the one currently playing). */
	enum class EDeviceSwapRequestKind : uint8
	{
		DefaultChanged,    // OnDefaultRenderDeviceChanged - DeviceId is the new default ("" allowed)
		DeviceAdded,       // OnDeviceAdded - a device the listener wants to follow was added
		DeviceRemoved,     // OnDeviceRemoved - DeviceId is "" (fall back to system default)
		StateChanged,      // OnDeviceStateChanged - DeviceId resolved to the current default (or "")
		SessionDisconnect, // OnSessionDisconnect FormatChanged / Other branches
		FormatChanged,     // OnFormatChanged - refresh DeviceId only if it is the current live device
	};

	/** A desired device-swap target published by a COM notification handler and drained on the audio
	 *  thread. DeviceId "" means the current system default. */
	struct FDeviceSwapRequest
	{
		FString DeviceId;
		FString Reason;
		EDeviceSwapRequestKind Kind = EDeviceSwapRequestKind::DefaultChanged;
	};

	/**
	 * FAudioMixerWasapi - Wasapi audio backend for Windows and Xbox
	 */
	class FAudioMixerWasapi : public FAudioMixerPlatformSwappable
	{
	public:

		FAudioMixerWasapi();
		virtual ~FAudioMixerWasapi() override;

		//~ Begin IAudioMixerPlatformInterface
		virtual FString GetPlatformApi() const override { return TEXT("WASAPIMixer"); }
		virtual bool InitializeHardware() override;
		virtual bool TeardownHardware() override;
		virtual bool IsInitialized() const override;
		virtual int32 GetNumFrames(const int32 InNumRequestedFrames) override;
		virtual bool GetNumOutputDevices(uint32& OutNumOutputDevices) override;
		virtual bool GetOutputDeviceInfo(const uint32 InDeviceIndex, FAudioPlatformDeviceInfo& OutInfo) override;
		virtual bool GetDefaultOutputDeviceIndex(uint32& OutDefaultDeviceIndex) const override;
		virtual bool OpenAudioStream(const FAudioMixerOpenStreamParams& Params) override;
		virtual bool CloseAudioStream() override;
		virtual bool StartAudioStream() override;
		virtual bool StopAudioStream() override;
		virtual FAudioPlatformDeviceInfo GetPlatformDeviceInfo() const override;
		virtual void SubmitBuffer(const uint8* Buffer) override;
		virtual void SubmitDirectOutBuffer(const int32 InDirectOutIndex, const FAlignedFloatBuffer& InBuffer) override;
		virtual FString GetDefaultDeviceName() override;
		virtual FAudioPlatformSettings GetPlatformSettings() const override;
		virtual IAudioPlatformDeviceInfoCache* GetDeviceInfoCache() const override;
		virtual bool IsDeviceInfoValid(const FAudioPlatformDeviceInfo& InDeviceInfo) const override;
		virtual bool ShouldUseDeviceInfoCache() const override { return true; }
		virtual void ResumePlaybackOnNewDevice() override;
		//~ End IAudioMixerPlatformInterface

		//~ Begin IAudioMixerDeviceChangedListener
		virtual void RegisterDeviceChangedListener() override;
		virtual void UnregisterDeviceChangedListener() override;
		virtual void OnDefaultCaptureDeviceChanged(const EAudioDeviceRole InAudioDeviceRole, const FString& DeviceId) override;
		virtual void OnDefaultRenderDeviceChanged(const EAudioDeviceRole InAudioDeviceRole, const FString& DeviceId) override;
		virtual void OnDeviceAdded(const FString& DeviceId, bool bIsRenderDevice) override;
		virtual void OnDeviceRemoved(const FString& DeviceId, bool bIsRenderDevice) override;
		virtual void OnDeviceStateChanged(const FString& DeviceId, const EAudioDeviceState InState, bool bIsRenderDevice) override;
		virtual void OnFormatChanged(const FString& InDeviceId, const FFormatChangedData& InFormat) override;
		virtual void OnSessionDisconnect(Audio::IAudioMixerDeviceChangedListener::EDisconnectReason InReason) override;
		virtual FString GetDeviceId() const override;
		//~ End IAudioMixerDeviceChangedListener

		//~ Begin FAudioMixerPlatformSwappable
		virtual bool InitializeDeviceSwapContext(const FString& InRequestedDeviceID, const TCHAR* InReason) override;
		virtual bool CheckThreadedDeviceSwap() override;
		virtual bool PreDeviceSwap() override;
		virtual void EnqueueAsyncDeviceSwap() override;
		virtual void SynchronousDeviceSwap() override;
		virtual bool PostDeviceSwap() override;
		//~ End FAudioMixerPlatformSwappable

		/** Returns false if we have observed an audsrv shutdown (IAudioSessionEvents::OnSessionDisconnected
		 *  with reason ServerShutdown) and have not yet seen the service come back. While false, no new
		 *  WASAPI calls should be issued: they would block on a dead service. The SCM watcher (future CL)
		 *  is responsible for calling MarkAudioServiceAvailable() once the service is confirmed running. */
		bool IsAudioServiceAvailable() const { return bAudioServiceAvailable.load(std::memory_order_acquire); }

		/** Called when the SCM watcher confirms Audiosrv/AudioEndpointBuilder are RUNNING again
		 *  (or by tests that simulate recovery). Caller is responsible for issuing a fresh
		 *  RequestDeviceSwap to bring real audio back. */
		void MarkAudioServiceAvailable() { bAudioServiceAvailable.store(true, std::memory_order_release); }

		/** Recovery handler invoked by FWasapiServiceWatcher when both Audiosrv and
		 *  AudioEndpointBuilder have returned to SERVICE_RUNNING after either was observed
		 *  non-RUNNING. Smoke-tests audsrv readiness via CoCreateInstance, then marks the
		 *  service available and issues a recovery swap. Runs on the watcher thread;
		 *  RequestDeviceSwap is thread-safe so no explicit marshalling is required. */
		void OnAudioServiceRestarted();

	protected:
		/** Can be used by subclasses to initialize a device swap context by supplying a specific 
		 *  FAudioPlatformDeviceInfo rather than looking it up via the requested device Id.
		 */
		bool InitDeviceSwapContextInternal(const FString& InRequestedDeviceID, const TCHAR* InReason, const TOptional<FAudioPlatformDeviceInfo>& InDeviceInfo);

		/** Returns the device role to be used when swapping to the default device. */
		virtual EAudioDeviceRole GetDefaultDeviceRole() const { return EAudioDeviceRole::Console; }
		
	private:

		/** Cache for holding information about MM audio devices (IMMDevice).  */
		TUniquePtr<IAudioPlatformDeviceInfoCache> DeviceInfoCache;
		
		/** Manages either a single, default device or an aggregate of several devices belonging to the same hardware */
		TUniquePtr<IAudioMixerWasapiDeviceManager> DeviceManager;

		/** Indicates if this object has been successfully initialized. */
		bool bIsInitialized = false;

		/** True while the Windows audio service is believed to be alive.
		 *  Writers (publish-only, never take DeviceSwapCriticalSection):
		 *    - FAudioMixerWasapi::OnSessionDisconnect(ServerShutdown) on COM session-events thread
		 *    - FAudioMixerWasapi::OnDeviceRemoved / OnDeviceStateChanged on COM device-events thread
		 *      (gated on IsAudsrvCurrentlyRunning() SCM probe)
		 *    - MarkAudioServiceAvailable() on the SCM watcher thread (from OnAudioServiceRestarted)
		 *  Consumers:
		 *    - FAudioMixerWasapi::CheckThreadedDeviceSwap on the audio thread - moves to null
		 *      renderer when false, gates recovery swaps when true. */
		std::atomic<bool> bAudioServiceAvailable = true;

#if PLATFORM_WINDOWS
		/** Desired device-swap targets published by COM notification handlers and drained by the audio
		 *  thread in CheckThreadedDeviceSwap. Moving the swap decision off COM notification threads
		 *  avoids taking DeviceSwapCriticalSection while MMDevAPI internal locks are held.
		 *  This is a lock-free MPSC queue (multiple COM notification threads produce; the audio thread is
		 *  the sole consumer) so the COM threads take none of our locks at all. The drain coalesces a
		 *  burst of absolute-target notifications (DefaultChanged / DeviceAdded / DeviceRemoved /
		 *  StateChanged / SessionDisconnect) to the latest - each carries a complete desired target, so
		 *  dropping all but the last is correct. FormatChanged is the exception: it is not a destination,
		 *  only a request to re-init the live device, so the drain keeps it in a separate bucket where it
		 *  can never mask a real target. Same TMpscQueue pattern as FMixerSourceManager's command queue.
		 *  Empty DeviceId means the current system default. */
		TMpscQueue<FDeviceSwapRequest> PendingSwapRequests;

		/** Coalesced absolute device-swap target retained across CheckThreadedDeviceSwap ticks. The drain
		 *  merges newly-dequeued absolute-kind requests here (latest wins; "" = system default) and acts +
		 *  Resets ONLY when actionable (bIsUsingNullDevice -> redirect the poll; or !null && StreamState ==
		 *  Running -> RequestDeviceSwap). While a swap is in flight (StreamState != Running) the target is
		 *  LEFT set and re-evaluated next tick, so the newest desired destination is never dropped during the
		 *  swap window. Audio-thread only (sole reader/writer is CheckThreadedDeviceSwap), so it needs no
		 *  locking - same contract as the NullRendererPoll* fields below. Not used for FormatChanged. */
		TOptional<FDeviceSwapRequest> PendingDeferredTarget;

		/** Null-render device-swap poll state. All four fields are touched only on the
		 *  audio thread inside CheckThreadedDeviceSwap, so they need no locking. When the render
		 *  thread reports a lost device (or the OS/user picks a target while in the null rendering state),
		 *  the system moves to the null rendering state and records the desired target here instead of
		 *  swapping blindly. CheckThreadedDeviceSwap then probes the target with IAudioClient::Initialize on
		 *  a cadence and only commits a real swap once the hardware confirms ready - removing the
		 *  Running->Running fast path the swap storm needs to form. Empty target id means the current
		 *  system default. Set only while au.AudioMixerWasapi.NullRendererDeviceSwap.Enabled is on. */
		TOptional<FString> NullRendererPollTargetId;
		FString NullRendererPollReason;
		double NullRendererStartTime = 0.0;
		double NullRendererLastPollTime = 0.0;
#endif // PLATFORM_WINDOWS

		/** Records a desired device-swap target to be acted on by the audio thread in
		 *  CheckThreadedDeviceSwap, instead of swapping directly from a COM notification thread. On
		 *  Windows this is a lock-free enqueue (safe to call from a COM notification thread); on
		 *  non-Windows it forwards straight to RequestDeviceSwap (no audio-thread drain runs there). */
		void RequestDeviceSwapDeferred(const FString& InDeviceId, const TCHAR* InReason, EDeviceSwapRequestKind InKind = EDeviceSwapRequestKind::DefaultChanged);

#if PLATFORM_WINDOWS
		/** Lightweight hardware-readiness probe for the null-render device-swap path. Resolves
		 *  InDeviceId (empty = current system default) and attempts a minimal shared-mode, event-driven
		 *  IAudioClient::Initialize - NOT the live render stream's exact parameters; it answers only
		 *  "can this endpoint initialize at all?". It then releases the partial COM session immediately
		 *  (nothing retained). Returns true only if Initialize succeeds, which is the most reliable signal
		 *  that the endpoint's hardware pipeline is actually ready (an endpoint can be registered with
		 *  Windows while it still returns AUDCLNT_E_DEVICE_INVALIDATED). A device that probes ready but
		 *  fails the real parameterized init is handled by the commit/re-park path, so the param difference
		 *  is bounded. Runs on the audio thread, which may not have COM initialized, so it scopes its own
		 *  CoInitialize. */
		bool ProbeDeviceReady(const FString& InDeviceId) const;
#endif // PLATFORM_WINDOWS

		/** Watches Audiosrv / AudioEndpointBuilder for SCM state transitions. Started in
		 *  InitializeHardware (gated on au.AudioMixerWasapi.AudsrvWatcher.Enabled), stopped
		 *  in TeardownHardware. Calls OnAudioServiceRestarted on its thread when both
		 *  services return to RUNNING after either was observed non-RUNNING. */
		TUniquePtr<FWasapiServiceWatcher> ServiceWatcher;

		/** Device swap context which holds necessary data required to perform a device wap. */
		TUniquePtr<FWasapiDeviceSwapContext> DeviceSwapContext;
		
		/** Fetches an IMMDevice with the given ID. May invalidate or refresh the device info cache when the OS reports the ID unresolvable . */
		TComPtr<IMMDevice> GetMMDevice(const FString& InDeviceID) const;

		/** Recovery dispatch when a cached IAudioPlatformDeviceInfoCache entry is out of sync with
		 *  the OS: either GetMMDevice could not resolve the ID, or the render thread observed
		 *  AUDCLNT_E_DEVICE_INVALIDATED / AUDCLNT_E_SERVICE_NOT_RUNNING. Governed by
		 *  au.AudioMixerWasapi.{Refresh,Invalidate}DeviceOnGetFailure. No-op if no cache is in use. */
		void UpdateCacheFromFailedDevice(const FString& InDeviceID) const;

		/** Extracts the hardware device name from a logical device name. The OS
		 *  places the hardware name in parentheses at the end of the string).
		 */
		FString ExtractAggregateDeviceName(const FString& InDeviceID) const;
		
		/** Device manager factory */
		static void CreateDeviceManager(const bool bInUseAggregateDevice, TUniquePtr<IAudioMixerWasapiDeviceManager>& InDeviceManager);
		
		/** Initializes a Wasapi stream parameters struct with the give values. */
		bool InitStreamParams(const uint32 InDeviceIndex, const int32 InNumBufferFrames, const int32 InNumBuffers, const int32 InSampleRate, TArray<FWasapiRenderStreamParams>& OutParams);
		bool InitStreamParams(const FAudioPlatformDeviceInfo& InDeviceInfo, const int32 InNumBufferFrames, const int32 InNumBuffers, const int32 InSampleRate, TArray<FWasapiRenderStreamParams>& OutParams) const;
		
		/** Performs a device swap with the given context. Static method enforces no other state sharing occurs. */
		static TUniquePtr<FDeviceSwapResult> PerformDeviceSwap(TUniquePtr<FWasapiDeviceSwapContext>&& InDeviceContext);

#if PLATFORM_WINDOWS
		/** Register with the Windows MM Notification Client for updates */
		static void RegisterForSessionEvents(const FString& InDeviceId);
		static void UnregisterForSessionEvents();
#endif //PLATFORM_WINDOWS


	};

 }
