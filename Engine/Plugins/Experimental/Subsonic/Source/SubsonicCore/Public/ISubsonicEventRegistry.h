// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDefines.h"
#include "Templates/UniquePtr.h"

#define UE_API SUBSONICCORE_API


namespace UE::Subsonic::Core
{
	// Forward Declarations
	struct FCollectionHandle;
	struct FSubsonicExecutor;
	struct FEventHandle;

	class ISubsonicEventSubscriberInterface;


	/**
	 * Interface for registration and event execution reporting to event subscribers to enable
	 * serially executed actions to organize data for consumption by audio systems to be processed
	 * by the Audio Render Thread (ex. generators, Submixes, etc.).
	 *
	 * Fan-out is device-matched: every callback except subscriber registration reaches only
	 * subscribers on the same audio device as the collection or executor.
	 */
	class ISubsonicEventRegistry
	{
	public:
		virtual ~ISubsonicEventRegistry() = default;

		UE_API static ISubsonicEventRegistry* Get();
		UE_API static ISubsonicEventRegistry& GetChecked();

		UE_API static void Initialize(TUniquePtr<ISubsonicEventRegistry>&& InRegistry);
		UE_API static void Deinitialize();

		virtual void OnCollectionRegistered(const FCollectionHandle& InHandle, ::Audio::FDeviceId DeviceId) = 0;
		virtual void OnCollectionUnregistered(const FCollectionHandle& InHandle, ::Audio::FDeviceId DeviceId) = 0;

		virtual void OnExecutorRegistered(const FSubsonicExecutor& InExecutor) = 0;
		virtual void OnExecutorUnregistered(const FSubsonicExecutor& InExecutor) = 0;

		virtual void OnEventPreExecute(const FSubsonicExecutor& InExecutor, const FEventHandle& InHandle) = 0;
		virtual void OnEventPostExecute(const FSubsonicExecutor& InExecutor, const FEventHandle& InHandle) = 0;

		virtual void OnEventSubscriberRegistered(ISubsonicEventSubscriberInterface& EventSubscriber) = 0;
		virtual void OnEventSubscriberUnregistered(ISubsonicEventSubscriberInterface& EventSubscriber) = 0;

	private:
		static TUniquePtr<ISubsonicEventRegistry> Instance;
	};
} // namespace UE::Subsonic::Core

#undef UE_API // SUBSONICCORE_API
