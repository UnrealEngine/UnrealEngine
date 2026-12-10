// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests;

[TestClass]
public class SystemUtilsTests
{
	#region GetLogicalProcessorCount

	[TestMethod]
	public void GetLogicalProcessorCount_ReturnsPositiveValue()
	{
		int count = SystemUtils.GetLogicalProcessorCount();
		Assert.IsGreaterThan(0, count, $"Expected logical processor count > 0, got {count}");
	}

	[TestMethod]
	public void GetLogicalProcessorCount_AtLeastEnvironmentProcessorCount()
	{
		// SystemUtils handles >64-core machines via group enumeration; it should never return
		// fewer cores than the clamped Environment.ProcessorCount value.
		int count = SystemUtils.GetLogicalProcessorCount();
		Assert.IsGreaterThanOrEqualTo(Environment.ProcessorCount, count, $"Expected >= Environment.ProcessorCount ({Environment.ProcessorCount}), got {count}");
	}

	[TestMethod]
	public void GetLogicalProcessorCount_MatchesOnlineCpusOnLinux()
	{
		if (!OperatingSystem.IsLinux())
		{
			return;
		}

		int onlineCount = SystemUtils.ParseLinuxCpuList(FileReference.ReadAllText(new FileReference("/sys/devices/system/cpu/online"))).Count();
		int count = SystemUtils.GetLogicalProcessorCount();
		Assert.AreEqual(onlineCount, count, $"Expected the {onlineCount} cpus listed in /sys/devices/system/cpu/online, got {count}");
	}

	#endregion

	#region ParseLinuxCpuList

	[TestMethod]
	public void ParseLinuxCpuList_ExpandsSingleCpusAndRanges()
	{
		Assert.IsTrue(SystemUtils.ParseLinuxCpuList("0\n").SequenceEqual([0]));
		Assert.IsTrue(SystemUtils.ParseLinuxCpuList("0-3,8-11\n").SequenceEqual([0, 1, 2, 3, 8, 9, 10, 11]));
		Assert.IsTrue(SystemUtils.ParseLinuxCpuList("0,2,4-5").SequenceEqual([0, 2, 4, 5]));
	}

	[TestMethod]
	public void ParseLinuxCpuList_EmptyListHasNoCpus()
	{
		Assert.IsFalse(SystemUtils.ParseLinuxCpuList("\n").Any());
	}

	#endregion

	#region GetPhysicalProcessorCount

	[TestMethod]
	public void GetPhysicalProcessorCount_ReturnsValidSentinelOrPositiveValue()
	{
		int count = SystemUtils.GetPhysicalProcessorCount();
		Assert.IsGreaterThan(0, count, $"Expected positive count, got {count}");
	}

	[TestMethod]
	public void GetPhysicalProcessorCount_DoesNotExceedLogicalCount()
	{
		int physical = SystemUtils.GetPhysicalProcessorCount();
		int logical = SystemUtils.GetLogicalProcessorCount();
		Assert.IsLessThanOrEqualTo(logical, physical, $"Physical core count ({physical}) must not exceed logical core count ({logical})");
	}

	#endregion

	#region IsAsymmetricalProcessor

	[TestMethod]
	public void IsAsymmetricalProcessor_FalseWhenPhysicalEqualsLogical()
	{
		int physical = SystemUtils.GetPhysicalProcessorCount();
		int logical = SystemUtils.GetLogicalProcessorCount();
		if (physical == logical)
		{
			Assert.IsFalse(SystemUtils.IsAsymmetricalProcessor(), $"Expected false when physical ({physical}) == logical ({logical})");
		}
	}

	[TestMethod]
	public void IsAsymmetricalProcessor_FalseWhenPhysicalIsHalfLogical()
	{
		int physical = SystemUtils.GetPhysicalProcessorCount();
		int logical = SystemUtils.GetLogicalProcessorCount();
		if (logical == physical * 2)
		{
			Assert.IsFalse(SystemUtils.IsAsymmetricalProcessor(), $"Expected false for symmetric HT setup: physical={physical}, logical={logical}");
		}
	}

	#endregion

