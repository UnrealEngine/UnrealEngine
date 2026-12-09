// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include <atomic>

namespace UE::RHICore
{
	// Implement this to learn when binding data copied from an RHI resource is out of date. The callbacks run inside FRHIBindingInvalidationNotifier::GetListenerAccessScope().
	class IRHIBindingInvalidationListener
	{
	public:
		virtual ~IRHIBindingInvalidationListener() = default;
		virtual void OnBindingsInvalidated(uint64 Cookie) = 0;
		virtual void OnListenerIndexMoved(uint64 Cookie, uint32 NewIndex) = 0; // Pass NewIndex to Remove from now on
	};

	// Tells code that copied a resource's binding data, such as a uniform buffer's GPU address or a geometry's hit group parameters, that its copy is out of date.
	// It carries no payload. Listeners re-read the resource on the RHI timeline. Embed one in the resource type, like FD3D12UniformBuffer::BindingInvalidationNotifier.
	class FRHIBindingInvalidationNotifier
	{
	public:
		FRHIBindingInvalidationNotifier() = default;
		UE_NONCOPYABLE(FRHIBindingInvalidationNotifier)
		RHICORE_API ~FRHIBindingInvalidationNotifier();

		// Call this on the RHI timeline after an update, rebuild or rename, before anything reads the copies.
		FORCEINLINE void Notify()
		{
			Version.fetch_add(1, std::memory_order_seq_cst);
			if (NumListeners.load(std::memory_order_seq_cst) != 0)
			{
				NotifySlow();
			}
		}

		uint32 GetVersion() const { return Version.load(std::memory_order_seq_cst); }

		// Call these inside GetListenerAccessScope(). Keep the index Add returns for Remove. If it changes, OnListenerIndexMoved reports the new one.
		// The listener picks the cookie and gets it back in its callbacks, so one listener registered many times can tell which registration fired. The record cache packs the record and dependency index into it.
		RHICORE_API uint32 Add(IRHIBindingInvalidationListener& Listener, uint64 Cookie);
		RHICORE_API void Remove(uint32 Index);

		// A single lock protects every notifier's listener list and the listener callbacks.
		[[nodiscard]] static RHICORE_API UE::TUniqueLock<UE::FMutex> GetListenerAccessScope();

	private:
		struct FListener
		{
			IRHIBindingInvalidationListener* Listener;
			uint64 Cookie;
		};

		RHICORE_API void NotifySlow();

		TArray<FListener> Listeners;
		std::atomic<uint32> NumListeners = 0;
		std::atomic<uint32> Version = 0;
	};
}
