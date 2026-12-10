// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.DataStore;

/// <summary>Excludes overlapping sweeps, joins direct callers on stop, and owns scheduler telemetry.</summary>
internal sealed class DataStoreSweep : IDisposable
{
	private readonly object _lock = new();
	private readonly CancellationTokenSource _stopping = new();
	private readonly Meter _meter = new(DataStoreTelemetry.Name);
	private readonly Histogram<double> _duration;
	private readonly Histogram<double> _startGap;
	private TaskCompletionSource? _active;
	private bool _stopped;
	private long _baseline;
	private long _lastStart;

	public DataStoreSweep(string name)
	{
		_duration = _meter.CreateHistogram<double>(name + ".duration", "ms");
		_startGap = _meter.CreateHistogram<double>(name + ".start_gap", "s");
		_meter.CreateObservableGauge(name + ".age", ObserveAge, "s", "Seconds since the current or most recent sweep began; not pending mutation age.");
	}

	public CancellationToken StoppingToken => _stopping.Token;

	public void Start() => Interlocked.CompareExchange(ref _baseline, Stopwatch.GetTimestamp(), 0);

	public bool TryBegin()
	{
		lock (_lock)
		{
			if (_stopped || _active != null)
			{
				return false;
			}
			_active = new(TaskCreationOptions.RunContinuationsAsynchronously);
			long now = Stopwatch.GetTimestamp();
			long previous = Interlocked.Exchange(ref _lastStart, now);
			if (previous != 0)
			{
				_startGap.Record(Stopwatch.GetElapsedTime(previous, now).TotalSeconds);
			}
			return true;
		}
	}

	public void End(string outcome)
	{
		_duration.Record(Stopwatch.GetElapsedTime(Interlocked.Read(ref _lastStart)).TotalMilliseconds, new KeyValuePair<string, object?>("outcome", outcome));
		lock (_lock)
		{
			_active?.SetResult();
			_active = null;
		}
	}

	public async Task StopAsync()
	{
		Task active;
		lock (_lock)
		{
			_stopped = true;
			active = _active?.Task ?? Task.CompletedTask;
		}
		await _stopping.CancelAsync();
		await active;
	}

	private IEnumerable<Measurement<double>> ObserveAge()
	{
		long timestamp = Interlocked.Read(ref _lastStart);
		if (timestamp == 0)
		{
			timestamp = Interlocked.Read(ref _baseline);
		}
		if (timestamp != 0)
		{
			yield return new Measurement<double>(Stopwatch.GetElapsedTime(timestamp).TotalSeconds);
		}
	}

	public void Dispose()
	{
		_meter.Dispose();
		_stopping.Dispose();
	}
}

internal static class DataStoreFlush
{
	private static readonly Counter<long> s_attempts = DataStoreTelemetry.Meter.CreateCounter<long>("datastore.flush.log_attempts",
		description: "Flush calls by trigger and outcome. A returned call may be empty or lose the distributed lock; it does not confirm upload.");

	public static async Task FlushAsync(IDataStoreTableLog log, string trigger)
	{
		string outcome = "failed";
		try
		{
			await log.FlushAsync();
			outcome = "returned";
		}
		finally
		{
			s_attempts.Add(1, new TagList { { "trigger", trigger }, { "outcome", outcome } });
		}
	}
}
