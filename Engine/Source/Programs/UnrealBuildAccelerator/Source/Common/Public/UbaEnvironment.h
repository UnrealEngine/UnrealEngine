// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	bool ExpandEnvironmentStringsW(StringBufferBase& out, const tchar* source);
	u32 GetLogicalProcessorCount();
	u32 GetProcessorGroupCount();

	void ElevateCurrentThreadPriority();
	void PrefetchVirtualMemory(const void* mem, u64 size);
	void TouchPages(const void* mem, u64 size); // Reads one byte per OsPageSize so page faults of a file-backed view happen here
	void TouchPagesTracked(const void* mem, u64 size, const tchar* ioTrackName); // TouchPages inside a MappedRead IoTrack claim. Not for detours, claiming uses thread_local

	void GetMachineId(StringBufferBase& out);
	// Total is the commit limit on windows, physical alone elsewhere and under wine. Available is MemAvailable on linux, which counts only part of the reclaimable cache and so reads lower than the windows figure for the same workload: a reserve tuned against one does not transfer. False means nothing measured the machine. Prefer GetMemoryInfo2
	bool GetMemoryInfo(Logger& logger, u64& outAvailable, u64& outTotal);

	struct MemoryInfo
	{
		u64 physicalTotal = 0;
		u64 physicalAvailable = 0;
		u64 commitLimit = 0; // Physical plus page file. Equals physicalTotal where there is nothing to query, making commit guards no-ops there
		u64 commitAvailable = 0;
		u64 commitCharge = 0;
		u64 pageFileTotal = 0; // Page file or swap only, excluding physical. Zero where it cannot be queried, which is not the same as a machine with no page file
		u64 pageFileInUse = 0; // Bytes actually written out, unlike commitCharge minus physical use, which counts committed pages that were never touched
	};

	enum class MemThresholdMode : u8
	{
		Legacy, // Both percentages apply to GetMemoryInfo's total, so a kill percent under the commit-to-physical ratio cannot fire before the machine pages
		Split, // Physical and commit each get their own wait/kill pair, compared against their own measured quantity, whichever trips first
		Headroom, // Same two axes, but each threshold is its base minus a reserve in bytes rather than a fraction of it
	};

	bool GetMemoryInfo2(Logger& logger, MemoryInfo& out); // Raw numbers only, nothing derived and nothing latched

	struct MemInfoValues
	{
		u64 memTotal = 0;
		u64 memAvailable = 0;
		u64 swapTotal = 0;
		u64 swapFree = 0;
		u64 commitLimit = 0; // CommitLimit and Committed_AS are the kernel's own commit accounting, which physical plus swap only approximates. Zero when the file does not report them
		u64 committedAs = 0;
		u64 cgroupLimit = 0; // A container sees the host's figures in /proc/meminfo, so its own limit is the only one that bounds it. Zero when there is no limit to honour
		u64 cgroupCurrent = 0;
		u64 cgroupCache = 0; // Of cgroupCurrent, the part that is reclaimable page cache
		bool commitEnforced = false; // vm.overcommit_memory == 2. Otherwise CommitLimit bounds nothing and Committed_AS routinely passes it
	};
	// Parses a linux /proc/meminfo. Wine exposes the host's copy under Z:, so the windows build reads it too rather than trusting the counters wine synthesizes. False when the file is absent or predates MemAvailable
	bool ReadMemInfoFile(MemInfoValues& out, const tchar* fileName); // Declared here so a test can drive the parse and the derivation
	void MemoryInfoFromMemInfo(MemoryInfo& out, const MemInfoValues& values);
	void InvalidateHostMemInfo(); // The two getters above reuse one parse for a few milliseconds. A caller re-reading to see whether something it just did freed memory has to drop that first
	bool HostMemInfoWasLastGood(); // True when the last getter call on this thread did not read the host's file and returned the last good values or wine's synthesized ones instead, which may not be acted on with a kill
	bool TryParseMemThresholdMode(MemThresholdMode& out, const tchar* str);
	inline u64 MemPercentOf(u64 value, u8 percent) { return u64(double(value) * double(percent) / 100.0); }
	// Zero gives the base back, arming the axis at the limit rather than disabling it. At or above the base clamps to one byte, since zero is what a threshold comparison reads as "axis off"
	inline u64 MemReserveBelow(u64 value, u64 reserve) { return reserve < value ? value - reserve : 1; }

	// A reserve is configured in bytes, so on a small enough machine a few gb is a quarter of it. Every Headroom threshold, host or helper, has to pass its reserve through this against its own axis
	constexpr u8 MemReserveCapPercent = 10;
	inline u64 MemCapReserve(u64 reserve, u64 axisTotal, u8 capPercent = MemReserveCapPercent) { u64 cap = MemPercentOf(axisTotal, capPercent); return reserve < cap ? reserve : cap; }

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

	#if PLATFORM_WINDOWS
	StringView GetUbaWineModulePath();
	void* GetUbaWineModule();
	#endif
}
