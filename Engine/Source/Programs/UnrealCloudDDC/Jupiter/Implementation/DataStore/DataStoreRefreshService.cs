// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.DataStore;

/// <summary>One coalesced refresh. Disposal releases the partition reservation, including after cancellation.</summary>
internal interface IDataStoreRefreshWork : IDisposable
{
	TableType Type { get; }
	Task ExecuteAsync(CancellationToken cancellationToken);
	void Abandon() { }
}

/// <summary>
/// Owns read refreshes until completion. The backlog is deliberately unbounded; concurrency is bounded and
/// partitions coalesce reads of the same key. Request cancellation never cancels accepted work.
/// </summary>
public sealed class DataStoreRefreshService : IHostedService, IAsyncDisposable
{
	private sealed class Pending(IDataStoreRefreshWork work)
	{
		public IDataStoreRefreshWork Work { get; } = work;
		public long Started { get; } = Stopwatch.GetTimestamp();
		public int Attempts { get; set; }
		public LinkedListNode<Pending>? Node { get; set; }
	}

	private readonly Lock _sync = new();
	private readonly Channel<Pending> _ready = Channel.CreateUnbounded<Pending>(new UnboundedChannelOptions { AllowSynchronousContinuations = false });
	// Admission order makes the oldest-age metric O(1), even during a large backlog.
	private readonly LinkedList<Pending> _pending = new();
	private readonly CancellationTokenSource _abort = new();
	private readonly AsyncLocal<bool> _executing = new();
	private readonly ILogger<DataStoreRefreshService> _logger;
	private readonly int _concurrency;
	private readonly int _maxAttempts;
	private readonly Meter _meter = new(DataStoreTelemetry.Name);
	private readonly Counter<long> _failures;
	private readonly Counter<long> _retries;
	private readonly UpDownCounter<long> _rejected;
	private readonly UpDownCounter<long> _abandoned;
	private readonly Histogram<double> _completionLatency;
	private readonly Histogram<double> _attemptDuration;
	private TaskCompletionSource _idle = CompletedSource();
	private Task[] _workers = Array.Empty<Task>();
	private Task? _stopTask;
	private bool _accepting = true;
	private long _active;
	private int _disposed;

	public DataStoreRefreshService(IOptionsMonitor<DataStoreSettings> settings, ILogger<DataStoreRefreshService> logger)
	{
		_logger = logger;
		_concurrency = Math.Max(1, settings.CurrentValue.BackgroundRefreshConcurrency);
		_maxAttempts = Math.Max(1, settings.CurrentValue.BackgroundRefreshMaxAttempts);
		_meter.CreateObservableGauge("datastore.refresh.pending", () => PendingCount);
		_meter.CreateObservableGauge("datastore.refresh.oldest_age", OldestAgeSeconds, unit: "s");
		_meter.CreateObservableGauge("datastore.refresh.active", () => Interlocked.Read(ref _active));
		_failures = _meter.CreateCounter<long>("datastore.refresh.failures");
		_retries = _meter.CreateCounter<long>("datastore.refresh.retries");
		_rejected = _meter.CreateUpDownCounter<long>("datastore.refresh.rejected");
		_abandoned = _meter.CreateUpDownCounter<long>("datastore.refresh.abandoned");
		_completionLatency = _meter.CreateHistogram<double>("datastore.refresh.completion_latency", unit: "ms");
		_attemptDuration = _meter.CreateHistogram<double>("datastore.refresh.attempt_duration", unit: "ms");
	}

	internal Func<int, TimeSpan> RetryDelay { get; set; } = attempt =>
		TimeSpan.FromSeconds(Math.Min(60.0, Math.Pow(2, Math.Min(attempt - 1, 6)) * (1.0 + Random.Shared.NextDouble() * 0.25)));

	internal Func<TimeSpan, CancellationToken, Task> DelayAsync { get; set; } = Task.Delay;

	internal bool IsExecuting => _executing.Value;
	internal Task IdleTask
	{
		get
		{
			lock (_sync)
			{
				return _idle.Task;
			}
		}
	}

	internal int PendingCount
	{
		get
		{
			lock (_sync)
			{
				return _pending.Count;
			}
		}
	}

	private double OldestAgeSeconds()
	{
		lock (_sync)
		{
			return _pending.First == null ? 0 : Stopwatch.GetElapsedTime(_pending.First.Value.Started).TotalSeconds;
		}
	}

	private static TaskCompletionSource CompletedSource()
	{
		TaskCompletionSource source = new(TaskCreationOptions.RunContinuationsAsynchronously);
		source.SetResult();
		return source;
	}

	/// <summary>On success ownership transfers to this service. A rejected item remains owned by its caller.</summary>
	internal bool TryEnqueue(IDataStoreRefreshWork work)
	{
		lock (_sync)
		{
			// Reads made by an accepted ref refresh may discover more maintenance work during drain.
			if ((!_accepting && !_executing.Value) || _abort.IsCancellationRequested)
			{
				_rejected.Add(1);
				_logger.LogWarning("DataStore refresh admission stopped; returning the read without refreshing {Work}", work);
				return false;
			}
			Pending pending = new(work);
			if (_pending.Count == 0)
			{
				_idle = new(TaskCreationOptions.RunContinuationsAsynchronously);
			}
			pending.Node = _pending.AddLast(pending);
			if (!_ready.Writer.TryWrite(pending))
			{
				_pending.Remove(pending.Node!);
				if (_pending.Count == 0)
				{
					_idle.TrySetResult();
				}
				_rejected.Add(1);
				_logger.LogWarning("DataStore refresh queue closed; returning the read without refreshing {Work}", work);
				return false;
			}
			return true;
		}
	}

