// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Microsoft.Win32.SafeHandles;

namespace EpicGames.Core.Tests;

[TestClass]
[SupportedOSPlatform("windows")]
public class ManagedProcessGroupTests
{
	static readonly TimeSpan s_exitTimeout = TimeSpan.FromSeconds(30);

	[DllImport("kernel32.dll", SetLastError = true)]
	[return: MarshalAs(UnmanagedType.Bool)]
	static extern bool IsProcessInJob(SafeHandle processHandle, SafeHandle jobHandle, [MarshalAs(UnmanagedType.Bool)] out bool result);

	[ClassInitialize]
	public static void ClassInit(TestContext _)
	{
		if (!OperatingSystem.IsWindows())
		{
			Assert.Inconclusive("ManagedProcessGroup tests only run on Windows");
		}
	}

	static Process StartIdleProcess()
	{
		return Process.Start(new ProcessStartInfo("ping.exe", "-n 120 127.0.0.1") { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true })!;
	}

	[TestMethod]
	public void JobHandleRefersToGroupJob()
	{
		using Process process = Process.Start(new ProcessStartInfo("cmd.exe") { UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true })!;

		SafeFileHandle? jobHandle;
		using (ManagedProcessGroup group = new())
		{
			jobHandle = group.JobHandle;
			Assert.IsNotNull(jobHandle);
			Assert.IsFalse(jobHandle.IsInvalid);

			group.AddProcess(process);
			Assert.IsTrue(IsProcessInJob(process.SafeHandle, jobHandle, out bool inJob));
			Assert.IsTrue(inJob);

			group.Dispose();
			Assert.IsNull(group.JobHandle);
		}

		Assert.IsTrue(jobHandle.IsClosed);
		Assert.IsTrue(process.WaitForExit(s_exitTimeout), "Process should be killed when the job handle is closed");
	}

	[TestMethod]
	public void DisposeKillsAddedProcess()
	{
		using Process process = StartIdleProcess();
		using (ManagedProcessGroup group = new())
		{
			group.AddProcess(process);
		}
		Assert.IsTrue(process.WaitForExit(s_exitTimeout));
	}

	[TestMethod]
	public void DisposeKillsManagedProcess()
	{
		using ManagedProcessGroup group = new();
		using ManagedProcess process = new(group, "ping.exe", "-n 120 127.0.0.1", null, null, ProcessPriorityClass.Normal);
		using Process observer = Process.GetProcessById(process.Id);
		group.Dispose();
		Assert.IsTrue(observer.WaitForExit(s_exitTimeout));
	}

	[TestMethod]
	public void DisposeWithoutKillOnJobCloseLeavesProcessRunning()
	{
		using Process process = StartIdleProcess();
		try
		{
			using (ManagedProcessGroup group = new(killOnJobClose: false))
			{
				group.AddProcess(process);
			}
			Assert.IsFalse(process.HasExited);
		}
		finally
		{
			process.Kill();
		}
	}

	[TestMethod]
	public void AddProcessAfterDisposeThrows()
	{
		using Process process = StartIdleProcess();
		try
		{
			ManagedProcessGroup group = new();
			group.Dispose();
			Assert.ThrowsExactly<ObjectDisposedException>(() => group.AddProcess(process));
		}
		finally
		{
			process.Kill();
		}
	}
}
