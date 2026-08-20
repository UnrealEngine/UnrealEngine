// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericPlatform/AsyncInputConsumer.h"

#include "Containers/Map.h"
#include "HAL/PlatformTLS.h"
#include "HAL/PlatformTime.h"
#include "Misc/TVariant.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

FAsyncInputConsumer::FAsyncInputConsumer() = default;
FAsyncInputConsumer::~FAsyncInputConsumer() = default;

const TCHAR* FAsyncInputConsumer::GetConsumerName() const
{
	return TEXT("FAsyncInputConsumer");
}

void FAsyncInputConsumer::ClaimConsumerThread()
{
	// Enforce the MPSC consumer-thread invariant: only one thread may drain a given
	// handler. The first drain claims this thread; subsequent calls assert
	// they're on the same one. Without this guard, a future caller routing the drain
	// through a TaskGraph or a different worker thread would silently corrupt the queue
	// head (concurrent Dequeue from two threads on TQueue<...,Mpsc> is UB).
	const uint32 ThisThread = FPlatformTLS::GetCurrentThreadId();
	uint32 Expected = 0;
	if (!ConsumerThreadId.compare_exchange_strong(Expected, ThisThread, std::memory_order_acq_rel))
	{
		checkf(Expected == ThisThread,
			TEXT("FAsyncInputConsumer drained from thread %u after first being claimed by thread %u. ")
			TEXT("Each handler must be drained from exactly one thread."),
			ThisThread, Expected);
	}
}

void FAsyncInputConsumer::ResetConsumerThreadClaim()
{
	// Release-store so the claiming CAS in the next drain (potentially on another thread)
	// synchronizes-with everything the previous drain wrote. The caller guarantees no drain is
	// in flight when this is called - see the header contract.
	ConsumerThreadId.store(0, std::memory_order_release);
}

void FAsyncInputConsumer::DiscardQueuedEvents()
{
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("%s::DiscardQueuedEvents"), GetConsumerName()));

	ClaimConsumerThread();

	// Empty the queue without dispatching. Each dequeued event is destroyed here (releasing any window
	// TSharedPtrs it holds) on this consumer's thread. Device mapping-change records still apply.
	FGenericPlatformInputEvent Event;
	while (EventQueue.Dequeue(Event))
	{
		if (Event.Payload.IsType<FInputEventDeviceMappingChange>())
		{
			ApplyDeviceMappingChange(Event.Payload.Get<FInputEventDeviceMappingChange>());
		}
	}
}

void FAsyncInputConsumer::ProcessQueuedEvents()
{
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("%s::ProcessQueuedEvents"), GetConsumerName()));

	ClaimConsumerThread();

	// Producers (the game thread's device poll and the dedicated input thread) push events here
	// via the proxy's fan-out; this handler is a pure consumer and never polls devices itself.
	if (!bCoalesceAnalogAxisInput)
	{
		// Fast path: dispatch everything accumulated since the last call, in FIFO order.
		FGenericPlatformInputEvent Event;
		while (EventQueue.Dequeue(Event))
		{
			if (Event.Payload.IsType<FInputEventDeviceMappingChange>())
			{
				ApplyDeviceMappingChange(Event.Payload.Get<FInputEventDeviceMappingChange>());
				continue;
			}
			HandleInputEvent(Event);
		}
		return;
	}

	// Coalescing path: collapse oversampled controller analog-axis values to the latest sample per
	// (axis, device). See bCoalesceAnalogAxisInput for the rationale (absolute axes are positions,
	// and UPlayerInput sums per-frame samples). Everything else dispatches in original order.
	//
	// INVARIANT: every FInputEventControllerAnalog payload is an ABSOLUTE-position axis (gamepad
	// stick / trigger), so keeping only the freshest reading is correct. Coalescing-to-latest would
	// be WRONG for a delta/relative-encoded axis (where the per-frame sum is the intended value) —
	// such an axis must not be routed through this payload, or must opt out of coalescing.
	//
	// Scratch buffers are members reused across drains (single-consumer-thread, so no locking) to
	// avoid per-frame heap allocation on the game thread. Reset() keeps their capacity.
	TArray<FGenericPlatformInputEvent>& Events = CoalesceScratchEvents;
	Events.Reset();
	{
		FGenericPlatformInputEvent Event;
		while (EventQueue.Dequeue(Event))
		{
			Events.Add(MoveTemp(Event));
		}
	}

	// Record the index of the LAST analog sample for each (axis key, device). PlatformUser is
	// intentionally not part of the key — FInputDeviceId already uniquely identifies the source
	// device, and each dispatched event still carries its own (device, user) payload.
	TMap<TTuple<FName, FInputDeviceId>, int32>& LastAnalogIndex = CoalesceLastAnalogIndex;
	LastAnalogIndex.Reset();
	for (int32 Index = 0; Index < Events.Num(); ++Index)
	{
		if (Events[Index].Payload.IsType<FInputEventControllerAnalog>())
		{
			const FInputEventControllerAnalog& Analog = Events[Index].Payload.Get<FInputEventControllerAnalog>();
			LastAnalogIndex.Add(MakeTuple(Analog.KeyName, Analog.InputDevice), Index);
		}
	}

	// Dispatch in order, skipping any analog sample that a later sample for the same axis supersedes.
	// Mapping-change records apply at their original queue position (so events after them resolve
	// against the updated device-to-user view) and are never dispatched.
	for (int32 Index = 0; Index < Events.Num(); ++Index)
	{
		if (Events[Index].Payload.IsType<FInputEventDeviceMappingChange>())
		{
			ApplyDeviceMappingChange(Events[Index].Payload.Get<FInputEventDeviceMappingChange>());
			continue;
		}
		if (Events[Index].Payload.IsType<FInputEventControllerAnalog>())
		{
			const FInputEventControllerAnalog& Analog = Events[Index].Payload.Get<FInputEventControllerAnalog>();
			const int32* LastIndex = LastAnalogIndex.Find(MakeTuple(Analog.KeyName, Analog.InputDevice));
			if (LastIndex && *LastIndex != Index)
			{
				continue; // superseded by a later sample this drain
			}
		}
		HandleInputEvent(Events[Index]);
	}

	// Drop the dispatched events now (releasing any window TSharedPtrs they hold) rather than
	// keeping them alive until the next drain; capacity is retained for reuse.
	Events.Reset();
}