	#region GetTotalSystemMemoryBytes

	[TestMethod]
	public void GetTotalSystemMemoryBytes_ReturnsPositiveValue()
	{
		long bytes = SystemUtils.GetTotalSystemMemoryBytes();
		Assert.IsGreaterThan(0, bytes, $"Expected total system memory > 0, got {bytes}");
	}

	#endregion

	#region GetAvailableMemoryBytes

	[TestMethod]
	public void GetAvailableMemoryBytes_ReturnsValidValue()
	{
		GC.Collect();
		long bytes = SystemUtils.GetAvailableMemoryBytes();
		Assert.IsGreaterThan(0, bytes, $"Expected available memory > 0 after GC.Collect(), got {bytes}");
	}

	[TestMethod]
	public void GetAvailableMemoryBytes_NotGreaterThanTotal()
	{
		GC.Collect();
		long available = SystemUtils.GetAvailableMemoryBytes();
		long total = SystemUtils.GetTotalSystemMemoryBytes();
		Assert.IsLessThanOrEqualTo(total, available, $"Available ({available}) must not exceed total ({total})");
	}

	#endregion

	#region GetFreeMemoryBytes

	[TestMethod]
	public void GetFreeMemoryBytes_ReturnsValidValue()
	{
		GC.Collect();
		long bytes = SystemUtils.GetFreeMemoryBytes();
		Assert.IsGreaterThanOrEqualTo(0, bytes, $"Expected free memory >= 0 after GC.Collect(), got {bytes}");
	}

	[TestMethod]
	public void GetFreeMemoryBytes_NotGreaterThanTotal()
	{
		GC.Collect();
		long free = SystemUtils.GetFreeMemoryBytes();
		long total = SystemUtils.GetTotalSystemMemoryBytes();
		Assert.IsLessThanOrEqualTo(total, free, $"Free ({free}) must not exceed total ({total})");
	}

	#endregion

	#region GetCurrentCommittedMemoryBytes

	[TestMethod]
	public void GetCurrentCommittedMemoryBytes_ReturnsPositiveValue()
	{
		long bytes = SystemUtils.GetCurrentCommittedMemoryBytes();
		Assert.IsGreaterThan(0, bytes, $"Expected current committed memory > 0, got {bytes}");
	}

	[TestMethod]
	public void GetCurrentCommittedMemoryBytes_NotGreaterThanMax()
	{
		// Linux can allow Committed_AS to exceed CommitLimit depending on its overcommit configuration.
		if (OperatingSystem.IsLinux())
		{
			return;
		}

		long current = SystemUtils.GetCurrentCommittedMemoryBytes();
		long max = SystemUtils.GetMaxCommittedMemoryBytes();
		if (current >= 0 && max >= 0)
		{
			Assert.IsLessThanOrEqualTo(max, current, $"Current committed ({current}) must not exceed max committed ({max})");
		}
	}

	#endregion

	#region GetMaxCommittedMemoryBytes

	[TestMethod]
	public void GetMaxCommittedMemoryBytes_ReturnsPositiveValue()
	{
		long bytes = SystemUtils.GetMaxCommittedMemoryBytes();
		Assert.IsGreaterThan(0, bytes, $"Expected max committed memory > 0, got {bytes}");
	}

	[TestMethod]
	public void GetMaxCommittedMemoryBytes_AtLeastTotalSystemMemory()
	{
		if (!OperatingSystem.IsWindows())
		{
			return; // On Linux, CommitLimit depends on overcommit_ratio and swap, may be < physical RAM
		}

		long max = SystemUtils.GetMaxCommittedMemoryBytes();
		long total = SystemUtils.GetTotalSystemMemoryBytes();
		if (max >= 0 && total > 0)
		{
			// Commit limit should be at least as large as physical RAM (it includes the page file)
			Assert.IsGreaterThanOrEqualTo(total, max, $"Max committed ({max}) should be >= total physical memory ({total})");
		}
	}

	#endregion

	#region GetTotalCpuUtilization

