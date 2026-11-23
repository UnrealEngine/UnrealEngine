// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaBase.h"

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
	class ManualResetEvent : public EventBase
	{
	public:
		ManualResetEvent() = default;
		ManualResetEvent(EventCreateType) { Create(); }
		bool Create() { return EventBase::Create(EventResetType_Manual); }
	};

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
	#if PLATFORM_WINDOWS
	using ManualResetEventSlim = ManualResetEventWaitOnAddress;
	using AutoResetEventSlim = AutoResetEventWaitOnAddress;
	#else
	using ManualResetEventSlim = ManualResetEvent;
	using AutoResetEventSlim = AutoResetEvent;
	#endif
}