// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Runtime.Versioning;
using System.Threading;
using Meziantou.Framework.Unix.ControlGroups;
using Meziantou.Framework.Win32;
using Microsoft.Win32.SafeHandles;

namespace EpicGames.Core
{
	/// <summary>
	/// Groups processes for lifetime and resource accounting.
	/// </summary>
	public sealed class ManagedProcessGroup : IDisposable
	{
		/// <summary>
		/// The control group of this process, if child groups can be created in it.
		/// </summary>
		[SupportedOSPlatform("linux")]
		static readonly Lazy<CGroup2?> s_currentControlGroup = new(GetCurrentControlGroup);

		/// <summary>
		/// Used to give each control group a unique name.
		/// </summary>
		static int s_controlGroupCounter;

		/// <summary>
		/// Whether Dispose kills the processes in the group.
		/// </summary>
		readonly bool _killOnJobClose;

		/// <summary>
		/// The native job object.
		/// </summary>
		[SupportedOSPlatform("windows6.2.9200")]
		JobObject? _jobObject = SupportsJobObjects ? new() : null;

		/// <summary>
		/// The control group holding the processes in the group.
		/// </summary>
		[SupportedOSPlatform("linux")]
		CGroup2? _controlGroup;

		/// <summary>
		/// Creates the group.
		/// </summary>
		/// <param name="killOnJobClose">Kill the managed processes when the group is disposed or this process exits</param>
		public ManagedProcessGroup(bool killOnJobClose = true)
		{
			_killOnJobClose = killOnJobClose;
			if (SupportsJobObjects)
			{
				// Configure the job object to terminate the processes added to it when the handle is closed
				JobObjectLimitFlags limitFlags = JobObjectLimitFlags.BreakawayOk;
				if (killOnJobClose)
				{
					limitFlags |= JobObjectLimitFlags.KillOnJobClose;
				}
				try
				{
					_jobObject?.SetLimits(new() { Flags = limitFlags });
				}
				catch (Win32Exception ex)
				{
					throw new Win32ExceptionWithCode(ex.NativeErrorCode, "Unable to set limits of job object");
				}
			}
			else if (SupportsControlGroups)
			{
				try
				{
					_controlGroup = s_currentControlGroup.Value!.CreateOrGetChild($"ManagedProcessGroup-{Environment.ProcessId}-{Interlocked.Increment(ref s_controlGroupCounter)}");
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					// Processes are not tracked if the group cannot be created
				}

				if (_controlGroup != null && killOnJobClose)
				{
					AppDomain.CurrentDomain.ProcessExit += OnProcessExit;
				}
			}
		}

		/// <summary>
		/// Native handle of the job object.
		/// </summary>
		public SafeFileHandle? JobHandle => SupportsJobObjects && _jobObject is JobObject jobObject ? GetJobHandle(jobObject) : null;

		/// <summary>
		/// Total user and kernel CPU time of the processes in the group. Zero if unavailable.
		/// </summary>
		public TimeSpan TotalProcessorTime
		{
			get
			{
				if (SupportsJobObjects)
				{
					return TryGetBasicAccountingInformation() is JobObjectBasicAccountingInformation info ? info.TotalUserTime + info.TotalKernelTime : TimeSpan.Zero;
				}
				if (SupportsControlGroups)
				{
					return TryGetControlGroupCpuStat() is CpuStat cpuStat ? TimeSpan.FromMicroseconds(cpuStat.UsageMicroseconds) : TimeSpan.Zero;
				}
				return TimeSpan.Zero;
			}
		}

		/// <summary>
		/// Peak memory in bytes used by any single process in the group. Zero if unavailable.
		/// </summary>
		public long PeakProcessMemoryUsed
		{
			get
			{
				if (SupportsJobObjects)
				{
					return TryGetMemoryAccountingInformation() is JobObjectMemoryAccountingInformation info ? (long)info.PeakProcessMemoryUsed : 0;
				}
				return 0;
			}
		}

		/// <summary>
		/// Peak memory in bytes used by all processes in the group combined. Zero if unavailable.
		/// </summary>
		public long PeakJobMemoryUsed
		{
			get
			{
				if (SupportsJobObjects)
				{
					return TryGetMemoryAccountingInformation() is JobObjectMemoryAccountingInformation info ? (long)info.PeakJobMemoryUsed : 0;
				}
				return 0;
			}
		}

		/// <summary>
		/// Whether job objects are supported on this platform.
		/// </summary>
		[SupportedOSPlatformGuard("windows6.2.9200")]
		internal static bool SupportsJobObjects => OperatingSystem.IsWindowsVersionAtLeast(6, 2, 9200);

		/// <summary>
		/// Whether this process can put the processes in a group into their own control group. Requires Linux 5.14 for cgroup.kill.
		/// </summary>
		[SupportedOSPlatformGuard("linux")]
		internal static bool SupportsControlGroups => OperatingSystem.IsOSPlatformVersionAtLeast("linux", 5, 14) && s_currentControlGroup.Value != null;

		/// <summary>
		/// Adds a process to the group.
		/// </summary>
		/// <param name="process">Process to add</param>
		public void AddProcess(Process process)
		{
			if (SupportsControlGroups)
			{
				AddControlGroupProcess(process);
			}
			else
			{
				AddProcess(process.Handle);
			}
		}

