// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;

namespace UnrealToolbox;

/// <summary>
/// Handle for a non-contained awaitable launch (<see cref="CapturedLaunch"/>, <see cref="ElevatedLaunch"/>):
/// awaited for an exit code, with any captured output delivered before the exit code is returned. Disposal
/// releases host-side resources only — it does not kill the process (non-contained). Idempotent; disposing
/// while a wait is outstanding completes that wait as cancelled rather than throwing.
/// </summary>
sealed class BclAwaitableProcessHandle : IAwaitableProcessHandle
{
	readonly Process _process;
	readonly Task? _pump;
	readonly Func<Task>? _stopPump;
	readonly CancellationTokenSource _disposeCts = new CancellationTokenSource();
	readonly CancellationToken _disposeToken;
	readonly object _lifecycleLock = new object();
	TaskCompletionSource? _waitsCompleted;
	Task? _disposeTask;
	int _activeWaits;
	int _disposed;

	/// <param name="process">The running process owned by this handle.</param>
	/// <param name="pump">Completes when all redirected output has been delivered; null when nothing is captured.</param>
	/// <param name="stopPump">Stops new output delivery and completes after any in-flight delivery; null when nothing is captured.</param>
	public BclAwaitableProcessHandle(Process process, Task? pump, Func<Task>? stopPump = null)
	{
		_process = process;
		_pump = pump;
		_stopPump = stopPump;
		_disposeToken = _disposeCts.Token;
	}

	public async Task<int> WaitForExitAsync(CancellationToken ct)
	{
		lock (_lifecycleLock)
		{
			if (_disposed != 0)
			{
				throw new ObjectDisposedException(nameof(BclAwaitableProcessHandle));
			}
			if (_activeWaits++ == 0)
			{
				_waitsCompleted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			}
		}

		try
		{
			using CancellationTokenSource linked = CancellationTokenSource.CreateLinkedTokenSource(ct, _disposeToken);
			await _process.WaitForExitAsync(linked.Token).ConfigureAwait(false);
			if (_pump != null)
			{
				// Join the output pump so a caller that has observed the exit code has observed all output.
				await _pump.WaitAsync(linked.Token).ConfigureAwait(false);
			}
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
		await _disposeCts.CancelAsync().ConfigureAwait(false);
		await waitsCompleted.ConfigureAwait(false);
		Task? pumpStopped = _stopPump?.Invoke();
		_process.Dispose();
		if (pumpStopped != null)
		{
			await pumpStopped.ConfigureAwait(false);
			try
			{
				await _pump!.ConfigureAwait(false);
			}
			catch
			{
				// Output failure is reported by WaitForExitAsync. Disposal only waits for delivery to stop.
			}
		}
		_disposeCts.Dispose();
	}
}
