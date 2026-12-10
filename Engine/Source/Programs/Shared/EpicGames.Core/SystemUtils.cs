// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Threading;
using System.Threading.Tasks;

namespace EpicGames.Core;

/// <summary>
/// Utilities for querying system hardware information such as processor counts, memory availability, and CPU utilization.
/// </summary>
public static class SystemUtils
{
	#region Processor Count

	[SupportedOSPlatform("windows")]
	enum LogicalProcessorRelationship
	{
		RelationProcessorCore,
		RelationNumaNode,
		RelationCache,
		RelationProcessorPackage,
		RelationGroup,
		RelationAll = 0xffff
	}

	[SupportedOSPlatform("windows")]
	[DllImport("kernel32.dll", SetLastError = true)]
	static extern bool GetLogicalProcessorInformationEx(LogicalProcessorRelationship relationshipType, IntPtr buffer, ref uint returnedLength);

	// int sysctlbyname(const char *name, void *oldp, size_t *oldlenp, void *newp, size_t newlen); // from man page
#pragma warning disable CA2101 // libc takes UTF-8 strings, which is what the default marshalling gives outside Windows
	[SupportedOSPlatform("macos")]
	[DllImport("libc")]
	static extern int sysctlbyname(string name, out int oldp, ref ulong oldlenp, IntPtr newp, ulong newlen);

	[SupportedOSPlatform("macos")]
	[DllImport("libc")]
	static extern int sysctlbyname(string name, out ulong oldp, ref ulong oldlenp, IntPtr newp, ulong newlen);
#pragma warning restore CA2101

	[SupportedOSPlatform("linux")]
	[DllImport("libc")]
	static extern long sysconf(int name);

	/// <summary>
	/// Gets the number of logical cores. We use this rather than Environment.ProcessorCount when possible to handle machines with > 64 cores (the single group limit available to the .NET framework).
	/// </summary>
	/// <returns>The number of logical cores.</returns>
	public static int GetLogicalProcessorCount()
	{
		// This function uses Windows P/Invoke calls; if we're not running on Windows, just return the default.
		if (OperatingSystem.IsWindows())
		{
			const int ERROR_INSUFFICIENT_BUFFER = 122;

			// Determine the required buffer size to store the processor information
			uint returnLength = 0;
			if (!GetLogicalProcessorInformationEx(LogicalProcessorRelationship.RelationGroup, IntPtr.Zero, ref returnLength) && Marshal.GetLastWin32Error() == ERROR_INSUFFICIENT_BUFFER)
			{
				// Allocate a buffer for it
				IntPtr ptr = Marshal.AllocHGlobal((int)returnLength);
				try
				{
					if (GetLogicalProcessorInformationEx(LogicalProcessorRelationship.RelationGroup, ptr, ref returnLength))
					{
						int count = 0;
						for (int pos = 0; pos < returnLength;)
						{
							LogicalProcessorRelationship type = (LogicalProcessorRelationship)Marshal.ReadInt16(ptr, pos);
							if (type == LogicalProcessorRelationship.RelationGroup)
							{
								// Read the values from the embedded GROUP_RELATIONSHIP structure
								int groupRelationshipPos = pos + 8;
								int activeGroupCount = Marshal.ReadInt16(ptr, groupRelationshipPos + 2);

								// Read the processor counts from the embedded PROCESSOR_GROUP_INFO structures
								int groupInfoPos = groupRelationshipPos + 24;
								for (int groupIdx = 0; groupIdx < activeGroupCount; groupIdx++)
								{
									count += Marshal.ReadByte(ptr, groupInfoPos + 1);
									groupInfoPos += 40 + IntPtr.Size;
								}
							}
							pos += Marshal.ReadInt32(ptr, pos + 4);
						}
						return count;
					}
				}
				finally
				{
					Marshal.FreeHGlobal(ptr);
				}
			}
		}
		else if (OperatingSystem.IsLinux())
		{
			// _SC_NPROCESSORS_ONLN, from <unistd.h>
			const int SC_NPROCESSORS_ONLN = 84;

			long count = sysconf(SC_NPROCESSORS_ONLN);
			if (count > 0)
			{
				return (int)count;
			}
		}
		return Environment.ProcessorCount;
	}

