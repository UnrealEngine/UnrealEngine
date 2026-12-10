// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IO/IoDispatcherRequestObserver.h"

#if UE_WITH_IODISPATCHER_REQUEST_OBSERVER

#include "IO/IoDispatcher.h"              // for LogIoDispatcher
#include "Logging/LogMacros.h"

#include <atomic>

namespace UE::IoStore::Private
{
	// Read lock-free from the dispatcher's issue and completion paths, so the slot holds a
	// plain pointer rather than a TFunction: assigning a TFunction is not atomic, and the
	// reader would be able to observe it half-written.
	static std::atomic<IIoDispatcherRequestObserver*> GRequestObserver{ nullptr };
}

IIoDispatcherRequestObserver* IIoDispatcherRequestObserver::Get()
{
	return UE::IoStore::Private::GRequestObserver.load(std::memory_order_acquire);
}

void IIoDispatcherRequestObserver::Set(IIoDispatcherRequestObserver* InObserver)
{
	if (InObserver != nullptr)
	{
		IIoDispatcherRequestObserver* Expected = nullptr;
		if (!UE::IoStore::Private::GRequestObserver.compare_exchange_strong(
			Expected, InObserver,
			std::memory_order_release, std::memory_order_acquire))
		{
			UE_LOGF(LogIoDispatcher, Warning,
				"IIoDispatcherRequestObserver::Set() called but an instance is already registered. Keeping the existing instance.");
		}
	}
	else
	{
		UE::IoStore::Private::GRequestObserver.store(nullptr, std::memory_order_release);
	}
}

#endif // UE_WITH_IODISPATCHER_REQUEST_OBSERVER
