// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaSynchronization.h"

namespace uba
{
	////////////////////////////////////////////////////////////////////////////////////////////////////

	class StringBufferBase;
	struct StringView;

	////////////////////////////////////////////////////////////////////////////////////////////////////

	enum EventResetType : u8
	{
		EventResetType_Auto,
		EventResetType_Manual,
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////

	enum EventCreateType : u8
	{
		EventCreate,
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////

	class EventBase
	{
	public:
		void Destroy();
		void Set();
		void Reset();
		bool IsCreated();
		bool IsSet(u32 timeOutMs = ~0u);
		void* GetHandle();
		static bool IsNative();
		static void ClearCache();
	protected:
		EventBase() = default;
		~EventBase();
		bool Create(EventResetType resetType);
	private:
		void* m_impl = nullptr;
		EventBase(const EventBase&) = delete;
		void operator=(const EventBase&) = delete;
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////

	// Stays set until Reset. Set wakes all waiters.
	// Backed by a kernel object. Use only when the handle is given to the OS.
	class ManualResetEventNative : public EventBase
	{
	public:
		ManualResetEventNative() = default;
		ManualResetEventNative(EventCreateType) { Create(); }
		bool Create() { return EventBase::Create(EventResetType_Manual); }
	};

	#if UBA_USE_PARKINGLOT
	// Stays set until Reset. Set wakes all waiters.
	class ManualResetEvent
	{
	public:
		ManualResetEvent() = default;
		ManualResetEvent(EventCreateType) : state(isCreatedFlag) {}

		bool Create() { state.store(isCreatedFlag, std::memory_order_relaxed); return true; }
		void Destroy() { state.store(0, std::memory_order_relaxed); }
		bool IsCreated() { return state.load(std::memory_order_relaxed) != 0; }

		inline void Set()
		{
			if (!state.load(std::memory_order_relaxed))
				return;
			const u8 lastState = state.exchange(isCreatedFlag | isNotifiedFlag, std::memory_order_release);
			if (!(lastState & isNotifiedFlag) && (lastState & maybeWaitingFlag))
				WakeWaitingThreads();
		}

		inline void Reset()
		{
			state.fetch_and(u8(~isNotifiedFlag), std::memory_order_release);
		}

		inline bool IsSet(u32 timeOutMs = ~0u)
		{
			if (state.load(std::memory_order_acquire) & isNotifiedFlag)
				return true;
			return timeOutMs && IsSetSlow(timeOutMs);
		}

	private:
		bool IsSetSlow(u32 timeOutMs);
		void WakeWaitingThreads();

		// An event that is not created ignores Set and is never set, like the native event.
		static constexpr u8 isCreatedFlag = 1 << 0;
		static constexpr u8 isNotifiedFlag = 1 << 1;
		static constexpr u8 maybeWaitingFlag = 1 << 2;

		Atomic<u8> state = 0;

		ManualResetEvent(const ManualResetEvent&) = delete;
		void operator=(const ManualResetEvent&) = delete;
	};
	#else
	class ManualResetEvent : public ManualResetEventNative
	{
	public:
		using ManualResetEventNative::ManualResetEventNative;
	};
	#endif

	// Each Set lets one IsSet through, which resets the event.
	// Backed by a kernel object. Use only when the handle is given to the OS.
	class AutoResetEventNative : public EventBase
	{
	public:
		AutoResetEventNative() = default;
		AutoResetEventNative(EventCreateType) { Create(); }
		bool Create() { return EventBase::Create(EventResetType_Auto); }
	};

	#if UBA_USE_PARKINGLOT
	// Each Set lets one IsSet through, which resets the event.
	// Set takes a lock when a thread is waiting. Use AutoResetEventNative to Set from a signal handler.
	class AutoResetEvent
	{
	public:
		AutoResetEvent() = default;
		AutoResetEvent(EventCreateType) : state(isCreatedFlag) {}

		bool Create() { state.store(isCreatedFlag, std::memory_order_relaxed); return true; }
		void Destroy() { state.store(0, std::memory_order_relaxed); }
		bool IsCreated() { return state.load(std::memory_order_relaxed) != 0; }

		inline void Set()
		{
			// Always writes, also when already set. The write is what orders this Set against the IsSet
			// that consumes the event, so the consumer sees what the caller wrote before calling Set.
			// Nothing touches the event after the write because the IsSet it lets through may already have destroyed it.
			u8 currentState = state.load(std::memory_order_relaxed);
			do
			{
				if (!currentState)
					return;
				if (currentState & maybeWaitingFlag)
					return SetSlow();
			}
			while (!state.compare_exchange_weak(currentState, u8(currentState | isNotifiedFlag), std::memory_order_release, std::memory_order_relaxed));
		}

		inline void Reset()
		{
			state.fetch_and(u8(~isNotifiedFlag), std::memory_order_release);
		}

		inline bool IsSet(u32 timeOutMs = ~0u)
		{
			u8 currentState = state.load(std::memory_order_acquire);
			while (currentState & isNotifiedFlag)
				if (state.compare_exchange_weak(currentState, u8(currentState & ~isNotifiedFlag), std::memory_order_acquire, std::memory_order_acquire))
					return true;
			return timeOutMs && IsSetSlow(timeOutMs);
		}

	private:
		bool IsSetSlow(u32 timeOutMs);
		void SetSlow();

		// An event that is not created ignores Set and is never set, like the native event.
		static constexpr u8 isCreatedFlag = 1 << 0;
		static constexpr u8 isNotifiedFlag = 1 << 1; // Only set when Set found no thread to hand the event to
		static constexpr u8 maybeWaitingFlag = 1 << 2;

		Atomic<u8> state = 0;

		AutoResetEvent(const AutoResetEvent&) = delete;
		void operator=(const AutoResetEvent&) = delete;
	};
	#else
	class AutoResetEvent : public AutoResetEventNative
	{
	public:
		using AutoResetEventNative::AutoResetEventNative;
	};
	#endif

	////////////////////////////////////////////////////////////////////////////////////////////////////

	class SharedEvent
	{
	public:
		SharedEvent();
		~SharedEvent();
		bool Create(EventResetType resetType);
		bool Create(StringView name, bool isOwner);
		void Destroy();
		void Set();
		bool IsSet(u32 timeOutMs = ~0u);
		void ToString(StringBufferBase& out);
		void* GetHandle();
	private:
		bool IsSemaphore();
		#if PLATFORM_MAC || defined(__aarch64__)
		u64 m_data[16];
		#elif !PLATFORM_WINDOWS
		u64 m_data[13];
		#else
		u64 m_data[2];
		#endif
		SharedEvent(const SharedEvent&) = delete;
		void operator=(const SharedEvent&) = delete;
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////

}

#include "UbaEventWaitOnAddress.inl"

namespace uba
{
	#if PLATFORM_WINDOWS && !UBA_USE_PARKINGLOT
	using ManualResetEventSlim = ManualResetEventWaitOnAddress;
	#else
	using ManualResetEventSlim = ManualResetEvent;
	#endif

	#if PLATFORM_WINDOWS
	using AutoResetEventSlim = AutoResetEventWaitOnAddress;
	#else
	using AutoResetEventSlim = AutoResetEvent;
	#endif
}