	/// <summary>
	/// Gets the number of physical cores, excluding hyper threading.
	/// </summary>
	/// <returns>The number of physical cores, or -1 if it could not be obtained</returns>
	public static int GetPhysicalProcessorCount()
	{
		if (OperatingSystem.IsWindows())
		{
			const int ERROR_INSUFFICIENT_BUFFER = 122;

			// Determine the required buffer size to store the processor information
			uint returnLength = 0;
			if (!GetLogicalProcessorInformationEx(LogicalProcessorRelationship.RelationProcessorCore, IntPtr.Zero,
				ref returnLength) && Marshal.GetLastWin32Error() == ERROR_INSUFFICIENT_BUFFER)
			{
				// Allocate a buffer for it
				IntPtr ptr = Marshal.AllocHGlobal((int)returnLength);
				try
				{
					if (GetLogicalProcessorInformationEx(LogicalProcessorRelationship.RelationProcessorCore, ptr,
						ref returnLength))
					{
						// As per-MSDN, this will return one structure per physical processor. Each SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX structure is of a variable size, so just skip
						// through the list and count the number of entries.
						int count = 0;
						for (int pos = 0; pos < returnLength;)
						{
							LogicalProcessorRelationship type =
								(LogicalProcessorRelationship)Marshal.ReadInt16(ptr, pos);
							if (type == LogicalProcessorRelationship.RelationProcessorCore)
							{
								count++;
							}

							pos += Marshal.ReadInt32(ptr, pos + 4);
						}

						return count;
					}
				}
				finally
				{
					Marshal.FreeHGlobal(ptr);
				}
			}
		}
		else if (OperatingSystem.IsMacOS())
		{
			ulong size = 4;
			if (0 == sysctlbyname("hw.physicalcpu", out int value, ref size, IntPtr.Zero, 0))
			{
				return value;
			}
		}
		else if (OperatingSystem.IsLinux())
		{
			DirectoryReference cpuDir = new("/sys/devices/system/cpu");
			FileReference onlineFile = FileReference.Combine(cpuDir, "online");
			if (FileReference.Exists(onlineFile))
			{
				// Hyperthreads of a core share one sibling list
				HashSet<string> cores = [];
				foreach (int cpu in ParseLinuxCpuList(FileReference.ReadAllText(onlineFile)))
				{
					FileReference siblingsFile = FileReference.Combine(cpuDir, $"cpu{cpu}", "topology", "thread_siblings_list");
					if (!FileReference.Exists(siblingsFile))
					{
						return -1;
					}
					cores.Add(FileReference.ReadAllText(siblingsFile).Trim());
				}
				return cores.Count;
			}
		}

		return -1;
	}

