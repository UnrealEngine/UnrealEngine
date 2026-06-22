// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Threading;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Microsoft.Win32.SafeHandles;

namespace EpicGames.Core.Tests;

[TestClass]
[SupportedOSPlatform("windows")]
public class ManagedProcessTests
{
#pragma warning disable IDE1006 // Naming Styles - interop constants and struct fields mirror the Win32 layout
	const uint JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE = 0x00002000;
	const uint JOB_OBJECT_LIMIT_BREAKAWAY_OK = 0x00000800;
	const int JobObjectExtendedLimitInformation = 9;

	// Spawns a two-level descendant tree: the launched cmd runs an inner cmd which runs ping, so the launched
	// process has both a child (cmd) and grandchild (ping). Long enough to outlive the test; killed well before.
	const string TreeCommandLine = "/c cmd /c ping -n 30 127.0.0.1";

	[StructLayout(LayoutKind.Sequential)]
	struct JOBOBJECT_BASIC_LIMIT_INFORMATION
	{
		public long PerProcessUserTimeLimit;
		public long PerJobUserTimeLimit;
		public uint LimitFlags;
		public UIntPtr MinimumWorkingSetSize;
		public UIntPtr MaximumWorkingSetSize;
		public uint ActiveProcessLimit;
		public long Affinity;
		public uint PriorityClass;
		public uint SchedulingClass;
	}

	[StructLayout(LayoutKind.Sequential)]
	struct IO_COUNTERS
	{
		public ulong ReadOperationCount;
		public ulong WriteOperationCount;
		public ulong OtherOperationCount;
		public ulong ReadTransferCount;
		public ulong WriteTransferCount;
		public ulong OtherTransferCount;
	}

	[StructLayout(LayoutKind.Sequential)]
	struct JOBOBJECT_EXTENDED_LIMIT_INFORMATION
	{
		public JOBOBJECT_BASIC_LIMIT_INFORMATION BasicLimitInformation;
		public IO_COUNTERS IoInfo;
		public UIntPtr ProcessMemoryLimit;
		public UIntPtr JobMemoryLimit;
		public UIntPtr PeakProcessMemoryUsed;
		public UIntPtr PeakJobMemoryUsed;
	}

	[DllImport("kernel32.dll", SetLastError = true)]
	[return: MarshalAs(UnmanagedType.Bool)]
	static extern bool QueryInformationJobObject(SafeFileHandle hJob, int jobObjectInformationClass, out JOBOBJECT_EXTENDED_LIMIT_INFORMATION lpJobObjectInformation, int cbJobObjectInformationLength, out int lpReturnLength);
#pragma warning restore IDE1006 // Naming Styles

	[TestMethod]
	[TestCategory("Windows")]
	public void ForceTreeKillGroup_SetsKillOnCloseAndClearsBreakaway()
	{
		if (!OperatingSystem.IsWindows())
		{
			return;
		}

		using ManagedProcessGroup processGroup = new(bForceTreeKill: true);
		uint flags = GetJobLimitFlags(processGroup);
		Assert.AreNotEqual(0u, flags & JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE);
		Assert.AreEqual(0u, flags & JOB_OBJECT_LIMIT_BREAKAWAY_OK);
	}

	[TestMethod]
	[TestCategory("Windows")]
	public void DefaultGroup_SetsBreakaway()
	{
		if (!OperatingSystem.IsWindows())
		{
			return;
		}

		using ManagedProcessGroup processGroup = new();
		uint flags = GetJobLimitFlags(processGroup);
		Assert.AreNotEqual(0u, flags & JOB_OBJECT_LIMIT_BREAKAWAY_OK);
	}

	[TestMethod]
	[TestCategory("Windows")]
	public void ForceTreeKillGroup_Dispose_KillsEntireTree()
	{
		if (!OperatingSystem.IsWindows())
		{
			return;
		}

		ManagedProcessGroup processGroup = new(bForceTreeKill: true);
		ManagedProcess process = new(processGroup, "cmd.exe", TreeCommandLine, null, null, ProcessPriorityClass.Normal);
		try
		{
			IReadOnlyList<int> descendants = WaitForDescendants(process.Id, 2);
			Assert.IsTrue(descendants.Count >= 2);

			// Disposing an opt-in group authoritatively terminates the whole job, taking down root and descendants.
			processGroup.Dispose();

			AssertProcessExits(process.Id);
			AssertProcessesExit(descendants);
		}
		finally
		{
			process.Dispose();
			processGroup.Dispose();
		}
	}

	[TestMethod]
	[TestCategory("Windows")]
	public void ForceTreeKillGroup_KillWithDescendants_KillsEntireTree()
	{
		if (!OperatingSystem.IsWindows())
		{
			return;
		}

		using ManagedProcessGroup processGroup = new(bForceTreeKill: true);
		using ManagedProcess process = new(processGroup, "cmd.exe", TreeCommandLine, null, null, ProcessPriorityClass.Normal);

		IReadOnlyList<int> descendants = WaitForDescendants(process.Id, 2);
		Assert.IsTrue(descendants.Count >= 2);

		process.Kill(killDescendants: true);

		AssertProcessExits(process.Id);
		AssertProcessesExit(descendants);
	}

