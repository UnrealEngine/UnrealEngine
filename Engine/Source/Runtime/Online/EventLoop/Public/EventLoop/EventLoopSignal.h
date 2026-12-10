// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "Templates/Function.h"

#include <atomic>

namespace UE::EventLoop {

template <typename IOManagerType, typename Traits>
class TEventLoop;

namespace Private
{
	// What a registered signal wakes: the loop it is registered with, reached without naming the loop's type.
	class ISignalSink
	{
	public:
		virtual void OnSignalTriggered() = 0;

	protected:
		~ISignalSink() = default;
	};
}

using FSignalCallback = TUniqueFunction<void()>;
using FOnSignalUnregistered = TUniqueFunction<void()>;

/**
 * A caller-owned, address-stable signal: register it once with an event loop, trigger it from any thread, and the
 * loop runs the registered callback at most once per iteration however many triggers landed.
 *
 * The owner keeps the object alive until unregistration has completed or the loop has shut down or been destroyed.
 * A trigger before registration is dropped.
 */
class FEventLoopSignal
{
public:
	FEventLoopSignal() = default;
	FEventLoopSignal(const FEventLoopSignal&) = delete;
	FEventLoopSignal& operator=(const FEventLoopSignal&) = delete;

	~FEventLoopSignal()
	{
		ensureMsgf(!IsRegistered(), TEXT("FEventLoopSignal destroyed while registered with an event loop."));
	}

	/**
	 * Any thread. One atomic exchange; wakes the loop on the first trigger since the pending bit was last cleared.
	 * Trigger may follow the loop's destruction and does nothing; it must not overlap the loop's destruction, as no
	 * producer call may, and no trigger may be in flight when the owner destroys the signal.
	 */
	void Trigger()
	{
		if (bPending.exchange(true))
		{
			return;
		}

		if (Private::ISignalSink* Sink = RegisteredSink.load())
		{
			Sink->OnSignalTriggered();
		}
	}

	bool IsRegistered() const
	{
		return RegisteredSink.load() != nullptr;
	}

private:
	template <typename IOManagerType, typename Traits>
	friend class TEventLoop;

	// Loop thread.
	void Attach(Private::ISignalSink& Sink)
	{
		RegisteredSink.store(&Sink);
	}

	// Loop thread, or the thread destroying the loop once the loop thread has exited.
	void Detach()
	{
		RegisteredSink.store(nullptr);
		bPending.store(false);
	}

	// Loop thread.
	bool ConsumePending()
	{
		return bPending.exchange(false);
	}

	// Loop thread.
	bool IsPending() const
	{
		return bPending.load();
	}

	// The registering thread, from RegisterSignal.
	void ResetPending()
	{
		bPending.store(false);
	}

	// Sequentially consistent on purpose: Trigger writes the pending bit then reads the sink, registration writes the
	// sink then reads the bit, and one of the two must see the other's write.
	std::atomic<bool> bPending{false};
	std::atomic<Private::ISignalSink*> RegisteredSink{nullptr};
};

/* UE::EventLoop */ }
