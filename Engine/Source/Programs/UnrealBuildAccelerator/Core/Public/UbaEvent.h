// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaBase.h"

namespace uba
{
	class StringBufferBase;
	struct StringView;

	enum EventResetType : u8
	{
		EventResetType_Auto,
		EventResetType_Manual,
	};

	class Event
	{
	public:
		Event() = default;
		Event(EventResetType resetType);
		~Event();
		bool Create(EventResetType resetType);
		void Destroy();
		void Set();
		void Reset();
		bool IsCreated();
		bool IsSet(u32 timeOutMs = ~0u);
		void* GetHandle();
	private:
		void* m_impl = nullptr;
		Event(const Event&) = delete;
		void operator=(const Event&) = delete;
	};

#if !PLATFORM_WINDOWS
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
		bool IsSemaphore();
		void ToString(StringBufferBase& out);
	private:
		#if PLATFORM_MAC || defined(__aarch64__)
		u64 m_data[16];
		#else
		u64 m_data[13];
		#endif
		SharedEvent(const SharedEvent&) = delete;
		void operator=(const SharedEvent&) = delete;
	};
#endif
}