	/// <summary>
	/// Expands a sysfs cpu list into cpu numbers.
	/// </summary>
	/// <param name="cpuList">Cpu list such as "0-3,8-11"</param>
	/// <returns>The cpu numbers.</returns>
	internal static IEnumerable<int> ParseLinuxCpuList(string cpuList)
	{
		foreach (string range in cpuList.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
		{
			int separatorIndex = range.IndexOf('-', StringComparison.Ordinal);
			if (separatorIndex < 0)
			{
				yield return Int32.Parse(range);
			}
			else
			{
				int lastCpu = Int32.Parse(range.AsSpan(separatorIndex + 1));
				for (int cpu = Int32.Parse(range.AsSpan(0, separatorIndex)); cpu <= lastCpu; cpu++)
				{
					yield return cpu;
				}
			}
		}
	}

	/// <summary>
	/// Gets if the processor has asymmetrical cores (Windows only)
	/// </summary>
	/// <returns></returns>
	public static bool IsAsymmetricalProcessor()
	{
		int logicalCores = GetLogicalProcessorCount();
		int physicalCores = GetPhysicalProcessorCount();

		if (physicalCores <= 0 || physicalCores == logicalCores)
		{
			return false;
		}

		return logicalCores != physicalCores * 2;
	}

	#endregion

	#region Memory

	/// <summary>
	/// Gets the total memory bytes available, based on what is known to the garbage collector.
	/// </summary>
	/// <remarks>This will return a max of 2GB for a 32bit application.</remarks>
	/// <returns>The total memory available, in bytes.</returns>
	public static long GetAvailableMemoryBytes()
	{
		GCMemoryInfo memoryInfo = GC.GetGCMemoryInfo();
		// TotalAvailableMemoryBytes will be 0 if garbage collection has not run yet
		return memoryInfo.TotalAvailableMemoryBytes != 0 ? memoryInfo.TotalAvailableMemoryBytes : -1;
	}

	// MEMORYSTATUSEX, from <sysinfoapi.h>
	[SupportedOSPlatform("windows")]
	[StructLayout(LayoutKind.Sequential)]
	[SuppressMessage("Style", "IDE1006:Naming Styles", Justification = "Field names match the Win32 definition")]
	[SuppressMessage("StyleCop.CSharp.NamingRules", "SA1305:FieldNamesMustNotUseHungarianNotation", Justification = "Field names match the Win32 definition")]
	struct MemoryStatusEx
	{
		public uint dwLength;
		public uint dwMemoryLoad;
		public ulong ullTotalPhys;
		public ulong ullAvailPhys;
		public ulong ullTotalPageFile;
		public ulong ullAvailPageFile;
		public ulong ullTotalVirtual;
		public ulong ullAvailVirtual;
		public ulong ullAvailExtendedVirtual;
	}

	[SupportedOSPlatform("windows")]
	[DllImport("kernel32.dll", SetLastError = true)]
	static extern bool GlobalMemoryStatusEx(ref MemoryStatusEx lpBuffer);

	// vm_statistics64, based on the definition in <mach/vm_statistics.h>
	[StructLayout(LayoutKind.Sequential)]
	[SuppressMessage("Style", "IDE1006:Naming Styles", Justification = "Field names match the definition in <mach/vm_statistics.h>")]
	struct VmStatistics64
	{
		/*natural_t*/
		public int free_count;              /* # of pages free */
		/*natural_t*/
		public int active_count;            /* # of pages active */
		/*natural_t*/
		public int inactive_count;          /* # of pages inactive */
		/*natural_t*/
		public int wire_count;              /* # of pages wired down */
		/*uint64_t */
		public ulong zero_fill_count;        /* # of zero fill pages */
		/*uint64_t */
		public ulong reactivations;        /* # of pages reactivated */
		/*uint64_t */
		public ulong pageins;              /* # of pageins */
		/*uint64_t */
		public ulong pageouts;             /* # of pageouts */
		/*uint64_t */
		public ulong faults;               /* # of faults */
		/*uint64_t */
		public ulong cow_faults;            /* # of copy-on-writes */
		/*uint64_t */
		public ulong lookups;              /* object cache lookups */
		/*uint64_t */
		public ulong hits;                 /* object cache hits */
		/*uint64_t */
		public ulong purges;               /* # of pages purged */
		/*natural_t*/
		public int purgeable_count;         /* # of pages purgeable */
		/*
          	 * NB: speculative pages are already accounted for in "free_count",
          	 * so "speculative_count" is the number of "free" pages that are
          	 * used to hold data that was read speculatively from disk but
          	 * haven't actually been used by anyone so far.
          	 */
		/*natural_t*/
		public int speculative_count;       /* # of pages speculative */

		/* added for rev1 */
		/*uint64_t */
		public ulong decompressions;       /* # of pages decompressed */
		/*uint64_t */
		public ulong compressions;         /* # of pages compressed */
		/*uint64_t */
		public ulong swapins;              /* # of pages swapped in (via compression segments) */
		/*uint64_t */
		public ulong swapouts;             /* # of pages swapped out (via compression segments) */
		/*natural_t*/
		public int compressor_page_count;    /* # of pages used by the compressed pager to hold all the compressed data */
		/*natural_t*/
		public int throttled_count;         /* # of pages throttled */
		/*natural_t*/
		public int external_page_count;      /* # of pages that are file-backed (non-swap) */
		/*natural_t*/
		public int internal_page_count;      /* # of pages that are anonymous */
		/*uint64_t */
		public ulong total_uncompressed_pages_in_compressor; /* # of pages (uncompressed) held within the compressor. */
	} // __attribute__((aligned(8)));

	// kern_return_t host_statistics64(host_t host_priv, host_flavor_t flavor, host_info64_t host_info64_out, mach_msg_type_number_t *host_info64_outCnt); // from <mach/mach_host.h>
	[SupportedOSPlatform("macos")]
	[DllImport("libc")]
	static extern int host_statistics64(IntPtr hostPriv, int flavor, out VmStatistics64 hostInfo64Out, ref uint hostInfoCount);

	// mach_port_t mach_host_self() // from <mach/mach_init.h>
	[SupportedOSPlatform("macos")]
	[DllImport("libc")]
	static extern IntPtr mach_host_self();

	/// <summary>
	/// Gets the total system memory in bytes based on what is known to the garbage collector.
	/// </summary>
	/// <remarks>This will return a max of 2GB for a 32bit application.</remarks>
	/// <returns>The total system memory, in bytes.</returns>
	public static long GetTotalSystemMemoryBytes()
	{
		GCMemoryInfo memoryInfo = GC.GetGCMemoryInfo();
		return memoryInfo.TotalAvailableMemoryBytes;
	}

	/// <summary>
	/// Gets the total memory bytes free, based on what is known to the garbage collector.
	/// </summary>
	/// <remarks>This will return a max of 2GB for a 32bit application.</remarks>
	/// <returns>The total memory free, in bytes.</returns>
	public static long GetFreeMemoryBytes()
	{
		GCMemoryInfo memoryInfo = GC.GetGCMemoryInfo();
		// TotalAvailableMemoryBytes will be 0 if garbage collection has not run yet
		return memoryInfo.TotalAvailableMemoryBytes != 0 ? memoryInfo.TotalAvailableMemoryBytes - memoryInfo.MemoryLoadBytes : -1;
	}

	/// <summary>
	/// Gets the current amount of committed (virtual) memory in bytes.
	/// On Windows, this is the total page file usage (RAM + page file consumed by all processes).
	/// On Linux, this is the Committed_AS value from /proc/meminfo.
	/// On macOS, this is an approximation based on wired + active + inactive + compressor pages.
	/// </summary>
	/// <returns>Currently committed memory in bytes, or -1 if unavailable.</returns>
	public static long GetCurrentCommittedMemoryBytes()
	{
		if (OperatingSystem.IsWindows())
		{
			MemoryStatusEx status = new() { dwLength = (uint)Marshal.SizeOf<MemoryStatusEx>() };
			if (GlobalMemoryStatusEx(ref status))
			{
				return (long)(status.ullTotalPageFile - status.ullAvailPageFile);
			}
		}
		else if (OperatingSystem.IsLinux())
		{
			long kb = ReadProcMemInfoKilobytes("Committed_AS");
			if (kb >= 0)
			{
				return kb * 1024L;
			}
		}
		else if (OperatingSystem.IsMacOS())
		{
			const int HOST_VM_INFO64 = 4;
			int hostVmInfo64Count = Marshal.SizeOf<VmStatistics64>() / 4;
			uint structSize = (uint)hostVmInfo64Count;
			IntPtr host = mach_host_self();
			if (host_statistics64(host, HOST_VM_INFO64, out VmStatistics64 memoryStatistics, ref structSize) == 0)
			{
				ulong outSize = 4;
				if (0 != sysctlbyname("hw.pagesize", out int pageSize, ref outSize, IntPtr.Zero, 0))
				{
					pageSize = 4096;
				}
				long committed = (long)pageSize * ((long)memoryStatistics.wire_count + memoryStatistics.active_count + memoryStatistics.inactive_count + memoryStatistics.compressor_page_count);
				return committed;
			}
		}
		return -1;
	}

	/// <summary>
	/// Gets the maximum amount of memory that can be committed in bytes (commit limit).
	/// On Windows, this is the total page file size (RAM + page file capacity).
	/// On Linux, this is the CommitLimit value from /proc/meminfo.
	/// On macOS, this is the total physical RAM (hw.memsize).
	/// </summary>
	/// <returns>Commit limit in bytes, or -1 if unavailable.</returns>
	public static long GetMaxCommittedMemoryBytes()
	{
		if (OperatingSystem.IsWindows())
		{
			MemoryStatusEx status = new() { dwLength = (uint)Marshal.SizeOf<MemoryStatusEx>() };
			if (GlobalMemoryStatusEx(ref status))
			{
				return (long)status.ullTotalPageFile;
			}
		}
		else if (OperatingSystem.IsLinux())
		{
			long kb = ReadProcMemInfoKilobytes("CommitLimit");
			if (kb >= 0)
			{
				return kb * 1024L;
			}
		}
		else if (OperatingSystem.IsMacOS())
		{
			ulong outSize = sizeof(ulong);
			if (0 == sysctlbyname("hw.memsize", out ulong memSize, ref outSize, IntPtr.Zero, 0))
			{
				return (long)memSize;
			}
		}
		return -1;
	}

	/// <summary>
	/// Reads a value from /proc/meminfo.
	/// </summary>
	/// <param name="key">Field name, such as "CommitLimit"</param>
	/// <returns>The value in kB, or -1 if not found.</returns>
	[SupportedOSPlatform("linux")]
	static long ReadProcMemInfoKilobytes(string key)
	{
		string prefix = key + ":";
		foreach (string line in File.ReadLines("/proc/meminfo"))
		{
			if (line.StartsWith(prefix, StringComparison.Ordinal))
			{
				ReadOnlySpan<char> span = line.AsSpan(prefix.Length).Trim();
				// Strip trailing " kB"
				if (span.EndsWith(" kB", StringComparison.OrdinalIgnoreCase))
				{
					span = span[..^3];
				}
				if (Int64.TryParse(span, out long value))
				{
					return value;
				}
			}
		}
		return -1;
	}

	#endregion

	#region CPU Utilization

	[SupportedOSPlatform("windows")]
	[DllImport("pdh.dll", SetLastError = true, CharSet = CharSet.Auto)]
	static extern int PdhOpenQueryW([MarshalAs(UnmanagedType.LPWStr)] string? szDataSource, UIntPtr dwUserData, out IntPtr phQuery);

	[SupportedOSPlatform("windows")]
	[DllImport("pdh.dll", SetLastError = true, CharSet = CharSet.Unicode)]
	static extern uint PdhAddEnglishCounter(IntPtr hQuery, string szFullCounterPath, IntPtr dwUserData, out IntPtr phCounter);

	[SupportedOSPlatform("windows")]
	[DllImport("pdh.dll", SetLastError = true)]
	static extern uint PdhCollectQueryData(IntPtr phQuery);

	[SupportedOSPlatform("windows")]
	[SuppressMessage("Style", "IDE1006:Naming Styles", Justification = "Field names match the Win32 definition")]
	struct PdhFmtCounterValue
	{
		public uint CStatus;
		public double doubleValue;
	};

	[SupportedOSPlatform("windows")]
	[DllImport("pdh.dll", SetLastError = true)]
	static extern uint PdhGetFormattedCounterValue(IntPtr phCounter, uint dwFormat, IntPtr lpdwType, out PdhFmtCounterValue pValue);

	// host_cpu_load_info, from <mach/host_info.h>
	[SupportedOSPlatform("macos")]
	[StructLayout(LayoutKind.Sequential)]
	struct HostCpuLoadInfo
	{
		public uint UserTicks;
		public uint SystemTicks;
		public uint IdleTicks;
		public uint NiceTicks;
	}

	// kern_return_t host_statistics(host_t host_priv, host_flavor_t flavor, host_info_t host_info_out, mach_msg_type_number_t *host_info_outCnt); // from <mach/mach_host.h>
	[SupportedOSPlatform("macos")]
	[DllImport("libc")]
	static extern int host_statistics(IntPtr hostPriv, int flavor, out HostCpuLoadInfo hostInfoOut, ref uint hostInfoCount);

	static IntPtr s_cpuQuery;
	static IntPtr s_cpuUtilityCounter;
	static IntPtr s_cpuPerformanceCounter;
	static bool s_cpuInitialized = false;
	static IntPtr s_machHost;
	static ulong s_lastCpuBusyTicks;
	static ulong s_lastCpuIdleTicks;

	/// <summary>
	/// Gives the CPU utilization since the previous call. The first call only takes a baseline and returns false, and Mac counters update about once per second; <see cref="GetTotalCpuUtilizationAsync"/> waits for a value.
	/// </summary>
	/// <param name="utilization">Percentage of CPU utilization currently.</param>
	/// <returns>Whether or not it was successful in getting the CPU utilization.</returns>
	public static bool GetTotalCpuUtilization(out float utilization)
	{
		utilization = 0.0f;
		if (OperatingSystem.IsWindows())
		{
			const uint ERROR_SUCCESS = 0;
			if (!s_cpuInitialized)
			{
				// Handles are only stored once created, so a failed step is retried later without opening another query
				if (s_cpuQuery == IntPtr.Zero)
				{
					if (PdhOpenQueryW(null, UIntPtr.Zero, out IntPtr query) != ERROR_SUCCESS)
					{
						return false;
					}

					s_cpuQuery = query;
				}

				// The Processor object covers only one processor group, and its % Processor Time often has no value over short intervals
				if (s_cpuUtilityCounter == IntPtr.Zero)
				{
					if (PdhAddEnglishCounter(s_cpuQuery, "\\Processor Information(_Total)\\% Processor Utility", IntPtr.Zero, out IntPtr utilityCounter) != ERROR_SUCCESS)
					{
						return false;
					}

					s_cpuUtilityCounter = utilityCounter;
				}

				if (s_cpuPerformanceCounter == IntPtr.Zero)
				{
					if (PdhAddEnglishCounter(s_cpuQuery, "\\Processor Information(_Total)\\% Processor Performance", IntPtr.Zero, out IntPtr performanceCounter) != ERROR_SUCCESS)
					{
						return false;
					}

					s_cpuPerformanceCounter = performanceCounter;
				}

				if (PdhCollectQueryData(s_cpuQuery) != ERROR_SUCCESS)
				{
					return false;
				}

				// The counters are rates, so the first sample is only a baseline
				s_cpuInitialized = true;
				return false;
			}

			const uint PDH_FMT_DOUBLE = 0x00000200;
			// Both counters can exceed 100% while the processors run above their nominal clock speed
			const uint PDH_FMT_NOCAP100 = 0x00008000;

			if (PdhCollectQueryData(s_cpuQuery) != ERROR_SUCCESS)
			{
				return false;
			}

			if (PdhGetFormattedCounterValue(s_cpuUtilityCounter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, IntPtr.Zero, out PdhFmtCounterValue utilityValue) != ERROR_SUCCESS)
			{
				return false;
			}

			if (PdhGetFormattedCounterValue(s_cpuPerformanceCounter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, IntPtr.Zero, out PdhFmtCounterValue performanceValue) != ERROR_SUCCESS)
			{
				return false;
			}

			return TryCalculateWindowsCpuUtilization(utilityValue.doubleValue, performanceValue.doubleValue, out utilization);
		}
		else if (OperatingSystem.IsLinux() || OperatingSystem.IsMacOS())
		{
			// The tick counters are cumulative, so the first sample is only a baseline
			if (!s_cpuInitialized)
			{
				s_cpuInitialized = TrySampleCpuTicks(out _, out _);
				return false;
			}

			return TrySampleCpuTicks(out ulong busyTicks, out ulong idleTicks) && TryCalculateCpuUtilization(busyTicks, idleTicks, out utilization);
		}

		return false;
	}

	/// <summary>
	/// Gives the CPU utilization since the previous call, waiting for up to three more samples when <see cref="GetTotalCpuUtilization"/> has no value.
	/// </summary>
	/// <param name="cancellationToken">Cancellation token for the wait</param>
	/// <returns>Percentage of CPU utilization, or NaN if it could not be read.</returns>
	public static async Task<float> GetTotalCpuUtilizationAsync(CancellationToken cancellationToken = default)
	{
		if (GetTotalCpuUtilization(out float utilization))
		{
			return utilization;
		}

		// Mac counters update about once per second, Windows performance counters aren't meant to be sampled more than
		// once per second, and a Windows sample occasionally has no value
		const int MaxSamples = 3;
		int sampleIntervalMs = OperatingSystem.IsMacOS() ? 1100 : OperatingSystem.IsWindows() ? 1000 : 100;
		for (int sample = 0; sample < MaxSamples; sample++)
		{
			await Task.Delay(sampleIntervalMs, cancellationToken);
			if (GetTotalCpuUtilization(out utilization))
			{
				return utilization;
			}
		}

		return Single.NaN;
	}

	/// <summary>
	/// Reads the Linux or Mac cpu tick counters and gets the ticks since the previous sample.
	/// </summary>
	/// <param name="busyTicks">Busy ticks since the previous sample</param>
	/// <param name="idleTicks">Idle ticks since the previous sample</param>
	/// <returns>False if the counters could not be read.</returns>
	static bool TrySampleCpuTicks(out ulong busyTicks, out ulong idleTicks)
	{
		busyTicks = 0;
		idleTicks = 0;

		if (OperatingSystem.IsLinux())
		{
			if (TryReadLinuxCpuTicks(out ulong totalBusyTicks, out ulong totalIdleTicks))
			{
				busyTicks = GetClampedTickDelta(totalBusyTicks, s_lastCpuBusyTicks);
				idleTicks = GetClampedTickDelta(totalIdleTicks, s_lastCpuIdleTicks);
				s_lastCpuBusyTicks = totalBusyTicks;
				s_lastCpuIdleTicks = totalIdleTicks;
				return true;
			}
		}
		else if (OperatingSystem.IsMacOS())
		{
			// From <mach/host_info.h>
			const int HOST_CPU_LOAD_INFO = 3;
			uint hostCpuLoadInfoCount = 4;

			if (s_machHost == IntPtr.Zero)
			{
				s_machHost = mach_host_self();
			}

			if (host_statistics(s_machHost, HOST_CPU_LOAD_INFO, out HostCpuLoadInfo cpuLoad, ref hostCpuLoadInfoCount) == 0)
			{
				uint totalBusyTicks = unchecked(cpuLoad.UserTicks + cpuLoad.SystemTicks + cpuLoad.NiceTicks);
				busyTicks = GetWrappingTickDelta(totalBusyTicks, s_lastCpuBusyTicks);
				idleTicks = GetWrappingTickDelta(cpuLoad.IdleTicks, s_lastCpuIdleTicks);
				s_lastCpuBusyTicks = totalBusyTicks;
				s_lastCpuIdleTicks = cpuLoad.IdleTicks;
				return true;
			}
		}

		return false;
	}

	/// <summary>
	/// Gets the ticks since the previous /proc/stat sample, clamped to zero because iowait can decrease.
	/// </summary>
	/// <param name="ticks">Current counter value</param>
	/// <param name="previousTicks">Previous counter value</param>
	/// <returns>The elapsed ticks, or zero if the counter decreased.</returns>
	internal static ulong GetClampedTickDelta(ulong ticks, ulong previousTicks) => ticks > previousTicks ? ticks - previousTicks : 0;

	/// <summary>
	/// Gets the ticks since the previous host_cpu_load_info sample, whose 32-bit counters wrap.
	/// </summary>
	/// <param name="ticks">Current counter value</param>
	/// <param name="previousTicks">Previous counter value</param>
	/// <returns>The elapsed ticks.</returns>
	internal static uint GetWrappingTickDelta(uint ticks, ulong previousTicks) => unchecked(ticks - (uint)previousTicks);

	/// <summary>
	/// Converts busy and idle ticks into a utilization percentage.
	/// </summary>
	/// <param name="busyTicks">Busy ticks over the interval</param>
	/// <param name="idleTicks">Idle ticks over the interval</param>
	/// <param name="utilization">Busy percentage, from 0 to 100</param>
	/// <returns>False if no ticks elapsed.</returns>
	internal static bool TryCalculateCpuUtilization(ulong busyTicks, ulong idleTicks, out float utilization)
	{
		ulong totalTicks = busyTicks + idleTicks;
		if (totalTicks == 0)
		{
			utilization = 0.0f;
			return false;
		}

		utilization = (float)(busyTicks * 100.0 / totalTicks);
		return true;
	}

	/// <summary>
	/// Converts the Windows % Processor Utility and % Processor Performance counters into a utilization percentage.
	/// </summary>
	/// <param name="processorUtility">Uncapped % Processor Utility over the interval</param>
	/// <param name="processorPerformance">Uncapped % Processor Performance over the interval</param>
	/// <param name="utilization">Busy percentage, from 0 to 100</param>
	/// <returns>False if the performance counter has no value.</returns>
	/// <remarks>
	/// Utility is busy time weighted by clock speed relative to nominal, and Performance is the clock speed while
	/// busy, so their ratio is the share of time the processors were busy.
	/// </remarks>
	internal static bool TryCalculateWindowsCpuUtilization(
		double processorUtility,
		double processorPerformance,
		out float utilization)
	{
		if (processorPerformance <= 0.0)
		{
			utilization = 0.0f;
			return false;
		}

		utilization = (float)Math.Clamp(processorUtility * 100.0 / processorPerformance, 0.0, 100.0);
		return true;
	}

	/// <summary>
	/// Reads the busy and idle ticks of all cpus since boot from /proc/stat.
	/// </summary>
	/// <param name="busyTicks">User, nice, system, irq, softirq and steal ticks</param>
	/// <param name="idleTicks">Idle and iowait ticks</param>
	/// <returns>False if /proc/stat could not be read.</returns>
	[SupportedOSPlatform("linux")]
	internal static bool TryReadLinuxCpuTicks(out ulong busyTicks, out ulong idleTicks)
	{
		const int IdleField = 4;
		const int IowaitField = 5;
		const int StealField = 8;

		busyTicks = 0;
		idleTicks = 0;

		FileReference statFile = new("/proc/stat");
		if (!FileReference.Exists(statFile))
		{
			return false;
		}

		string? line;
		using (StreamReader reader = new(FileReference.Open(statFile, FileMode.Open, FileAccess.Read, FileShare.ReadWrite)))
		{
			line = reader.ReadLine();
		}

		if (line == null || !line.StartsWith("cpu ", StringComparison.Ordinal))
		{
			return false;
		}

		string[] fields = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
		for (int field = 1; field < fields.Length && field <= StealField; field++)
		{
			if (!UInt64.TryParse(fields[field], out ulong ticks))
			{
				return false;
			}

			if (field == IdleField || field == IowaitField)
			{
				idleTicks += ticks;
			}
			else
			{
				busyTicks += ticks;
			}
		}
		return true;
	}

	#endregion
}
