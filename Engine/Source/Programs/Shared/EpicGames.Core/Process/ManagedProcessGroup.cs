// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace EpicGames.Core
{
	/// <summary>
	/// Tracks a set of processes, and destroys them when the object is disposed.
	/// </summary>
	public sealed class ManagedProcessGroup : IDisposable
	{
#pragma warning disable IDE0049 // Naming Styles
#pragma warning disable IDE1006 // Naming Styles
		const uint JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE = 0x00002000;
		const uint JOB_OBJECT_LIMIT_BREAKAWAY_OK = 0x00000800;

		[StructLayout(LayoutKind.Sequential)]
		struct JOBOBJECT_BASIC_LIMIT_INFORMATION
		{
			public Int64 PerProcessUserTimeLimit;
			public Int64 PerJobUserTimeLimit;
			public UInt32 LimitFlags;
			public UIntPtr MinimumWorkingSetSize;
			public UIntPtr MaximumWorkingSetSize;
			public UInt32 ActiveProcessLimit;
			public Int64 Affinity;
			public UInt32 PriorityClass;
			public UInt32 SchedulingClass;
		}

		[StructLayout(LayoutKind.Sequential)]
		struct IO_COUNTERS
		{
			public UInt64 ReadOperationCount;
			public UInt64 WriteOperationCount;
			public UInt64 OtherOperationCount;
			public UInt64 ReadTransferCount;
			public UInt64 WriteTransferCount;
			public UInt64 OtherTransferCount;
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

		[StructLayout(LayoutKind.Sequential)]
		struct JOBOBJECT_BASIC_ACCOUNTING_INFORMATION
		{
			public UInt64 TotalUserTime;
			public UInt64 TotalKernelTime;
			public UInt64 ThisPeriodTotalUserTime;
			public UInt64 ThisPeriodTotalKernelTime;
			public UInt32 TotalPageFaultCount;
			public UInt32 TotalProcesses;
			public UInt32 ActiveProcesses;
			public UInt32 TotalTerminatedProcesses;
		}

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern SafeFileHandle CreateJobObject(IntPtr securityAttributes, IntPtr name);

		const int JobObjectBasicAccountingInformation = 1;
		const int JobObjectExtendedLimitInformation = 9;

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern int SetInformationJobObject(SafeFileHandle hJob, int jobObjectInfoClass, IntPtr lpJobObjectInfo, int cbJobObjectInfoLength);

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern bool QueryInformationJobObject(SafeFileHandle hJob, int JobObjectInformationClass, out JOBOBJECT_BASIC_ACCOUNTING_INFORMATION lpJobObjectInformation, int cbJobObjectInformationLength, out int lpReturnLength);

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern bool QueryInformationJobObject(SafeFileHandle hJob, int JobObjectInformationClass, out JOBOBJECT_EXTENDED_LIMIT_INFORMATION lpJobObjectInformation, int cbJobObjectInformationLength, out int lpReturnLength);

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern int AssignProcessToJobObject(SafeFileHandle? hJob, IntPtr hProcess);

		[DllImport("kernel32.dll")]
		static extern bool IsProcessInJob(IntPtr hProcess, IntPtr hJob, out bool result);

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern IntPtr GetCurrentProcess();
#pragma warning restore IDE1006 // Naming Styles
#pragma warning restore IDE0049 // Naming Styles

		/// <summary>
		/// Handle to the native job object that this process is added to. This handle is closed by the Dispose() method (and will automatically be closed by the OS on process exit),
		/// resulting in the child process being killed.
		/// </summary>
		public SafeFileHandle? JobHandle
		{
			get;
			private set;
		}

		/// <summary>
		/// Determines support for using job objects
		/// </summary>
		internal static bool SupportsJobObjects => OperatingSystem.IsWindows();

		/// <summary>
		/// Constructor
		/// </summary>
		public ManagedProcessGroup(bool bKillOnJobClose = true)
		{
			if (SupportsJobObjects)
			{
				// Create the job object that the child process will be added to
				JobHandle = CreateJobObject(IntPtr.Zero, IntPtr.Zero);
				if (JobHandle == null)
				{
					throw new Win32Exception();
				}

				// Configure the job object to terminate the processes added to it when the handle is closed
				JOBOBJECT_EXTENDED_LIMIT_INFORMATION limitInformation = new();
				limitInformation.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_BREAKAWAY_OK;
				if (bKillOnJobClose)
				{
					limitInformation.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
				}

				int length = Marshal.SizeOf(typeof(JOBOBJECT_EXTENDED_LIMIT_INFORMATION));
				IntPtr limitInformationPtr = Marshal.AllocHGlobal(length);
				Marshal.StructureToPtr(limitInformation, limitInformationPtr, false);

				if (SetInformationJobObject(JobHandle, JobObjectExtendedLimitInformation, limitInformationPtr, length) == 0)
				{
					throw new Win32Exception();
				}
			}
		}

		/// <summary>
		/// Adds a process to this group
		/// </summary>
		/// <param name="process">Process to add</param>
		public void AddProcess(Process process) => AddProcess(process.Handle);

		/// <summary>
		/// Adds a process to this group
		/// </summary>
		/// <param name="processHandle">Handle to the process to add</param>
		public void AddProcess(IntPtr processHandle)
		{
			if (SupportsJobObjects && AssignProcessToJobObject(JobHandle, processHandle) == 0)
			{
				// Support for nested job objects was only added in Windows 8; prior to that, assigning processes to job objects would fail. Figure out if we're already in a job, and ignore the error if we are.
				int originalError = Marshal.GetLastWin32Error();

				bool bProcessInJob;
				IsProcessInJob(GetCurrentProcess(), IntPtr.Zero, out bProcessInJob);

				if (!bProcessInJob)
				{
					throw new Win32ExceptionWithCode(originalError, "Unable to assign process to job object");
				}
			}
		}

		/// <summary>
		/// Returns the total CPU time usage for this job.
		/// </summary>
		public TimeSpan TotalProcessorTime =>
			SupportsJobObjects && JobHandle != null && QueryInformationJobObject(JobHandle, JobObjectBasicAccountingInformation, out JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accountingInformation, Marshal.SizeOf(typeof(JOBOBJECT_BASIC_ACCOUNTING_INFORMATION)), out _)
				? new TimeSpan((long)accountingInformation.TotalUserTime + (long)accountingInformation.TotalKernelTime)
				: new TimeSpan();

		/// <summary>
		/// Returns the the peak memory for a process for this job.
		/// </summary>
		public long PeakProcessMemoryUsed =>
			SupportsJobObjects && JobHandle != null && QueryInformationJobObject(JobHandle, JobObjectExtendedLimitInformation, out JOBOBJECT_EXTENDED_LIMIT_INFORMATION accountingInformation, Marshal.SizeOf(typeof(JOBOBJECT_EXTENDED_LIMIT_INFORMATION)), out _)
				? (long)accountingInformation.PeakProcessMemoryUsed
				: 0;

		/// <summary>
		/// Returns the the peak memory for this job.
		/// </summary>
		public long PeakJobMemoryUsed =>
			SupportsJobObjects && JobHandle != null && QueryInformationJobObject(JobHandle, JobObjectExtendedLimitInformation, out JOBOBJECT_EXTENDED_LIMIT_INFORMATION accountingInformation, Marshal.SizeOf(typeof(JOBOBJECT_EXTENDED_LIMIT_INFORMATION)), out _)
				? (long)accountingInformation.PeakJobMemoryUsed
				: 0;

		/// <summary>
		/// Dispose of the process group
		/// </summary>
		public void Dispose()
		{
			JobHandle?.Dispose();
			JobHandle = null;
		}
	}
}