	[TestMethod]
	[TestCategory("Windows")]
	public void KillWithoutDescendants_KillsRootOnly()
	{
		if (!OperatingSystem.IsWindows())
		{
			return;
		}

		using ManagedProcessGroup processGroup = new(bForceTreeKill: true);
		using ManagedProcess process = new(processGroup, "cmd.exe", TreeCommandLine, null, null, ProcessPriorityClass.Normal);

		IReadOnlyList<int> descendants = WaitForDescendants(process.Id, 2);
		Assert.IsTrue(descendants.Count >= 2);

		process.Kill(killDescendants: false);

		// Only the root is terminated; descendants survive until the group itself is torn down (on Dispose).
		AssertProcessExits(process.Id);
		Assert.IsTrue(AnyProcessRunning(descendants));
	}

	[TestMethod]
	[TestCategory("Windows")]
	public void DefaultGroup_Dispose_StillKillsTreeViaKillOnClose()
	{
		if (!OperatingSystem.IsWindows())
		{
			return;
		}

		ManagedProcessGroup processGroup = new();
		ManagedProcess process = new(processGroup, "cmd.exe", TreeCommandLine, null, null, ProcessPriorityClass.Normal);
		try
		{
			IReadOnlyList<int> descendants = WaitForDescendants(process.Id, 2);
			Assert.IsTrue(descendants.Count >= 2);

			// Pre-existing behavior the opt-in must not regress: ManagedProcess.Dispose terminates the root, and
			// disposing the default group closes the job handle so KILL_ON_JOB_CLOSE takes down the rest.
			process.Dispose();
			processGroup.Dispose();

			AssertProcessesExit(descendants);
		}
		finally
		{
			process.Dispose();
			processGroup.Dispose();
		}
	}

	[TestMethod]
	[TestCategory("Windows")]
	public void TerminateDescendantProcesses_KillsDescendantsButNotRootOrUnrelated()
	{
		if (!OperatingSystem.IsWindows())
		{
			return;
		}

		// Root stays alive independently of its descendants: it runs an inner cmd/ping subtree, then its own ping.
		using ManagedProcessGroup rootGroup = new(bForceTreeKill: true);
		using ManagedProcess rootProcess = new(rootGroup, "cmd.exe", "/c cmd /c ping -n 30 127.0.0.1 & ping -n 30 127.0.0.1", null, null, ProcessPriorityClass.Normal);

		using ManagedProcessGroup unrelatedGroup = new(bForceTreeKill: true);
		using ManagedProcess unrelatedProcess = new(unrelatedGroup, "cmd.exe", "/c ping -n 30 127.0.0.1", null, null, ProcessPriorityClass.Normal);

		IReadOnlyList<int> descendants = WaitForDescendants(rootProcess.Id, 2);
		Assert.IsTrue(descendants.Count >= 2);

		ProcessUtils.TerminateDescendantProcesses(rootProcess.Id, NullLogger.Instance);

		AssertProcessesExit(descendants);
		Assert.IsTrue(IsProcessRunning(rootProcess.Id));
		Assert.IsTrue(IsProcessRunning(unrelatedProcess.Id));
	}

	static uint GetJobLimitFlags(ManagedProcessGroup processGroup)
	{
		SafeFileHandle jobHandle = processGroup.JobHandle!;
		bool ok = QueryInformationJobObject(jobHandle, JobObjectExtendedLimitInformation, out JOBOBJECT_EXTENDED_LIMIT_INFORMATION info, Marshal.SizeOf<JOBOBJECT_EXTENDED_LIMIT_INFORMATION>(), out _);
		Assert.IsTrue(ok);
		return info.BasicLimitInformation.LimitFlags;
	}

	static IReadOnlyList<int> WaitForDescendants(int rootProcessId, int minCount)
	{
		Stopwatch timer = Stopwatch.StartNew();
		IReadOnlyList<int> descendants = ProcessUtils.GetDescendantProcessIds(rootProcessId);
		while (descendants.Count < minCount && timer.Elapsed < TimeSpan.FromSeconds(15.0))
		{
			Thread.Sleep(100);
			descendants = ProcessUtils.GetDescendantProcessIds(rootProcessId);
		}
		return descendants;
	}

	static bool IsProcessRunning(int processId)
	{
		try
		{
			using Process process = Process.GetProcessById(processId);
			return !process.HasExited;
		}
		catch (ArgumentException)
		{
			return false;
		}
	}

	static bool AnyProcessRunning(IReadOnlyList<int> processIds)
	{
		foreach (int processId in processIds)
		{
			if (IsProcessRunning(processId))
			{
				return true;
			}
		}
		return false;
	}

	static void AssertProcessExits(int processId)
	{
		Stopwatch timer = Stopwatch.StartNew();
		while (IsProcessRunning(processId) && timer.Elapsed < TimeSpan.FromSeconds(15.0))
		{
			Thread.Sleep(100);
		}
		Assert.IsFalse(IsProcessRunning(processId));
	}

	static void AssertProcessesExit(IReadOnlyList<int> processIds)
	{
		Stopwatch timer = Stopwatch.StartNew();
		while (AnyProcessRunning(processIds) && timer.Elapsed < TimeSpan.FromSeconds(15.0))
		{
			Thread.Sleep(100);
		}
		foreach (int processId in processIds)
		{
			Assert.IsFalse(IsProcessRunning(processId));
		}
	}
}