		/// <summary>
		/// Adds a process to the group.
		/// </summary>
		/// <param name="processHandle">Handle of the process to add</param>
		public void AddProcess(IntPtr processHandle)
		{
			if (SupportsJobObjects)
			{
				JobObject? jobObject = _jobObject;
				ObjectDisposedException.ThrowIf(jobObject == null, this);
				try
				{
					jobObject.AssignProcess(processHandle);
				}
				catch (Win32Exception ex)
				{
					throw new Win32ExceptionWithCode(ex.NativeErrorCode, "Unable to assign process to job object");
				}
			}
		}

		/// <summary>
		/// Dispose of the process group, killing its processes if it was created with killOnJobClose.
		/// </summary>
		public void Dispose()
		{
			if (SupportsJobObjects)
			{
				_jobObject?.Dispose();
				_jobObject = null;
			}
			else if (SupportsControlGroups && _controlGroup != null)
			{
				AppDomain.CurrentDomain.ProcessExit -= OnProcessExit;
				ReleaseControlGroup(_controlGroup);
				_controlGroup = null;
			}
		}

		/// <summary>
		/// Get the native handle of a JobObject.
		/// </summary>
		[SupportedOSPlatform("windows6.2.9200")]
		[UnsafeAccessor(UnsafeAccessorKind.Field, Name = "_jobHandle")]
		static extern ref SafeFileHandle GetJobHandle(JobObject jobObject);

		/// <summary>
		/// Gets the control group of this process if it uses cgroup v2 and this process can create child groups in it.
		/// </summary>
		[SupportedOSPlatform("linux")]
		static CGroup2? GetCurrentControlGroup()
		{
			if (!OperatingSystem.IsOSPlatformVersionAtLeast("linux", 5, 14) || !FileReference.Exists(new("/sys/fs/cgroup/cgroup.controllers")))
			{
				return null;
			}

			try
			{
				// The cgroup v2 entry is "0::<path>"
				string? entry = FileReference.ReadAllLines(new("/proc/self/cgroup")).FirstOrDefault(x => x.StartsWith("0::", StringComparison.Ordinal));
				if (entry == null)
				{
					return null;
				}

				CGroup2? controlGroup = CGroup2.Root;
				foreach (string name in entry[3..].Split('/', StringSplitOptions.RemoveEmptyEntries))
				{
					controlGroup = controlGroup?.GetChild(name);
				}
				if (controlGroup == null)
				{
					return null;
				}

				// Creating a child group only succeeds if this process's group is delegated to it
				controlGroup.CreateOrGetChild($"ManagedProcessGroup-{Environment.ProcessId}-probe").Delete();
				return controlGroup;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				return null;
			}
		}

		/// <summary>
		/// Moves a process into the control group.
		/// </summary>
		/// <param name="process">Process to add</param>
		[SupportedOSPlatform("linux")]
		void AddControlGroupProcess(Process process)
		{
			CGroup2? controlGroup = _controlGroup;
			if (controlGroup != null && !process.HasExited)
			{
				try
				{
					controlGroup.AssociateProcess(process.Id);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					// Process exited before it was moved, or could not be moved
				}
			}
		}

		/// <summary>
		/// Disposes the group if this process exits first.
		/// </summary>
		void OnProcessExit(object? sender, EventArgs e) => Dispose();

		/// <summary>
		/// Kills the processes in a control group if the group was created with killOnJobClose, then deletes it.
		/// </summary>
		/// <param name="controlGroup">Control group to release</param>
		[SupportedOSPlatform("linux")]
		void ReleaseControlGroup(CGroup2 controlGroup)
		{
			try
			{
				if (_killOnJobClose)
				{
					controlGroup.Kill();

					// Kill only signals the processes, and the group cannot be deleted until they have exited
					SpinWait.SpinUntil(() => !controlGroup.GetProcesses().Any(), TimeSpan.FromSeconds(5));
				}
				controlGroup.Delete();
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				// Processes that are still running keep the group alive
			}
		}

		/// <summary>
		/// Queries CPU accounting for the control group. Null if unavailable.
		/// </summary>
		[SupportedOSPlatform("linux")]
		CpuStat? TryGetControlGroupCpuStat()
		{
			try
			{
				if (_controlGroup != null && _controlGroup.GetCpuStat().TryGetValue(out CpuStat? cpuStat))
				{
					return cpuStat;
				}
			}
			catch (IOException)
			{
				// Group was deleted
			}
			return null;
		}

		/// <summary>
		/// Queries CPU accounting for the job. Null if unavailable.
		/// </summary>
		[SupportedOSPlatform("windows6.2.9200")]
		JobObjectBasicAccountingInformation? TryGetBasicAccountingInformation()
		{
			try
			{
				return _jobObject?.GetBasicAccountingInformation();
			}
			catch (Exception ex) when (ex is Win32Exception or ObjectDisposedException)
			{
				// Query failed or the group was disposed
			}
			return null;
		}

		/// <summary>
		/// Queries memory accounting for the job. Null if unavailable.
		/// </summary>
		[SupportedOSPlatform("windows6.2.9200")]
		JobObjectMemoryAccountingInformation? TryGetMemoryAccountingInformation()
		{
			try
			{
				return _jobObject?.GetMemoryAccountingInformation();
			}
			catch (Exception ex) when (ex is Win32Exception or ObjectDisposedException)
			{
				// Query failed or the group was disposed
			}
			return null;
		}
	}
}
