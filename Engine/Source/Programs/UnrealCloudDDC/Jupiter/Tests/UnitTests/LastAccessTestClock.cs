// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.Tests.Unit
{
	internal sealed class LastAccessTestClock : TimeProvider
	{
		private readonly object _lock = new object();
		private readonly List<TestTimer> _timers = new List<TestTimer>();
		private long _ticks;
		public TimeSpan UtcOffset { get; set; }
		public override long TimestampFrequency => TimeSpan.TicksPerSecond;
		public override long GetTimestamp() => Interlocked.Read(ref _ticks);
		public override DateTimeOffset GetUtcNow() => DateTimeOffset.UnixEpoch.AddTicks(GetTimestamp()).Add(UtcOffset);
		public int TimerCount
		{
			get
			{
				lock (_lock)
				{
					return _timers.Count;
				}
			}
		}

		public void Advance(TimeSpan elapsed)
		{
			Interlocked.Add(ref _ticks, elapsed.Ticks);
			List<TestTimer> due = new List<TestTimer>();
			lock (_lock)
			{
				foreach (TestTimer timer in _timers)
				{
					if (timer.Due <= GetTimestamp())
					{
						due.Add(timer);
						timer.Due = long.MaxValue;
					}
				}
			}
			foreach (TestTimer timer in due)
			{
				timer.Callback(timer.State);
			}
		}

		public override ITimer CreateTimer(TimerCallback callback, object? state, TimeSpan dueTime, TimeSpan period)
		{
			TestTimer timer = new TestTimer(this, callback, state);
			timer.Change(dueTime, period);
			return timer;
		}

		private sealed class TestTimer : ITimer
		{
			private readonly LastAccessTestClock _clock;
			private bool _disposed;
			public TimerCallback Callback { get; }
			public object? State { get; }
			public long Due { get; set; }

			public TestTimer(LastAccessTestClock clock, TimerCallback callback, object? state)
			{
				_clock = clock;
				Callback = callback;
				State = state;
			}

			public bool Change(TimeSpan dueTime, TimeSpan period)
			{
				if (period != Timeout.InfiniteTimeSpan)
				{
					throw new NotSupportedException("Only one-shot timers are needed by last-access tests.");
				}
				lock (_clock._lock)
				{
					if (_disposed)
					{
						return false;
					}
					Due = dueTime == Timeout.InfiniteTimeSpan ? long.MaxValue : _clock.GetTimestamp() + dueTime.Ticks;
					if (!_clock._timers.Contains(this))
					{
						_clock._timers.Add(this);
					}
					return true;
				}
			}

			public void Dispose()
			{
				lock (_clock._lock)
				{
					_disposed = true;
					_clock._timers.Remove(this);
				}
			}

			public ValueTask DisposeAsync()
			{
				Dispose();
				return ValueTask.CompletedTask;
			}
		}
	}
}
