// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>Retains underlying work until cleanup finishes, independently of a caller's cancelled wait.</summary>
sealed class OnboardWorkLifetime : IAsyncDisposable
{
	readonly object _gate = new object();
	readonly Dictionary<Task, CancellationTokenSource> _tasks = new Dictionary<Task, CancellationTokenSource>();
	readonly ILogger _logger;
	bool _stopping;
	Task? _stopTask;

	public OnboardWorkLifetime(ILogger logger) => _logger = logger;

	public Task<T> RunAsync<T>(Func<CancellationToken, Task<T>> operation, CancellationToken ct)
		=> RunRetainedAsync(operation, ct).WaitAsync(ct);

	/// <summary>Accepted execution awaits cleanup even when its token cancels.</summary>
	public Task<T> RunRetainedAsync<T>(Func<CancellationToken, Task<T>> operation, CancellationToken ct)
	{
		if (ct.IsCancellationRequested)
		{
			return Task.FromCanceled<T>(ct);
		}
		lock (_gate)
		{
			if (_stopping)
			{
				return Task.FromException<T>(new ObjectDisposedException(nameof(OnboardWorkLifetime)));
			}
			CancellationTokenSource linked = CancellationTokenSource.CreateLinkedTokenSource(ct);
			Task<T> task = Task.Run(async () =>
			{
				linked.Token.ThrowIfCancellationRequested();
				return await operation(linked.Token);
			});
			_tasks.Add(task, linked);
			_ = ObserveAsync(task, linked);
			return task;
		}
	}

	public Task RunAsync(Func<CancellationToken, Task> operation, CancellationToken ct)
		=> RunAsync(async token =>
		{
			await operation(token);
			return true;
		}, ct);

	async Task ObserveAsync(Task task, CancellationTokenSource cancellation)
	{
		try
		{
			await task.ConfigureAwait(false);
		}
		catch (OperationCanceledException)
		{
			// Cancellation remains visible to the caller. The underlying work has now finished cleanup.
		}
		catch (Exception ex)
		{
			_logger.LogDebug(ex, "Owned Onboard work failed.");
		}
		finally
		{
			lock (_gate)
			{
				if (!_stopping)
				{
					_tasks.Remove(task);
					cancellation.Dispose();
				}
			}
		}
	}

	public Task StopAsync()
	{
		lock (_gate)
		{
			if (_stopTask == null)
			{
				_stopping = true;
				Task[] cancellations = _tasks.Values.Select(cancellation => cancellation.CancelAsync()).ToArray();
				_stopTask = Task.Run(() => StopCoreAsync(cancellations));
			}
			return _stopTask;
		}
	}

	async Task StopCoreAsync(Task[] cancellations)
	{
		try
		{
			await Task.WhenAll(cancellations);
		}
		catch (Exception ex)
		{
			_logger.LogWarning(ex, "An Onboard cancellation callback failed.");
		}
		Task[] tasks;
		lock (_gate)
		{
			tasks = _tasks.Keys.ToArray();
		}
		try
		{
			await Task.WhenAll(tasks);
		}
		catch (OperationCanceledException)
		{
			// Task.WhenAll has awaited every operation, including operations with late cleanup.
		}
		catch (Exception ex)
		{
			_logger.LogDebug(ex, "Onboard work finished with a failure during shutdown.");
		}
		lock (_gate)
		{
			foreach (CancellationTokenSource cancellation in _tasks.Values)
			{
				cancellation.Dispose();
			}
			_tasks.Clear();
		}
	}

	public ValueTask DisposeAsync() => new ValueTask(StopAsync());
}