void FAsyncInputConsumer::EnqueueEvent(FGenericPlatformInputEvent&& InEvent)
{
	EventQueue.Enqueue(MoveTemp(InEvent));
}

void FAsyncInputConsumer::NotifyDeviceMappingChanged(FInputDeviceId InputDevice, FPlatformUserId NewPlatformUser, FPlatformUserId OldPlatformUser, EInputDeviceConnectionState ConnectionState)
{
	FInputEventDeviceMappingChange Change{ InputDevice, NewPlatformUser, OldPlatformUser, ConnectionState };

	// Stamp the change with this consumer's monotonic sequence. The mapper broadcasts under its
	// DeviceMappingLock, so notifications arrive here totally ordered in table-update order and the
	// stamps match it. ApplyDeviceMappingChange keeps only the newest stamp per device, which is what
	// lets the inline path below run AHEAD of older records still sitting in the queue without those
	// records regressing the mapping when the drain finally reaches them.
	Change.ConsumerSequence = ++MappingChangeSequence;

	// On this consumer's own drain thread, apply the change inline: the caller is (or is downstream
	// of) the code that drains this queue, so any events still queued were sent before it acted and
	// should retarget to the mapping it just established. From any other thread, enqueue an in-band
	// record instead, preserving the producing thread's event/change ordering.
	const uint32 ThisThread = FPlatformTLS::GetCurrentThreadId();
	if (ConsumerThreadId.load(std::memory_order_acquire) == ThisThread)
	{
		ApplyDeviceMappingChange(Change);
		return;
	}

	FGenericPlatformInputEvent Event;
	Event.EventTimestamp = FPlatformTime::Cycles64();
	Event.Payload.Emplace<FInputEventDeviceMappingChange>(Change);
	EnqueueEvent(MoveTemp(Event));
}

void FAsyncInputConsumer::ApplyDeviceMappingChange(const FInputEventDeviceMappingChange& Change)
{
	FDrainDeviceMapping& Mapping = DeviceUserAtDrain.FindOrAdd(Change.InputDevice);
	if (Change.ConsumerSequence >= Mapping.Sequence)
	{
		Mapping.User = Change.NewPlatformUser;
		Mapping.Sequence = Change.ConsumerSequence;
	}
}

FPlatformUserId FAsyncInputConsumer::ResolveEventPlatformUser(FInputDeviceId InputDevice, FPlatformUserId SendTimePlatformUser) const
{
	if (const FDrainDeviceMapping* Mapping = DeviceUserAtDrain.Find(InputDevice))
	{
		return Mapping->User;
	}
	return SendTimePlatformUser;
}

void FAsyncInputConsumer::HandleInputEvent(const FGenericPlatformInputEvent& InEvent)
{
	const uint64 EventTimestamp = InEvent.EventTimestamp;

	::Visit([this, EventTimestamp](const auto& Payload)
	{
		using T = std::decay_t<decltype(Payload)>;

		if      constexpr (std::is_same_v<T, FInputEventKeyChar>)            { OnKeyChar           (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventKeyDown>)            { OnKeyDown           (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventKeyUp>)              { OnKeyUp             (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventMouseDown>)          { OnMouseDown         (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventMouseUp>)            { OnMouseUp           (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventMouseDoubleClick>)   { OnMouseDoubleClick  (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventMouseWheel>)         { OnMouseWheel        (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventMouseMove>)          { OnMouseMove         (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventRawMouseMove>)       { OnRawMouseMove      (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventCursorSet>)          { OnCursorSet         (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventControllerAnalog>)   { OnControllerAnalog  (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventControllerButton>)   { OnControllerButton  (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventBeginGesture>)       { OnBeginGesture      (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventEndGesture>)         { OnEndGesture        (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventTouchGesture>)       { OnTouchGesture      (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventNativeGesture>)      { OnNativeGesture     (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventTouch>)              { OnTouch             (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventMotion>)             { OnMotion            (EventTimestamp, Payload); }
		else if constexpr (std::is_same_v<T, FInputEventDeviceMappingChange>){ /* consumed by the drain loops before dispatch; */ }
		else if constexpr (std::is_same_v<T, FInputEventFlush>)              { OnInputFlush        (EventTimestamp, Payload); }
		else
		{
			static_assert(sizeof(T) == 0, "FAsyncInputConsumer::HandleInputEvent missing a variant case");
		}
	}, InEvent.Payload);
}
