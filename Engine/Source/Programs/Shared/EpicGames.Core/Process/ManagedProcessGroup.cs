// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.CompilerServices;
using System.Runtime.Versioning;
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
		/// The native job object.
		/// </summary>
		[SupportedOSPlatform("windows6.2.9200")]
		private JobObject? _jobObject = SupportsJobObjects ? new() : null;

		/// <summary>
		/// Creates the group.
		/// </summary>
		/// <param name="bKillOnJobClose">Kill the managed processes when the group is disposed or this process exits</param>
		public ManagedProcessGroup(bool bKillOnJobClose = true)
		{
			if (SupportsJobObjects)
			{
				// Configure the job object to terminate the processes added to it when the handle is closed
				JobObjectLimitFlags limitFlags = JobObjectLimitFlags.BreakawayOk;
				if (bKillOnJobClose)
				{
					limitFlags |= JobObjectLimitFlags.KillOnJobClose;
				}
				try
				{
					_jobObject?.SetLimits(new JobObjectLimits { Flags = limitFlags });
				}
				catch (Win32Exception ex)
				{
					throw new Win32ExceptionWithCode(ex.NativeErrorCode, "Unable to set limits of job object");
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
		public TimeSpan TotalProcessorTime => TryGetBasicAccountingInformation() is JobObjectBasicAccountingInformation info ? info.TotalUserTime + info.TotalKernelTime : TimeSpan.Zero;

		/// <summary>
		/// Peak memory in bytes used by any single process in the group. Zero if unavailable.
		/// </summary>
		public long PeakProcessMemoryUsed => (long)(TryGetMemoryAccountingInformation()?.PeakProcessMemoryUsed ?? 0);

		/// <summary>
		/// Peak memory in bytes used by all processes in the group combined. Zero if unavailable.
		/// </summary>
		public long PeakJobMemoryUsed => (long)(TryGetMemoryAccountingInformation()?.PeakJobMemoryUsed ?? 0);

		/// <summary>
		/// Whether job objects are supported on this platform.
		/// </summary>
		[SupportedOSPlatformGuard("windows6.2.9200")]
		internal static bool SupportsJobObjects => OperatingSystem.IsWindowsVersionAtLeast(6, 2, 9200);

		/// <summary>
		/// Adds a process to the group.
		/// </summary>
		/// <param name="process">Process to add</param>
		public void AddProcess(Process process) => AddProcess(process.Handle);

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
		/// Dispose of the process group, killing its processes if it was created with bKillOnJobClose.
		/// </summary>
		public void Dispose()
		{
			if (SupportsJobObjects)
			{
				_jobObject?.Dispose();
				_jobObject = null;
			}
		}

		/// <summary>
		/// Get the native handle of a JobObject.
		/// </summary>
		[SupportedOSPlatform("windows6.2.9200")]
		[UnsafeAccessor(UnsafeAccessorKind.Field, Name = "_jobHandle")]
		static extern ref SafeFileHandle GetJobHandle(JobObject jobObject);

		/// <summary>
		/// Queries CPU accounting for the job. Null if unavailable.
		/// </summary>
		JobObjectBasicAccountingInformation? TryGetBasicAccountingInformation()
		{
			if (SupportsJobObjects)
			{
				try
				{
					return _jobObject?.GetBasicAccountingInformation();
				}
				catch (Exception ex) when (ex is Win32Exception or ObjectDisposedException)
				{
					// Query failed or the group was disposed
				}
			}
			return null;
		}

		/// <summary>
		/// Queries memory accounting for the job. Null if unavailable.
		/// </summary>
		JobObjectMemoryAccountingInformation? TryGetMemoryAccountingInformation()
		{
			if (SupportsJobObjects)
			{
				try
				{
					return _jobObject?.GetMemoryAccountingInformation();
				}
				catch (Exception ex) when (ex is Win32Exception or ObjectDisposedException)
				{
					// Query failed or the group was disposed
				}
			}
			return null;
		}
	}
}
