// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationDebugObserver.h"

#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
#include "CoreGlobals.h"
#include "Misc/AssertionMacros.h"
#include "NavigationData.h"

#include <atomic>

namespace UE::Navigation::Private
{
	static std::atomic<INavigationDebugObserver*> DebugObserver{nullptr};
}
#endif

namespace UE::Navigation
{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
	INavigationDebugObserver* GetNavigationDebugObserver()
	{
		return Private::DebugObserver.load(std::memory_order_relaxed);
	}

	INavigationDebugObserver* GetNavigationDebugObserver(const ANavigationData* NavData)
	{
		return NavData->IsRegistered() ? GetNavigationDebugObserver() : nullptr;
	}
#endif

	bool RegisterNavigationDebugObserver(INavigationDebugObserver& Observer)
	{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
		check(IsInGameThread());
		INavigationDebugObserver* const Existing = GetNavigationDebugObserver();
		if (Existing && Existing != &Observer)
		{
			return false;
		}
		Private::DebugObserver.store(&Observer);
		return true;
#else
		return false;
#endif
	}

	void UnregisterNavigationDebugObserver(INavigationDebugObserver& Observer)
	{
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
		check(IsInGameThread());
		if (GetNavigationDebugObserver() == &Observer)
		{
			Private::DebugObserver.store(nullptr);
		}
#endif
	}
}
