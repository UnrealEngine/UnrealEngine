// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.Linq;
using System.Management;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Text.RegularExpressions;
using EpicGames.Core;

namespace UE;

[SupportedOSPlatform("windows")]
internal static partial class CrashReportClientProcesses
{
	private const uint WmSysCommand = 0x0112;
	private const int ScClose = 0xF060;
	private const uint WmKeyDown = 0x0100;
	private const uint WmKeyUp = 0x0101;
	private const int VkReturn = 0x0D;
	private const string CrashReportClientQuery = "SELECT ProcessId, ExecutablePath, CommandLine, CreationDate "
		+ "FROM Win32_Process WHERE Name LIKE 'CrashReportClient%'";

	internal sealed record ProcessInfo(int ProcessId, string ExecutablePath, string CommandLine, DateTime StartTimeUtc)
	{
		public int? MonitoredProcessId
		{
			get
			{
				Match match = MonitorArgumentRegex().Match(CommandLine);
				return match.Success ? Int32.Parse(match.Groups[1].Value, CultureInfo.InvariantCulture) : null;
			}
		}

		// A monitor relaunches itself with this argument, then the first instance exits.
		public bool IsRespawnedMonitor
			=> MonitoredProcessId != null
				&& CommandLine.Contains("-RespawnedInstance", StringComparison.OrdinalIgnoreCase);
	}

	public static IReadOnlyList<ProcessInfo> GetCrashReportClients()
	{
		List<ProcessInfo> processes = [];
		using ManagementObjectSearcher searcher = new(CrashReportClientQuery);
		using ManagementObjectCollection results = searcher.Get();
		foreach (ManagementBaseObject process in results)
		{
			using (process)
			{
				int processId = Convert.ToInt32(process["ProcessId"], CultureInfo.InvariantCulture);
				string executablePath = process["ExecutablePath"] as string ?? String.Empty;
				string commandLine = process["CommandLine"] as string ?? String.Empty;
				DateTime startTimeUtc = process["CreationDate"] is string creationDate
					? ManagementDateTimeConverter.ToDateTime(creationDate).ToUniversalTime()
					: DateTime.MinValue;
				processes.Add(new ProcessInfo(processId, executablePath, commandLine, startTimeUtc));
			}
		}
		return processes;
	}

	public static IReadOnlyList<int> GetMonitorProcessIds(int monitoredProcessId)
		=> GetCrashReportClients()
			.Where(process => process.IsRespawnedMonitor && process.MonitoredProcessId == monitoredProcessId)
			.Select(process => process.ProcessId)
			.ToList();

	public static IReadOnlyList<int> GetProcessIdsMonitoring(IReadOnlySet<int> monitoredProcessIds)
		=> GetCrashReportClients()
			.Where(process => process.MonitoredProcessId is int id && monitoredProcessIds.Contains(id))
			.Select(process => process.ProcessId)
			.ToList();

	public static IReadOnlyList<int> GetProcessIdsUnder(DirectoryReference folder)
		=> GetProcessIdsUnder(folder, DateTime.MinValue);

	public static IReadOnlyList<int> GetProcessIdsUnder(DirectoryReference folder, DateTime startedAfterUtc)
		=> GetCrashReportClients()
			.Where(process => process.StartTimeUtc >= startedAfterUtc
				&& process.ExecutablePath.Length > 0
				&& new FileReference(process.ExecutablePath).IsUnderDirectory(folder))
			.Select(process => process.ProcessId)
			.ToList();

	public static int CountWindows(DateTime startedAfterUtc)
	{
		int windowCount = 0;
		foreach (ProcessInfo info in GetCrashReportClients().Where(process => process.StartTimeUtc >= startedAfterUtc))
		{
			using Process? process = TryOpen(info.ProcessId);
			if (process != null && HasWindow(process))
			{
				windowCount++;
			}
		}
		return windowCount;
	}

	public static Process? TryOpen(int processId)
	{
		Process process;
		try
		{
			process = Process.GetProcessById(processId);
		}
		catch (ArgumentException)
		{
			return null;
		}

		bool running;
		try
		{
			// Holding the handle keeps the exit code readable after exit.
			_ = process.SafeHandle;
			running = !process.HasExited;
		}
		catch (Exception exception) when (exception is Win32Exception or InvalidOperationException)
		{
			running = false;
		}

		if (!running)
		{
			process.Dispose();
			return null;
		}
		return process;
	}

	public static bool TryGetExitCode(Process process, out int exitCode)
	{
		exitCode = 0;
		try
		{
			if (!process.HasExited)
			{
				return false;
			}
			exitCode = process.ExitCode;
			return true;
		}
		catch (Exception exception) when (exception is Win32Exception or InvalidOperationException)
		{
			return false;
		}
	}

	public static bool HasWindow(Process process)
	{
		try
		{
			process.Refresh();
			return !process.HasExited && process.MainWindowHandle != IntPtr.Zero;
		}
		catch (InvalidOperationException)
		{
			return false;
		}
	}

	public static string GetWindowTitle(Process process)
	{
		try
		{
			process.Refresh();
			return process.HasExited ? String.Empty : process.MainWindowTitle;
		}
		catch (InvalidOperationException)
		{
			return String.Empty;
		}
	}

	public static bool CloseWindow(Process process)
	{
		try
		{
			process.Refresh();
			return !process.HasExited && process.CloseMainWindow();
		}
		catch (InvalidOperationException)
		{
			return false;
		}
	}

	public static bool SystemCloseWindow(Process process)
	{
		try
		{
			process.Refresh();
			IntPtr window = process.MainWindowHandle;
			return !process.HasExited
				&& window != IntPtr.Zero
				&& PostMessage(window, WmSysCommand, new IntPtr(ScClose), IntPtr.Zero);
		}
		catch (InvalidOperationException)
		{
			return false;
		}
	}

	// The crash window submits the report on an Enter key that no widget handles, as its "Send and Close" button does.
	// Windows UI Automation can't reach Slate buttons, so this is how a test sends a report from the window.
	public static bool PressEnter(Process process)
	{
		try
		{
			process.Refresh();
			IntPtr window = process.MainWindowHandle;
			return !process.HasExited
				&& window != IntPtr.Zero
				&& PostMessage(window, WmKeyDown, new IntPtr(VkReturn), IntPtr.Zero)
				&& PostMessage(window, WmKeyUp, new IntPtr(VkReturn), IntPtr.Zero);
		}
		catch (InvalidOperationException)
		{
			return false;
		}
	}

	public static void Kill(Process process)
	{
		try
		{
			if (!process.HasExited)
			{
				process.Kill();
			}
		}
		catch (Exception exception) when (exception is Win32Exception or InvalidOperationException)
		{
			// Already exited or exiting.
		}
	}

	public static void Kill(int processId)
	{
		using Process? process = TryOpen(processId);
		if (process != null)
		{
			Kill(process);
		}
	}

	[GeneratedRegex(@"-MONITOR=(\d+)", RegexOptions.IgnoreCase)]
	private static partial Regex MonitorArgumentRegex();

	[DllImport("user32.dll", SetLastError = true)]
	[return: MarshalAs(UnmanagedType.Bool)]
	private static extern bool PostMessage(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
}
