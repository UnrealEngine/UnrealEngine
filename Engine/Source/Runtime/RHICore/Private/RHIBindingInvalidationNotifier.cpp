// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RHIBindingInvalidationNotifier.h"

namespace UE::RHICore
{
	FRHIBindingInvalidationNotifier::~FRHIBindingInvalidationNotifier()
	{
		checkf(Listeners.IsEmpty(), TEXT("Destroying a resource that still has %d update listeners (listeners should hold a reference to it)."), Listeners.Num());
	}

	UE::TUniqueLock<UE::FMutex> FRHIBindingInvalidationNotifier::GetListenerAccessScope()
	{
		static UE::FMutex Mutex;
		return UE::TUniqueLock<UE::FMutex>(Mutex);
	}

	uint32 FRHIBindingInvalidationNotifier::Add(IRHIBindingInvalidationListener& Listener, uint64 Cookie)
	{
		const uint32 Index = Listeners.Add({ &Listener, Cookie });
		NumListeners.store(Listeners.Num(), std::memory_order_seq_cst);
		return Index;
	}

	void FRHIBindingInvalidationNotifier::Remove(uint32 Index)
	{
		checkf(Index < (uint32)Listeners.Num(), TEXT("Removing update listener %u of %d (removed twice or index not updated after a move?)."), Index, Listeners.Num());
		Listeners.RemoveAtSwap(Index, EAllowShrinking::No);
		if (Index < (uint32)Listeners.Num())
		{
			Listeners[Index].Listener->OnListenerIndexMoved(Listeners[Index].Cookie, Index);
		}
		NumListeners.store(Listeners.Num(), std::memory_order_seq_cst);
	}

	void FRHIBindingInvalidationNotifier::NotifySlow()
	{
		UE::TUniqueLock<UE::FMutex> AccessScope = GetListenerAccessScope();
		for (const FListener& Listener : Listeners)
		{
			Listener.Listener->OnBindingsInvalidated(Listener.Cookie);
		}
	}
}
