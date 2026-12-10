// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Serialization/AsyncPackageImportObserver.h"

#if UE_WITH_ASYNC_PACKAGE_IMPORT_OBSERVER

#include "CoreGlobals.h"                  // for LogStreaming
#include "Logging/LogMacros.h"

#include <atomic>

namespace UE::CoreUObject::Private
{
	// Read lock-free from the loader's import path, so the slot holds a plain pointer rather
	// than a delegate: this keeps the cost of an unregistered observer to a single load, and
	// leaves no way for a second listener to be attached.
	static std::atomic<IAsyncPackageImportObserver*> GImportObserver{ nullptr };
}

IAsyncPackageImportObserver* IAsyncPackageImportObserver::Get()
{
	return UE::CoreUObject::Private::GImportObserver.load(std::memory_order_acquire);
}

void IAsyncPackageImportObserver::Set(IAsyncPackageImportObserver* InObserver)
{
	if (InObserver != nullptr)
	{
		IAsyncPackageImportObserver* Expected = nullptr;
		if (!UE::CoreUObject::Private::GImportObserver.compare_exchange_strong(
			Expected, InObserver,
			std::memory_order_release, std::memory_order_acquire))
		{
			UE_LOGF(LogStreaming, Warning,
				"IAsyncPackageImportObserver::Set() called but an instance is already registered. Keeping the existing instance.");
		}
	}
	else
	{
		UE::CoreUObject::Private::GImportObserver.store(nullptr, std::memory_order_release);
	}
}

#endif // UE_WITH_ASYNC_PACKAGE_IMPORT_OBSERVER
