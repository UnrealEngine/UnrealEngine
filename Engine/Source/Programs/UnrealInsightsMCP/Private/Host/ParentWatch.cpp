// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ParentWatch.h"

#include "HAL/PlatformTime.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <TlHelp32.h>
#include "Windows/HideWindowsPlatformTypes.h"
#elif PLATFORM_UNIX || PLATFORM_MAC
#include <unistd.h>
#endif

namespace McpHost
{
	namespace
	{
		constexpr double ParentWatchIntervalSeconds = 1.0;

#if PLATFORM_WINDOWS
		DWORD FindParentProcessId()
		{
			DWORD ParentId = 0;
			const HANDLE Snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
			if (Snapshot == INVALID_HANDLE_VALUE)
			{
				return 0;
			}
			PROCESSENTRY32W Entry;
			Entry.dwSize = sizeof(Entry);
			const DWORD ProcessId = ::GetCurrentProcessId();
			for (BOOL bMore = ::Process32FirstW(Snapshot, &Entry); bMore; bMore = ::Process32NextW(Snapshot, &Entry))
			{
				if (Entry.th32ProcessID == ProcessId)
				{
					ParentId = Entry.th32ParentProcessID;
					break;
				}
			}
			::CloseHandle(Snapshot);
			return ParentId;
		}

		bool StartedBeforeThisProcess(HANDLE Process)
		{
			FILETIME Creation, Exit, Kernel, User;
			FILETIME OwnCreation, OwnExit, OwnKernel, OwnUser;
			if (!::GetProcessTimes(Process, &Creation, &Exit, &Kernel, &User)
				|| !::GetProcessTimes(::GetCurrentProcess(), &OwnCreation, &OwnExit, &OwnKernel, &OwnUser))
			{
				return true;
			}
			return ::CompareFileTime(&Creation, &OwnCreation) <= 0;
		}

		/** When Process started (its creation time), or 0 if it cannot be read. */
		uint64 ReadProcessStartTime(HANDLE Process)
		{
			FILETIME Creation, Exit, Kernel, User;
			if (!::GetProcessTimes(Process, &Creation, &Exit, &Kernel, &User))
			{
				return 0;
			}
			return (static_cast<uint64>(Creation.dwHighDateTime) << 32) | Creation.dwLowDateTime;
		}
#endif
	}

	FParentWatch::FParentWatch()
	{
#if PLATFORM_WINDOWS
		// Windows does not reparent orphans: the snapshot names the parent's pid even after it exited.
		Watch(FindParentProcessId(), /*bCheckStartedBefore*/ true, /*InParentStartTime*/ 0);
#elif PLATFORM_UNIX || PLATFORM_MAC
		Watch(static_cast<uint32>(getppid()), /*bCheckStartedBefore*/ true, /*InParentStartTime*/ 0);
#endif
	}

	FParentWatch::FParentWatch(uint32 InParentId, uint64 InParentStartTime)
	{
		// The start time the parent passed tells it from a process that got its pid after it exited, by equality. Not by
		// order, as for the proxy's parent: start times come from the system clock, and a clock set back between the two
		// starts would make a running parent look newer, and end its export.
		Watch(InParentId, /*bCheckStartedBefore*/ false, InParentStartTime);
	}

	FParentWatch::~FParentWatch()
	{
#if PLATFORM_WINDOWS
		if (ParentHandle != nullptr)
		{
			::CloseHandle(ParentHandle);
		}
#endif
	}

	void FParentWatch::Watch(uint32 InParentId, bool bCheckStartedBefore, uint64 InParentStartTime)
	{
#if PLATFORM_WINDOWS
		if (InParentId == 0)
		{
			return;
		}
		ParentHandle = ::OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, /*bInheritHandle*/ 0, InParentId);
		if (ParentHandle == nullptr)
		{
			// No such process: the parent already exited. Other failures (access denied) leave the watch blind.
			bParentGone = ::GetLastError() == ERROR_INVALID_PARAMETER;
			return;
		}
		// A start time that cannot be read leaves the watch on this process.
		const uint64 StartTime = InParentStartTime != 0 ? ReadProcessStartTime(ParentHandle) : 0;
		if ((bCheckStartedBefore && !StartedBeforeThisProcess(ParentHandle))
			|| (StartTime != 0 && StartTime != InParentStartTime))
		{
			// The parent exited, and its pid now belongs to another process.
			::CloseHandle(ParentHandle);
			ParentHandle = nullptr;
			bParentGone = true;
		}
#elif PLATFORM_UNIX || PLATFORM_MAC
		ParentId = InParentId;
#endif
	}

	uint64 FParentWatch::GetThisProcessStartTime()
	{
#if PLATFORM_WINDOWS
		return ReadProcessStartTime(::GetCurrentProcess());
#else
		return 0;
#endif
	}

	bool FParentWatch::IsParentAlive()
	{
		const double NowSeconds = FPlatformTime::Seconds();
		if (NowSeconds < NextCheckSeconds)
		{
			return true;
		}
		NextCheckSeconds = NowSeconds + ParentWatchIntervalSeconds;
#if PLATFORM_WINDOWS
		return !bParentGone && (ParentHandle == nullptr || ::WaitForSingleObject(ParentHandle, 0) == WAIT_TIMEOUT);
#elif PLATFORM_UNIX || PLATFORM_MAC
		// An orphan is reparented to init or a subreaper.
		return static_cast<uint32>(getppid()) == ParentId;
#else
		return true;
#endif
	}
}
