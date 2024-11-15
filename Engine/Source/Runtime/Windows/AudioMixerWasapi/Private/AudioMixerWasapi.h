// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AudioMixer.h"	
#include "AudioMixerWasapiRenderStream.h"
#include "IAudioMixerWasapiDeviceManager.h"
#include "Misc/ScopeRWLock.h"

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
	/**
	 * FAudioMixerWasapi - Wasapi audio backend for Windows and Xbox
	 */
	class FAudioMixerWasapi : public IAudioMixerPlatformInterface
	{
	public:

		FAudioMixerWasapi() = default;
		explicit FAudioMixerWasapi(const bool bInUseAggregateDevice);
		virtual ~FAudioMixerWasapi();

		//~ Begin IAudioMixerPlatformInterface
		virtual FString GetPlatformApi() const override { return TEXT("WASAPIMixer"); }
		virtual bool InitializeHardware() override;
		virtual bool TeardownHardware() override;
		virtual bool IsInitialized() const override;
		virtual int32 GetNumFrames(const int32 InNumReqestedFrames) override;
		virtual bool GetNumOutputDevices(uint32& OutNumOutputDevices) override;
		virtual bool GetOutputDeviceInfo(const uint32 InDeviceIndex, FAudioPlatformDeviceInfo& OutInfo) override;
		virtual FString GetCurrentDeviceName() const override;
		virtual bool GetDefaultOutputDeviceIndex(uint32& OutDefaultDeviceIndex) const override;
		virtual bool OpenAudioStream(const FAudioMixerOpenStreamParams& Params) override;
		virtual bool CloseAudioStream() override;
		virtual bool StartAudioStream() override;
		virtual bool StopAudioStream() override;
		virtual FAudioPlatformDeviceInfo GetPlatformDeviceInfo() const override;
		virtual void SubmitBuffer(const uint8* Buffer) override;
		virtual void SubmitDirectOutBuffer(const int32 InDirectOutIndex, const FAlignedFloatBuffer& InBuffer) override;
		virtual bool DisablePCMAudioCaching() const override { return true; }
		virtual FString GetDefaultDeviceName() override;
		virtual FAudioPlatformSettings GetPlatformSettings() const override;
		virtual IAudioPlatformDeviceInfoCache* GetDeviceInfoCache() const override;
		//~ End IAudioMixerPlatformInterface

		//~ Begin IAudioMixerDeviceChangedListener
		virtual void RegisterDeviceChangedListener() override;
		virtual void UnregisterDeviceChangedListener() override;
		virtual FString GetDeviceId() const override;
		//~ End IAudioMixerDeviceChangedListener

	private:

		/** Cache for holding information about MM audio devices (IMMDevice).  */
		TUniquePtr<IAudioPlatformDeviceInfoCache> DeviceInfoCache;

		/** Mutex for protecting shared resources during a device swap. */
		FCriticalSection AudioDeviceSwapCriticalSection;

		/** Used for determining if a device swap has been requested. */
		FString OriginalAudioDeviceId;

		/** Manages either a single, default device or an aggregate of several devices belonging to the same hardware */
		TUniquePtr<IAudioMixerWasapiDeviceManager> DeviceManager;

		/** Indicates if this object is aggregating devices or not. */
		bool bUseWasapiAggregateDevice = false;

		/** Indicates if this object has been successfully initialized. */
		bool bIsInitialized = false;

		/** Fetches an IMMDevice with the given ID. */
		TComPtr<IMMDevice> GetMMDevice(const FString& InDeviceID) const;

		/** Initializes a Wasapi stream paramters struct with the give values. */
		bool InitStreamParams(const uint32 InDeviceIndex, const int32 InNumBufferFrames, const int32 InNumBuffers, const int32 InSampleRate, TArray<FWasapiRenderStreamParams>& OutParams);
	};
 }
