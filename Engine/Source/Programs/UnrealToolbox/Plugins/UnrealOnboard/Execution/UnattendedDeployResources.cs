// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;

namespace UnrealToolbox.Plugins.UnrealOnboard
{
	/// <summary>Stops unattended deploy when the workspace drive falls below the current deploy reserve.</summary>
	sealed class UnattendedDeployResources
	{
		internal const long MinimumFreeBytes = 32L << 30;

		readonly Func<string, long> _getAvailableFreeSpace;
		readonly Func<CancellationToken, Task> _waitForPollAsync;
		readonly ILogger<UnattendedDeployResources> _logger;

		public UnattendedDeployResources(ILogger<UnattendedDeployResources>? logger = null)
			: this(ReadAvailableFreeSpace, static ct => Task.Delay(TimeSpan.FromSeconds(1), ct), logger)
		{
		}

		internal UnattendedDeployResources(Func<string, long> getAvailableFreeSpace, Func<CancellationToken, Task> waitForPollAsync,
			ILogger<UnattendedDeployResources>? logger = null)
		{
			_getAvailableFreeSpace = getAvailableFreeSpace;
			_waitForPollAsync = waitForPollAsync;
			_logger = logger ?? NullLogger<UnattendedDeployResources>.Instance;
		}

		public void CheckBeforeLaunch(string workspaceRoot, CancellationToken ct)
		{
			ct.ThrowIfCancellationRequested();
			long available = ReadFreeSpace(workspaceRoot, processStarted: false, ct);
			ct.ThrowIfCancellationRequested();
			if (available < MinimumFreeBytes)
			{
				throw InsufficientSpace(processStarted: false);
			}
		}

		/// <summary>
		/// Drains owned waits before returning. The caller owns and awaits disposal of the contained process handle.
		/// </summary>
		public async Task<int> WaitForExitAsync(IAwaitableProcessHandle handle, string workspaceRoot, CancellationToken ct)
		{
			ct.ThrowIfCancellationRequested();
			using CancellationTokenSource lifetime = CancellationTokenSource.CreateLinkedTokenSource(ct);
			Task<int> processWait = handle.WaitForExitAsync(lifetime.Token);
			Task pollWait = Task.CompletedTask;
			bool failed = false;
			Exception? cleanupFailure = null;
			int exitCode;
			try
			{
				while (!processWait.IsCompleted)
				{
					pollWait = _waitForPollAsync(lifetime.Token);
					await Task.WhenAny(processWait, pollWait).ConfigureAwait(false);
					if (processWait.IsCompleted)
					{
						break;
					}
					await pollWait.ConfigureAwait(false);
					ct.ThrowIfCancellationRequested();
					long available;
					try
					{
						available = ReadFreeSpace(workspaceRoot, processStarted: true, ct);
					}
					catch (OnboardRequirementException) when (processWait.IsCompleted)
					{
						break;
					}
					// An exit observed during the drive query takes precedence over a later resource result.
					if (processWait.IsCompleted)
					{
						break;
					}
					ct.ThrowIfCancellationRequested();
					if (available < MinimumFreeBytes)
					{
						throw InsufficientSpace(processStarted: true);
					}
				}
				exitCode = await processWait.ConfigureAwait(false);
			}
			catch (OperationCanceledException ex) when (ct.IsCancellationRequested)
			{
				failed = true;
				throw new OperationCanceledException(ex.Message, ex, ct);
			}
			catch (Exception)
			{
				failed = true;
				throw;
			}
			finally
			{
				cleanupFailure = await DrainCancelledWaitAsync(lifetime.CancelAsync(), failed, lifetime.Token).ConfigureAwait(false);
				cleanupFailure = await DrainCancelledWaitAsync(pollWait, failed || cleanupFailure != null, lifetime.Token).ConfigureAwait(false) ?? cleanupFailure;
				cleanupFailure = await DrainCancelledWaitAsync(processWait, failed || cleanupFailure != null, lifetime.Token).ConfigureAwait(false) ?? cleanupFailure;
			}
			if (cleanupFailure != null)
			{
				ExceptionDispatchInfo.Capture(cleanupFailure).Throw();
			}
			return exitCode;
		}

		long ReadFreeSpace(string workspaceRoot, bool processStarted, CancellationToken ct)
		{
			try
			{
				return _getAvailableFreeSpace(workspaceRoot);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or OverflowException)
			{
				ct.ThrowIfCancellationRequested();
				string message = processStarted
					? "The workspace drive's free space could not be checked. Deployment may have partially changed the workspace. Check drive access and free space, then prepare a new journey."
					: "The workspace drive's free space could not be checked. Check drive access and free space, then prepare a new journey.";
				throw new OnboardRequirementException(new OnboardRequirement(OnboardRequirementKind.Resource, message,
					new[] { OnboardInputNames.Root }, "Disk space", "Check drive access and prepare again"));
			}
		}

		async Task<Exception?> DrainCancelledWaitAsync(Task wait, bool preserveFailure, CancellationToken ct)
		{
			try
			{
				await wait.ConfigureAwait(false);
			}
			catch (OperationCanceledException) when (ct.IsCancellationRequested)
			{
				// Cancellation ends this helper's wait. Process-tree teardown remains with the caller.
			}
			catch (Exception ex)
			{
				if (!preserveFailure)
				{
					return ex;
				}
				_logger.LogWarning(ex, "An unattended deploy wait failed during cleanup.");
			}
			return null;
		}

		static OnboardRequirementException InsufficientSpace(bool processStarted)
		{
			string message = processStarted
				? "The workspace drive has less than 32 GiB free. Deployment may have partially changed the workspace. Free space and prepare a new journey."
				: "The workspace drive needs at least 32 GiB free before unattended deployment. Free space and prepare a new journey.";
			return new OnboardRequirementException(new OnboardRequirement(OnboardRequirementKind.Resource, message,
				new[] { OnboardInputNames.Root }, "Disk space", "Free space and prepare again"));
		}

		internal static long ReadAvailableFreeSpace(string workspaceRoot)
		{
			string path = Path.GetFullPath(workspaceRoot);
			// Query the existing ancestor on the same filesystem before a new workspace folder is created.
			while (true)
			{
				try
				{
					if ((File.GetAttributes(path) & FileAttributes.Directory) == 0)
					{
						throw new IOException("The workspace path is not a directory.");
					}
					break;
				}
				catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException)
				{
					path = Path.GetDirectoryName(path) ?? throw new DirectoryNotFoundException("The workspace drive is unavailable.");
				}
			}
			if (OperatingSystem.IsWindows())
			{
				// The Windows API also supports UNC shares and mounted volumes. DriveInfo accepts drive letters only.
				string directory = Path.EndsInDirectorySeparator(path) ? path : path + Path.DirectorySeparatorChar;
				if (!GetDiskFreeSpaceEx(directory, out ulong available, out _, out _))
				{
					throw new IOException("The workspace volume's free space could not be read.", new Win32Exception(Marshal.GetLastWin32Error()));
				}
				return checked((long)available);
			}
			return new DriveInfo(path).AvailableFreeSpace;
		}

		[DllImport("kernel32.dll", EntryPoint = "GetDiskFreeSpaceExW", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool GetDiskFreeSpaceEx(string directory, out ulong availableBytes, out ulong totalBytes, out ulong freeBytes);

	}
}
