// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Threading;

namespace Jupiter.DataStore;

/// <summary>
/// Reader handoff coordination for one Block maintenance writer. Readers register before acquiring the store
/// lock and leave after capturing their value, before copying payload. A handoff waits for a finite cohort;
/// later arrivals join the other cohort. No store lock may be held while waiting here.
/// </summary>
internal sealed class BlockReaderHandoff
{
	// Monitor.Wait needs an object monitor, distinct from the store's System.Threading.Lock.
	private static readonly Counter<long> s_handoffCount = DataStoreTelemetry.Meter.CreateCounter<long>("datastore.block.handoff.count");
	private static readonly Counter<long> s_readerCount = DataStoreTelemetry.Meter.CreateCounter<long>("datastore.block.handoff.readers");
	private static readonly Histogram<double> s_wait = DataStoreTelemetry.Meter.CreateHistogram<double>("datastore.block.handoff.wait", "s");
	internal string Table { get; init; } = "standalone";
	private readonly object _gate = new();
	private readonly int[] _readers = new int[2];
	private int _active;
	private bool _pendingHandoff;
	private long _handoffs, _handedOffReaders;

	// Tests only signal an event here; invoked with the coordinator monitor held, immediately before Wait.
	internal Action? BeforeWait { get; set; }

	public bool HasPendingHandoff
	{
		get
		{
			lock (_gate)
			{
				return _pendingHandoff;
			}
		}
	}

	public int Enter()
	{
		lock (_gate)
		{
			_readers[_active] = checked(_readers[_active] + 1);
			return _active;
		}
	}

	public void Exit(int cohort)
	{
		lock (_gate)
		{
			Debug.Assert(_readers[cohort] > 0);
			if (--_readers[cohort] == 0)
			{
				Monitor.PulseAll(_gate);
			}
		}
	}

	public (long Handoffs, long Readers, int Pending) GetStatistics()
	{
		lock (_gate)
		{
			return (_handoffs, _handedOffReaders, _readers[0] + _readers[1]);
		}
	}

	public void Wait(CancellationToken token) => TryWait(Timeout.InfiniteTimeSpan, token);

	/// <summary>Returns false only for a timed-out reader cohort; cancellation still throws.</summary>
	public bool TryWait(TimeSpan timeout, CancellationToken token)
	{
		if (timeout < TimeSpan.Zero && timeout != Timeout.InfiniteTimeSpan)
		{
			throw new ArgumentOutOfRangeException(nameof(timeout));
		}
		long started = Stopwatch.GetTimestamp();
		int handedOff = 0;
		bool waited = false;
		// Dispose outside the monitor: a running cancellation callback may itself be acquiring it.
		using CancellationTokenRegistration registration = token.UnsafeRegister(static state =>
		{
			lock (state!)
			{
				Monitor.PulseAll(state!);
			}
		}, _gate);
		try
		{
			lock (_gate)
			{
				token.ThrowIfCancellationRequested();
				// Drain an interrupted inactive cohort before reusing it.
				int inactive = 1 - _active;
				if (!WaitForCohort(inactive, started, timeout, ref waited, token))
				{
					return false;
				}
				int cohort = _active;
				int count = _readers[cohort];
				if (count != 0)
				{
					_pendingHandoff = true;
					_active = inactive;
					_handoffs++;
					_handedOffReaders += count;
					handedOff = count;
					if (!WaitForCohort(cohort, started, timeout, ref waited, token))
					{
						return false;
					}
				}
				token.ThrowIfCancellationRequested();
				_pendingHandoff = false;
				return true;
			}
		}
		finally
		{
			// Listener callbacks run outside both the store lock and the cohort monitor.
			KeyValuePair<string, object?> table = new("datastore.table_type", Table);
			if (handedOff != 0)
			{
				s_handoffCount.Add(1, table);
				s_readerCount.Add(handedOff, table);
			}
			if (waited)
			{
				s_wait.Record(Stopwatch.GetElapsedTime(started).TotalSeconds, table);
			}
		}
	}

	private bool WaitForCohort(int cohort, long started, TimeSpan timeout, ref bool waited, CancellationToken token)
	{
		while (_readers[cohort] != 0)
		{
			token.ThrowIfCancellationRequested();
			TimeSpan remaining = timeout == Timeout.InfiniteTimeSpan ? timeout : timeout - Stopwatch.GetElapsedTime(started);
			if (timeout != Timeout.InfiniteTimeSpan && remaining <= TimeSpan.Zero)
			{
				return false;
			}
			BeforeWait?.Invoke();
			waited = true;
			Monitor.Wait(_gate, remaining == Timeout.InfiniteTimeSpan ? Timeout.Infinite : (int)Math.Min(int.MaxValue, Math.Ceiling(remaining.TotalMilliseconds)));
		}
		return true;
	}
}
