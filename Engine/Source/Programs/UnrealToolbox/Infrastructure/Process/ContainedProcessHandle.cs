// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealToolbox;

/// <summary>
/// Handle for a <see cref="ContainedLaunch"/>: the process runs inside a job object, so disposal kills the
/// whole process tree. The synchronous <c>ManagedProcess</c>/group teardown (terminate + wait) is offloaded to
/// the thread pool so a UI-thread continuation is never blocked. Idempotent; disposing while a wait is
/// outstanding completes that wait as cancelled.
/// </summary>
sealed class ContainedProcessHandle : IAwaitableProcessHandle
{
	readonly ManagedProcessGroup _group;
	readonly ManagedProcess _process;
	readonly Task _processExit;
	readonly Task _pump;
	readonly CancellationTokenSource _cts;   // cancels the output pump and any outstanding wait on dispose
	readonly CancellationToken _disposeToken;
	readonly object _lifecycleLock = new object();
	TaskCompletionSource? _waitsCompleted;
	Task? _disposeTask;
	int _activeWaits;
	int _disposed;

	public ContainedProcessHandle(ManagedProcessGroup group, ManagedProcess process, Task pump, CancellationTokenSource cts, Task? processExit = null)
	{
		_group = group;
		_process = process;
		_processExit = processExit ?? process.WaitForExitAsync(CancellationToken.None);
		_pump = pump;
		_cts = cts;
		_disposeToken = cts.Token;
	}

	public async Task<int> WaitForExitAsync(CancellationToken ct)
	{
		lock (_lifecycleLock)
		{
			if (_disposed != 0)
			{
				throw new OperationCanceledException(_disposeToken);
			}
			if (_activeWaits++ == 0)
			{
				_waitsCompleted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			}
		}

		try
		{
			using CancellationTokenSource linked = CancellationTokenSource.CreateLinkedTokenSource(ct, _disposeToken);
			await _processExit.WaitAsync(linked.Token).ConfigureAwait(false);
			await _pump.WaitAsync(linked.Token).ConfigureAwait(false);   // all output delivered before the exit code is surfaced
			return _process.ExitCode;
		}
		finally
		{
			lock (_lifecycleLock)
			{
				if (--_activeWaits == 0)
				{
					_waitsCompleted!.TrySetResult();
				}
			}
		}
	}

	public ValueTask DisposeAsync()
	{
		lock (_lifecycleLock)
		{
			if (_disposeTask != null)
			{
				return new ValueTask(_disposeTask);
			}

			_disposed = 1;
			Task waitsCompleted = _activeWaits == 0 ? Task.CompletedTask : _waitsCompleted!.Task;
			_disposeTask = DisposeCoreAsync(waitsCompleted);
			return new ValueTask(_disposeTask);
		}
	}

	async Task DisposeCoreAsync(Task waitsCompleted)
	{
		await _cts.CancelAsync().ConfigureAwait(false);
		// Offload the synchronous terminate-and-wait so it cannot block a UI-thread continuation.
		await Task.Run(() =>
		{
			_process.Kill();
			_group.Dispose();
		}).ConfigureAwait(false);
		await waitsCompleted.ConfigureAwait(false);
		await _processExit.ConfigureAwait(false);
		await Task.Run(_process.Dispose).ConfigureAwait(false);

		try
		{
			await _pump.ConfigureAwait(false);
		}
		catch
		{
			// The pump faults when the streams tear down mid-read; teardown is best-effort.
		}

		_cts.Dispose();
	}
}
