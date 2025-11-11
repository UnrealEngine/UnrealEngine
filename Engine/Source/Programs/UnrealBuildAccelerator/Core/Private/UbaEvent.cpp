// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaEvent.h"
#include "UbaDefinitions.h"
#include "UbaPlatform.h"
#include "UbaStringBuffer.h"
#include "UbaSynchronization.h"

#define UBA_TEST_WAIT_QUALITY 0
#define UBA_TEST_WINDOWS_SEMAPHORES 0

namespace uba
{
	struct ResetTypeWithPadding
	{
		u8 padding; // This is to map into SharedEvent under the hood
		EventResetType value;
	};

	struct EventHeader
	{
		EventHeader() { m_next = nullptr; }
		union
		{
			ResetTypeWithPadding m_resetType;
			EventHeader* m_next;
		};
	};
}

#include "UbaEventPThread.inl"
#include "UbaEventMachSemaphore.inl"
#include "UbaEventDispatchSemaphore.inl"
#include "UbaEventPosixSemaphore.inl"
#include "UbaEventWin32.inl"


namespace uba
{
#if UBA_USE_NATIVE_MAC_SEMAPHORES
	bool Event::IsNative() { return false; }
	using EventImpl = EventDispatchSemaphore;
	using SharedEventSemaphoreImpl = EventMachSemaphore;
	using SharedEventImpl = EventPThread;
#elif !PLATFORM_WINDOWS
	bool Event::IsNative() { return false; }
	using EventImpl = EventPThread;
	using SharedEventSemaphoreImpl = EventPosixSemaphore;
	using SharedEventImpl = EventPThread;
#else
	using SharedEventSemaphoreImpl = EventWin32;
	using SharedEventImpl = EventWin32;
	#if UBA_TEST_WINDOWS_SEMAPHORES
	using EventImpl = EventDispatchSemaphore;
	HANDLE GetNativeHandle(EventImpl& e) { return 0; }
	bool Event::IsNative() { return false; }
	#else
	using EventImpl = EventWin32;
	HANDLE GetNativeHandle(EventImpl& e) { return e.m_handle; }
	bool Event::IsNative() { return true; }
	#endif
#endif

	Futex g_firstEventLock[2];
	EventHeader* g_firstEvent[2];

	Event::Event(EventResetType resetType)
	{
		Create(resetType);
	}

	Event::~Event()
	{
		Destroy();
	}

	bool Event::Create(EventResetType resetType)
	{
		EventImpl* impl = nullptr;
		SCOPED_FUTEX(g_firstEventLock[resetType], lock);
		auto*& first = g_firstEvent[resetType];
		if (first)
		{
			impl = (EventImpl*)first;
			first = impl->m_next;
		}
		lock.Leave();

		if (!impl)
		{
			impl = new EventImpl();
			impl->Create(resetType);
		}
		else
		{
			impl->Reset();
			impl->m_resetType.value = resetType; // union with next
		}

		m_impl = impl;
		return true;
	}

	void Event::Destroy()
	{
		if (!m_impl)
			return;
		auto impl = (EventImpl*)m_impl;
		m_impl = nullptr;
		auto resetType = impl->m_resetType.value;
		auto*& first = g_firstEvent[resetType];
		SCOPED_FUTEX(g_firstEventLock[resetType], l);
		impl->m_next = first;
		first = impl;
	}

	void Event::Set()
	{
		if (m_impl)
			((EventImpl*)m_impl)->Set();
	}

	void Event::Reset()
	{
		if (m_impl)
			((EventImpl*)m_impl)->Reset();
	}

	bool Event::IsCreated()
	{
		return m_impl != nullptr;
	}

	bool Event::IsSet(u32 timeOutMs)
	{
		if (m_impl)
			return ((EventImpl*)m_impl)->IsSet(timeOutMs);
		return false;
	}

	void* Event::GetHandle()
	{
		#if PLATFORM_WINDOWS
		if (!m_impl)
			return nullptr;
		return GetNativeHandle(*(EventImpl*)m_impl);
		#else
		UBA_ASSERTF(false, "Event::GetHandle not available");
		return nullptr;
		#endif
	}


	SharedEvent::SharedEvent()
	{
		*((u8*)m_data) = 0;
		static_assert(sizeof(m_data) >= sizeof(SharedEventImpl));
		static_assert(sizeof(m_data) >= sizeof(SharedEventSemaphoreImpl));
	}

	SharedEvent::~SharedEvent()
	{
		Destroy();
	}

	bool SharedEvent::Create(EventResetType resetType)//, bool shared)
	{
		UBA_ASSERT(*((u8*)m_data) == 0);
		new (m_data) SharedEventImpl();
		UBA_ASSERT(*((u8*)m_data) == 0);
		*((u8*)m_data) = 1;
		if (!((SharedEventImpl&)m_data).Create(resetType, true))
			return false;
		UBA_ASSERT(*((u8*)m_data) == 1);
		return true;
	}

	bool SharedEvent::Create(StringView name, bool isOwner)
	{
		UBA_ASSERT(*((u8*)m_data) == 0);
		new (m_data) SharedEventSemaphoreImpl();
		*((u8*)m_data) = 2;
		return ((SharedEventSemaphoreImpl&)m_data).Create(name, isOwner);
	}

	void SharedEvent::Destroy()
	{
		if (*((u8*)m_data) == 0)
			return;

		if (IsSemaphore())
		{
			((SharedEventSemaphoreImpl&)m_data).Destroy();
			((SharedEventSemaphoreImpl&)m_data).~SharedEventSemaphoreImpl();
		}
		else
		{
			((SharedEventImpl&)m_data).Destroy();
			((SharedEventImpl&)m_data).~SharedEventImpl();
		}
		*((u8*)m_data) = 0;
	}

	void SharedEvent::Set()
	{
		if (*((u8*)m_data) == 0)
			return;

		if (IsSemaphore())
			((SharedEventSemaphoreImpl&)m_data).Set();
		else
			((SharedEventImpl&)m_data).Set();
	}

	bool SharedEvent::IsSet(u32 timeOutMs)
	{
		if (*((u8*)m_data) == 0)
			return false;

		if (IsSemaphore())
			return ((SharedEventSemaphoreImpl&)m_data).IsSet(timeOutMs);
		else
			return ((SharedEventImpl&)m_data).IsSet(timeOutMs);
	}

	bool SharedEvent::IsSemaphore()
	{
		return *((u8*)m_data) == 2;
	}

	void SharedEvent::ToString(StringBufferBase& out)
	{
		UBA_ASSERT(IsSemaphore());
		((SharedEventSemaphoreImpl&)m_data).ToString(out);
	}

	void* SharedEvent::GetHandle()
	{
		UBA_ASSERT(!IsSemaphore());
		#if PLATFORM_WINDOWS
		return ((SharedEventImpl*)m_data)->m_handle;
		#else
		UBA_ASSERTF(false, "Event::GetHandle not available");
		return nullptr;
		#endif
	}
}
