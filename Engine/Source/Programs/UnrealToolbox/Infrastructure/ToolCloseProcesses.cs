// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Collections.Concurrent;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>The observed close result. A declined force request has no error.</summary>
	public sealed record ToolCloseResult(bool Closed, string? Error = null);

	/// <summary>Why an application still needs Force Close approval.</summary>
	public enum ToolCloseReason
	{
		/// <summary>No main window was available for the default close request.</summary>
		WindowUnavailable,
		/// <summary>The graceful close request did not complete.</summary>
		RequestFailed,
		/// <summary>A close request was attempted, but the application remains running.</summary>
		StillRunning,
	}

	/// <summary>Retains process identities until closure is complete. Disposal never terminates an application.</summary>
	sealed class ToolCloseProcesses : IDisposable
	{
		internal static readonly TimeSpan GracePeriod = TimeSpan.FromSeconds(15);
		readonly List<Process> _processes = new List<Process>();
		readonly List<IDisposable> _lifetimeHandles = new List<IDisposable>();

		internal ToolCloseProcesses(IEnumerable<ToolProcessSnapshot.ProcessInfo> identities)
		{
			try
			{
				foreach (ToolProcessSnapshot.ProcessInfo identity in identities)
				{
					if (identity.Id <= 0 || identity.Id == Environment.ProcessId || identity.StartedUtc == null || identity.ExecutablePath == null)
					{
						throw new InvalidOperationException("The application's process identity could not be verified.");
					}
					Process process;
					try
					{
						process = Process.GetProcessById(identity.Id);
					}
					catch (ArgumentException)
					{
						continue;
					}
					_processes.Add(process);
					// Keep the OS handle alive so Force Close cannot reopen a reused process ID.
					_lifetimeHandles.Add(OperatingSystem.IsWindows() ? ToolUpdateProcessWait.OpenProcessForWait(identity.Id) : process.SafeHandle);
					if (process.HasExited)
					{
						continue;
					}
					string? executable = ToolProcessSnapshot.ReadExecutablePath(process);
					if (process.StartTime.ToUniversalTime() != identity.StartedUtc
						|| executable == null || !String.Equals(Path.GetFullPath(executable), Path.GetFullPath(identity.ExecutablePath), StringComparison.Ordinal)
							&& !String.Equals(ToolProcessSnapshot.ResolveExecutablePath(executable), ToolProcessSnapshot.ResolveExecutablePath(identity.ExecutablePath), StringComparison.Ordinal))
					{
						throw new InvalidOperationException("The application's process changed. Try Close again.");
					}
				}
			}
			catch
			{
				Dispose();
				throw;
			}
		}

		internal async Task<ToolCloseResult> CloseAsync(Func<CancellationToken, Task>? requestClose,
			Func<ToolCloseReason, CancellationToken, Task<bool>> confirmForceClose, Func<CancellationToken, Task<bool>> validateForceClose,
			ILogger logger, TimeSpan? gracePeriod = null, CancellationToken cancellationToken = default)
		{
			cancellationToken.ThrowIfCancellationRequested();
			bool requested = false;
			ToolCloseReason reason = ToolCloseReason.RequestFailed;
			ConcurrentBag<Process> terminalRequests = new ConcurrentBag<Process>();
			using (CancellationTokenSource graceful = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken))
			using (CancellationTokenSource exiting = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken))
			{
				graceful.CancelAfter(gracePeriod ?? GracePeriod);
				try
				{
					if (requestClose != null)
					{
						await requestClose(graceful.Token).ConfigureAwait(false);
						requested = true;
					}
					else
					{
						reason = ToolCloseReason.WindowUnavailable;
						(bool Attempted, bool HasWindow)[] requests = await Task.WhenAll(_processes.Select(async process =>
						{
							cancellationToken.ThrowIfCancellationRequested();
							bool attempted = false;
							bool hasWindow = false;
							try
							{
								if (!process.HasExited)
								{
									TerminalCloseProtocol.RequestResult terminal = await TerminalCloseProtocol.TryRequestWithResultAsync(process, false, cancellationToken).ConfigureAwait(false);
									attempted = terminal == TerminalCloseProtocol.RequestResult.Accepted;
									if (terminal != TerminalCloseProtocol.RequestResult.Unavailable)
									{
										terminalRequests.Add(process);
									}
									process.Refresh();
									if (OperatingSystem.IsWindows() && !process.HasExited && (!attempted || process.MainWindowHandle != IntPtr.Zero))
									{
										hasWindow = process.MainWindowHandle != IntPtr.Zero;
									attempted |= process.CloseMainWindow();
									}
									logger.LogInformation("Application close request for process {ProcessId}, attempted {Attempted}", process.Id, attempted);
								}
							}
							catch (Exception exception) when (exception is not OperationCanceledException)
							{
								logger.LogWarning(exception, "Application close request failed for process {ProcessId}", process.Id);
							}
							return (Attempted: attempted, HasWindow: hasWindow);
						})).ConfigureAwait(false);
						requested = requests.Any(request => request.Attempted);
						reason = requests.Any(request => request.HasWindow) ? ToolCloseReason.RequestFailed : ToolCloseReason.WindowUnavailable;
					}
					if (requested)
					{
						reason = ToolCloseReason.StillRunning;
						exiting.CancelAfter(gracePeriod ?? GracePeriod);
						await WaitAsync(exiting.Token).ConfigureAwait(false);
					}
				}
				catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested && (graceful.IsCancellationRequested || exiting.IsCancellationRequested))
				{
					logger.LogInformation("Application close request exceeded its grace period");
				}
				catch (Exception exception) when (exception is not OperationCanceledException)
				{
					logger.LogWarning(exception, "Application close request failed");
				}
			}
			cancellationToken.ThrowIfCancellationRequested();
			if (_processes.All(process => process.HasExited))
			{
				return new ToolCloseResult(true);
			}
			if (requestClose == null && !terminalRequests.IsEmpty)
			{
				if (!await validateForceClose(cancellationToken).ConfigureAwait(false))
				{
					return new ToolCloseResult(false, "The application changed. Try Close again.");
				}
				// EOF gets the full exit grace before a terminal requests its declared interrupt fallback.
				using CancellationTokenSource interrupt = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
				try
				{
					bool[] accepted = await Task.WhenAll(terminalRequests.Where(process => !process.HasExited)
						.Select(process => TerminalCloseProtocol.TryRequestAsync(process, true, cancellationToken))).ConfigureAwait(false);
					if (accepted.Any(value => value))
					{
						interrupt.CancelAfter(gracePeriod ?? GracePeriod);
						await WaitAsync(interrupt.Token).ConfigureAwait(false);
					}
				}
				catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
				{
				}
				if (_processes.All(process => process.HasExited))
				{
					return new ToolCloseResult(true);
				}
			}
			logger.LogInformation("Application remains running, requesting Force Close approval with reason {Reason}", reason);
			if (!await confirmForceClose(reason, cancellationToken).WaitAsync(cancellationToken).ConfigureAwait(false))
			{
				logger.LogInformation("Force Close declined");
				return new ToolCloseResult(false);
			}
			cancellationToken.ThrowIfCancellationRequested();
			if (_processes.All(process => process.HasExited))
			{
				return new ToolCloseResult(true);
			}
			if (!await validateForceClose(cancellationToken).ConfigureAwait(false))
			{
				return new ToolCloseResult(false, "The application changed after confirmation. Try Close again.");
			}
			foreach (Process process in _processes)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (!process.HasExited)
				{
					logger.LogInformation("Force Close approved for process {ProcessId} and its child processes", process.Id);
					process.Kill(entireProcessTree: true);
				}
			}
			using CancellationTokenSource forced = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			forced.CancelAfter(TimeSpan.FromSeconds(5));
			try
			{
				await WaitAsync(forced.Token).ConfigureAwait(false);
				return new ToolCloseResult(true);
			}
			catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
			{
				return new ToolCloseResult(false, "The application is still running after Force Close.");
			}
		}

		Task WaitAsync(CancellationToken cancellationToken)
			=> Task.WhenAll(_processes.Where(process => !process.HasExited).Select(process => process.WaitForExitAsync(cancellationToken)));

		public void Dispose()
		{
			foreach (Process process in _processes)
			{
				process.Dispose();
			}
			_processes.Clear();
			foreach (IDisposable handle in _lifetimeHandles)
			{
				handle.Dispose();
			}
			_lifetimeHandles.Clear();
		}
	}
}
