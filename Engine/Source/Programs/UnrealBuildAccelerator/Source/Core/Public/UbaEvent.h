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
	class AutoResetEvent : public EventBase
	{
	public:
		AutoResetEvent() = default;
		AutoResetEvent(EventCreateType) { Create(); }
		bool Create() { return EventBase::Create(EventResetType_Auto); }
	};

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