// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaLogger.h"

namespace uba
{
	enum MutexHandle : u64 {};
	inline constexpr MutexHandle InvalidMutexHandle = MutexHandle(0);
	MutexHandle CreateMutexW(bool bInitialOwner, const tchar* name);
	void ReleaseMutex(MutexHandle mutex);
	void CloseMutex(MutexHandle mutex);

	enum ProcHandle : u64 {};
	inline constexpr ProcHandle InvalidProcHandle = (ProcHandle)0ull;
	ProcHandle GetCurrentProcessHandle();

	u32 GetEnvironmentVariableW(const tchar* name, tchar* buffer, u32 nSize);
	bool SetEnvironmentVariableW(const tchar* name, const tchar* value);
	u32 ExpandEnvironmentStringsW(const tchar* lpSrc, tchar* lpDst, u32 nSize);
	u32 GetLogicalProcessorCount();
	u32 GetProcessorGroupCount();

	void ElevateCurrentThreadPriority();
	void PrefetchVirtualMemory(const void* mem, u64 size);

	void GetMachineId(StringBufferBase& out);
	bool GetMemoryInfo(Logger& logger, u64& outAvailable, u64& outTotal, u64* outMaxPageFileSize = nullptr);
	void GetSystemInfo(Logger& logger, StringBufferBase& out);
	bool GetCpuTime(u64& outTotalTime, u64& outIdleTime, u64* outIoWait = nullptr); // outIoWait set to ~0 on platforms without iowait accounting (everything but linux)
	u64 GetDiskFreeBytes(const tchar* dir);

	struct NicThrottleCounter // A nic driver stat indicating the hypervisor/network is throttling traffic (packets queued/dropped)
	{
		char interfaceName[16];
		char name[32]; // e.g. pps_allowance_exceeded - packet rate cap, the one jumbo frames help against (fewer packets per byte)
		u64 value;
	};
	u32 GetNicThrottleCounters(NicThrottleCounter* out, u32 capacity); // Scans ethtool stats on all nics for throttle counters (*allowance_exceeded*). Linux only; aws ena exposes these, gcp/azure drivers currently have no equivalent
	bool GetTcpTimestampsEnabled(bool& outEnabled); // Linux only; PAWS requires this. Returns false if not readable (non-linux)
	u32 GetMaxNicMtu(); // Largest MTU across non-loopback nics (linux). 0 if unknown. >=9000 == jumbo frames enabled
	bool GetMemoryMapCounts(u64& outCount, u64& outMax); // Process memory mapping (vma) count vs kernel limit (vm.max_map_count). Linux only. mmap fails with ENOMEM at the limit regardless of free ram

	void SetMemoryWorkingSet(Logger& logger, u64 minWorkingSet);
	void LockMemory(Logger& logger, void* dest, u64 size, const tchar* hint);

	#if !PLATFORM_WINDOWS
	void SetupOrphanReaper(); // Fork sidecar surviving host death; kills every descendant (cgroup.kill on Linux, ps-sid walk on macOS).
	void CancelProcessTree(int leaderPid); // Synchronous SIGKILL of leader + every descendant via kill(-pgid) + /proc walk by UBA_SESSION_PROCESS.
	#if PLATFORM_LINUX
	const char* GetOrphanReaperCgroup(); // Cgroup v2 path created by SetupOrphanReaper; empty when delegation unavailable.
	#endif
	#endif // !PLATFORM_WINDOWS

	#if PLATFORM_WINDOWS
	StringView GetUbaWineModulePath();
	void* GetUbaWineModule();
	#endif
}