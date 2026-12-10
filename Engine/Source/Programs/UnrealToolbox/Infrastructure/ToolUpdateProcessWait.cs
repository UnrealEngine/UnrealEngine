// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace UnrealToolbox
{
	internal interface IToolUpdateProcessWait : IDisposable
	{
		Task WaitAsync(CancellationToken cancellationToken);
	}

	internal sealed class ToolUpdateProcessWait : IToolUpdateProcessWait
	{
		const uint Synchronize = 0x00100000;
		const int ErrorInvalidParameter = 87;
		readonly List<ProcessWaitHandle> _processes = new List<ProcessWaitHandle>();

		[DllImport("kernel32.dll", SetLastError = true)]
		static extern SafeWaitHandle OpenProcess(uint desiredAccess, [MarshalAs(UnmanagedType.Bool)] bool inheritHandle, int processId);

		sealed class ProcessWaitHandle : WaitHandle
		{
			internal ProcessWaitHandle(SafeWaitHandle handle) => SafeWaitHandle = handle;
		}

		internal ToolUpdateProcessWait(int[] processIds, Func<int, SafeWaitHandle>? openProcess = null)
		{
			if (processIds.Length == 0 || processIds.Length > 64 || processIds.Any(id => id <= 0 || id == Environment.ProcessId))
			{
				throw new ArgumentException("Supply 1 to 64 application process IDs, excluding Toolbox itself.");
			}
			openProcess ??= OpenProcessForWait;
			try
			{
				foreach (int processId in processIds.Distinct())
				{
					SafeWaitHandle handle;
					try
					{
						handle = openProcess(processId);
					}
					catch (Win32Exception exception) when (exception.NativeErrorCode == ErrorInvalidParameter)
					{
						// With validated IDs and fixed access flags, this means the process no longer exists.
						continue;
					}
					// Capture once before acknowledging. Retain this process even if its PID is later reused.
					_processes.Add(new ProcessWaitHandle(handle));
				}
			}
			catch
			{
				Dispose();
				throw;
			}
		}

		internal static SafeWaitHandle OpenProcessForWait(int processId)
		{
			if (!OperatingSystem.IsWindows())
			{
				throw new PlatformNotSupportedException("Tool update process capture is Windows-only.");
			}
			// Waiting needs only SYNCHRONIZE, not the full access requested by Process.SafeHandle.
			SafeWaitHandle handle = OpenProcess(Synchronize, false, processId);
			if (handle.IsInvalid)
			{
				int errorCode = Marshal.GetLastPInvokeError();
				handle.Dispose();
				throw new Win32Exception(errorCode);
			}
			return handle;
		}

		public Task WaitAsync(CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			return Task.WhenAll(_processes.Select(process => WaitForExitAsync(process, cancellationToken)));
		}

		static async Task WaitForExitAsync(WaitHandle process, CancellationToken cancellationToken)
		{
			TaskCompletionSource exited = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			RegisteredWaitHandle registration = ThreadPool.RegisterWaitForSingleObject(process,
				static (state, _) => ((TaskCompletionSource)state!).TrySetResult(), exited, Timeout.Infinite, executeOnlyOnce: true);
			try
			{
				// Task.WaitAsync keeps cancellation independent of a concurrently signaled process exit.
				await exited.Task.WaitAsync(cancellationToken);
			}
			finally
			{
				registration.Unregister(null);
			}
		}

		public void Dispose()
		{
			foreach (ProcessWaitHandle process in _processes)
			{
				process.Dispose();
			}
			_processes.Clear();
		}
	}
}