	[TestMethod]
	public async Task GetTotalCpuUtilizationAsync_ReturnsValidValueAsync()
	{
		if (OperatingSystem.IsWindows() || OperatingSystem.IsLinux() || OperatingSystem.IsMacOS())
		{
			float utilization = await SystemUtils.GetTotalCpuUtilizationAsync();
			Assert.IsFalse(Single.IsNaN(utilization), "Expected GetTotalCpuUtilizationAsync to return a value");
			Assert.IsGreaterThanOrEqualTo(0.0f, utilization, $"Expected utilization in [0, 100], got {utilization}");
			Assert.IsLessThanOrEqualTo(100.0f, utilization, $"Expected utilization in [0, 100], got {utilization}");
		}
	}

	[TestMethod]
	public void GetClampedTickDelta_ReturnsZeroWhenCounterDecreases()
	{
		Assert.AreEqual(10UL, SystemUtils.GetClampedTickDelta(30, 20));
		Assert.AreEqual(0UL, SystemUtils.GetClampedTickDelta(20, 30));
	}

	[TestMethod]
	public void GetWrappingTickDelta_HandlesCounterWrap()
	{
		Assert.AreEqual(10u, SystemUtils.GetWrappingTickDelta(30, 20));
		Assert.AreEqual(0x20u, SystemUtils.GetWrappingTickDelta(0x10, 0xFFFFFFF0));
	}

	[TestMethod]
	public void TryCalculateCpuUtilization_ReturnsBusyShareOfTicks()
	{
		Assert.IsTrue(SystemUtils.TryCalculateCpuUtilization(25, 75, out float utilization));
		Assert.AreEqual(25.0f, utilization);

		Assert.IsTrue(SystemUtils.TryCalculateCpuUtilization(40, 0, out utilization));
		Assert.AreEqual(100.0f, utilization);

		Assert.IsTrue(SystemUtils.TryCalculateCpuUtilization(0, 40, out utilization));
		Assert.AreEqual(0.0f, utilization);
	}

	[TestMethod]
	public void TryCalculateCpuUtilization_FailsWithoutTicks()
	{
		Assert.IsFalse(SystemUtils.TryCalculateCpuUtilization(0, 0, out _));
	}

	[TestMethod]
	public void TryCalculateWindowsCpuUtilization_ReturnsBusyShareOfTime()
	{
		// Half the processors busy at 150% of their nominal clock speed
		Assert.IsTrue(SystemUtils.TryCalculateWindowsCpuUtilization(75.0, 150.0, out float utilization));
		Assert.AreEqual(50.0f, utilization);

		// Utility equals Performance when every processor is busy
		Assert.IsTrue(SystemUtils.TryCalculateWindowsCpuUtilization(120.0, 120.0, out utilization));
		Assert.AreEqual(100.0f, utilization);

		Assert.IsTrue(SystemUtils.TryCalculateWindowsCpuUtilization(0.0, 140.0, out utilization));
		Assert.AreEqual(0.0f, utilization);
	}

	[TestMethod]
	public void TryCalculateWindowsCpuUtilization_ClampsToOneHundred()
	{
		Assert.IsTrue(SystemUtils.TryCalculateWindowsCpuUtilization(120.5, 120.0, out float utilization));
		Assert.AreEqual(100.0f, utilization);
	}

	[TestMethod]
	public void TryCalculateWindowsCpuUtilization_FailsWithoutPerformance()
	{
		Assert.IsFalse(SystemUtils.TryCalculateWindowsCpuUtilization(10.0, 0.0, out _));
	}

	[TestMethod]
	public void TryReadLinuxCpuTicks_ReadsProcStat()
	{
		if (!OperatingSystem.IsLinux())
		{
			return;
		}

		Assert.IsTrue(SystemUtils.TryReadLinuxCpuTicks(out ulong busyTicks, out ulong idleTicks), "Expected the aggregate cpu line of /proc/stat to parse");
		Assert.IsGreaterThan(0UL, busyTicks, $"Expected busy ticks > 0, got {busyTicks}");
		Assert.IsGreaterThan(0UL, idleTicks, $"Expected idle ticks > 0, got {idleTicks}");
	}

	#endregion
}