	public Task StartAsync(CancellationToken cancellationToken)
	{
		lock (_sync)
		{
			if (_workers.Length == 0 && _stopTask == null)
			{
				_workers = new Task[_concurrency];
				for (int i = 0; i < _workers.Length; i++)
				{
					// Even a completely synchronous filesystem append must execute off the request thread.
					_workers[i] = Task.Run(RunAsync, CancellationToken.None);
				}
			}
		}
		return Task.CompletedTask;
	}

	private async Task RunAsync()
	{
		await foreach (Pending pending in _ready.Reader.ReadAllAsync())
		{
			if (_abort.IsCancellationRequested)
			{
				Complete(pending);
				continue;
			}
			bool retry = false;
			string outcome = "success";
			long attemptStarted = Stopwatch.GetTimestamp();
			Interlocked.Increment(ref _active);
			_executing.Value = true;
			try
			{
				pending.Attempts++;
				await pending.Work.ExecuteAsync(_abort.Token);
				_completionLatency.Record(Stopwatch.GetElapsedTime(pending.Started).TotalMilliseconds,
					new KeyValuePair<string, object?>("datastore.table_type", pending.Work.Type.ToString()));
			}
			catch (OperationCanceledException) when (_abort.IsCancellationRequested)
			{
				outcome = "cancelled";
				// The shutdown deadline expired. DrainAsync reports how much work was unfinished.
			}
			catch (Exception exception)
			{
				outcome = "failure";
				retry = !_abort.IsCancellationRequested && pending.Attempts < _maxAttempts;
				_failures.Add(1);
				if (retry)
				{
					_logger.LogError(exception, "DataStore refresh failed for {Work} on attempt {Attempt}; pending work will retry", pending.Work, pending.Attempts);
				}
				else if (!_abort.IsCancellationRequested)
				{
					pending.Work.Abandon();
					_abandoned.Add(1);
					_logger.LogError(exception, "DataStore refresh exhausted {Attempts} attempts for {Work}; releasing the partition reservation, a later read may retry", pending.Attempts, pending.Work);
				}
			}
			finally
			{
				_attemptDuration.Record(Stopwatch.GetElapsedTime(attemptStarted).TotalMilliseconds,
					new KeyValuePair<string, object?>("datastore.table_type", pending.Work.Type.ToString()),
					new KeyValuePair<string, object?>("outcome", outcome));
				_executing.Value = false;
				Interlocked.Decrement(ref _active);
			}
			if (retry)
			{
				// RetryAsync owns this reservation until it requeues or completes it. It catches its own errors;
				// the reservation remains in _pending, so drain includes the backoff without occupying a worker.
				_ = RetryAsync(pending);
			}
			else
			{
				Complete(pending);
			}
		}
	}

	private async Task RetryAsync(Pending pending)
	{
		try
		{
			await DelayAsync(RetryDelay(pending.Attempts), _abort.Token);
			if (_ready.Writer.TryWrite(pending))
			{
				_retries.Add(1);
				return;
			}
		}
		catch (OperationCanceledException) when (_abort.IsCancellationRequested)
		{
		}
		catch (Exception exception)
		{
			_logger.LogCritical(exception, "DataStore refresh retry scheduler failed for {Work}", pending.Work);
		}
		Complete(pending);
	}

	private void Complete(Pending pending)
	{
		// Release the partition reservation before publishing idle. Do not hold the coordinator lock
		// while acquiring a partition's publication lock.
		pending.Work.Dispose();
		lock (_sync)
		{
			_pending.Remove(pending.Node!);
			if (_pending.Count == 0)
			{
				_idle.TrySetResult();
			}
		}
	}

	/// <summary>
	/// Stops external admission and waits for accepted work, including descendants and retries. The deadline
	/// cancels queued work and retries; executing callbacks are still joined before the caller can flush logs.
	/// </summary>
	public async Task DrainAsync(CancellationToken cancellationToken)
	{
		// Drain is also called directly by the log service, so it cannot rely on the hosted-service start order.
		await StartAsync(CancellationToken.None);
		Task idle;
		lock (_sync)
		{
			_accepting = false;
			idle = _idle.Task;
		}
		try
		{
			await idle.WaitAsync(cancellationToken);
		}
		catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
		{
			_logger.LogError("DataStore shutdown deadline expired with {PendingRefreshes} unfinished refreshes", PendingCount);
			try
			{
				await _abort.CancelAsync();
			}
			finally
			{
				// Cancellation is not completion: ref callbacks and log appends can ignore the token.
				// Keep ownership until they finish, including any logs they create, before the final flush.
				await idle;
			}
			throw;
		}
	}

	public Task StopAsync(CancellationToken cancellationToken)
	{
		lock (_sync)
		{
			return _stopTask ??= StopCoreAsync(cancellationToken);
		}
	}

	private async Task StopCoreAsync(CancellationToken cancellationToken)
	{
		await StartAsync(CancellationToken.None);
		try
		{
			await DrainAsync(cancellationToken);
		}
		finally
		{
			_ready.Writer.TryComplete();
		}
		await Task.WhenAll(_workers).WaitAsync(cancellationToken);
	}

	public async ValueTask DisposeAsync()
	{
		if (Interlocked.Exchange(ref _disposed, 1) != 0)
		{
			return;
		}
		try
		{
			await StopAsync(CancellationToken.None);
		}
		catch (OperationCanceledException)
		{
			// Do not replay a cached shutdown cancellation out of provider disposal. The finally still joins all work.
		}
		finally
		{
			await _abort.CancelAsync();
			_ready.Writer.TryComplete();
			await Task.WhenAll(_workers);
			await _idle.Task; // includes retry delays that were cancelled while no worker owned the item
			_abort.Dispose();
			_meter.Dispose();
		}
	}
}
