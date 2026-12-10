// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Immutable;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Retains a journey's output and structured progress. Public observers receive the latest full snapshot through
/// one bounded delivery slot. Trusted internal adapters can subscribe inline to copy or buffer bounded work.
/// </summary>
sealed class OutputStore
{
	readonly object _gate = new object();
	readonly OnboardProgress _progress = new OnboardProgress();
	readonly ILogger _logger;
	ImmutableList<OutputLine> _lines;
	ImmutableArray<Subscription> _subscribers = ImmutableArray<Subscription>.Empty;
	ImmutableArray<Action> _idleWaiters = ImmutableArray<Action>.Empty;

	public OutputStore(IReadOnlyList<OutputLine> initial, ILogger? logger = null)
	{
		_logger = logger ?? NullLogger.Instance;
		_lines = ImmutableList.CreateRange(initial);
		for (int index = 0; index < initial.Count; index++)
		{
			_progress.Append(initial[index], index);
		}
	}

	public OnboardProgressSnapshot Progress
	{
		get
		{
			lock (_gate)
			{
				return _progress.Snapshot;
			}
		}
	}

	public IReadOnlyList<OutputLine> Snapshot
	{
		get
		{
			lock (_gate)
			{
				return _lines;
			}
		}
	}

	/// <summary>Disposal stops pending delivery. An active callback finishes before the store becomes idle.</summary>
	public IDisposable Subscribe(Action<IReadOnlyList<OutputLine>> onSnapshot)
		=> Register((lines, _) => onSnapshot(lines), inline: false);

	public IDisposable SubscribeProgress(Action<OnboardProgressSnapshot> onSnapshot)
		=> Register((_, progress) => onSnapshot(progress), inline: false);

	/// <summary>Runs bounded trusted adapter work under the store lock, including the initial snapshot.</summary>
	internal IDisposable SubscribeInline(Action<IReadOnlyList<OutputLine>> onSnapshot)
		=> Register((lines, _) => onSnapshot(lines), inline: true);

	internal IDisposable SubscribeProgressInline(Action<OnboardProgressSnapshot> onSnapshot)
		=> Register((_, progress) => onSnapshot(progress), inline: true);

	IDisposable Register(Action<IReadOnlyList<OutputLine>, OnboardProgressSnapshot> deliver, bool inline)
	{
		Subscription subscription = new Subscription(this, deliver, inline);
		lock (_gate)
		{
			_subscribers = _subscribers.Add(subscription);
			subscription.Post(_lines, _progress.Snapshot);
		}
		return subscription;
	}

	public void Publish(OutputLine line)
	{
		lock (_gate)
		{
			_lines = _lines.Add(line);
			_progress.Append(line, _lines.Count - 1);
			foreach (Subscription subscriber in _subscribers)
			{
				subscriber.Post(_lines, _progress.Snapshot);
			}
		}
	}

	/// <summary>Schedules an isolated callback once no subscriptions remain.</summary>
	public void WhenIdle(Action onIdle)
		=> WhenIdleInline(() => _ = Task.Run(() => Invoke(onIdle)));

	/// <summary>Runs an internal owner callback outside the store lock, once the last reader releases.</summary>
	internal void WhenIdleInline(Action onIdle)
	{
		bool idle;
		lock (_gate)
		{
			idle = _subscribers.IsEmpty;
			if (!idle)
			{
				_idleWaiters = _idleWaiters.Add(onIdle);
			}
		}
		if (idle)
		{
			Invoke(onIdle);
		}
	}

	void Invoke(Action action)
	{
		try
		{
			action();
		}
		catch (Exception ex)
		{
			_logger.LogWarning(ex, "An Onboard output observer failed.");
		}
	}

	void Unsubscribe(Subscription subscription)
	{
		ImmutableArray<Action> waiting = ImmutableArray<Action>.Empty;
		lock (_gate)
		{
			ImmutableArray<Subscription> remaining = _subscribers.Remove(subscription);
			if (remaining.IsEmpty && !_subscribers.IsEmpty)
			{
				waiting = _idleWaiters;
				_idleWaiters = ImmutableArray<Action>.Empty;
			}
			_subscribers = remaining;
		}
		foreach (Action onIdle in waiting)
		{
			Invoke(onIdle);
		}
	}

	// A full snapshot lets coalescing preserve every output line while pending delivery stays constant in size.
	sealed class Subscription : IDisposable
	{
		readonly OutputStore _store;
		readonly Action<IReadOnlyList<OutputLine>, OnboardProgressSnapshot> _deliver;
		readonly bool _inline;
		readonly object _gate = new object();
		IReadOnlyList<OutputLine>? _latest;
		OnboardProgressSnapshot? _progress;
		bool _delivering;
		bool _disposed;

		public Subscription(OutputStore store, Action<IReadOnlyList<OutputLine>, OnboardProgressSnapshot> deliver, bool inline)
		{
			_store = store;
			_deliver = deliver;
			_inline = inline;
		}

		public void Post(IReadOnlyList<OutputLine> lines, OnboardProgressSnapshot progress)
		{
			if (_inline)
			{
				_store.Invoke(() => _deliver(lines, progress));
				return;
			}
			lock (_gate)
			{
				if (_disposed)
				{
					return;
				}
				_latest = lines;
				_progress = progress;
				if (!_delivering)
				{
					_delivering = true;
					_ = Task.Run(Deliver);
				}
			}
		}

		void Deliver()
		{
			bool unsubscribe;
			while (true)
			{
				IReadOnlyList<OutputLine> lines;
				OnboardProgressSnapshot progress;
				lock (_gate)
				{
					if (_disposed || _latest == null || _progress == null)
					{
						_delivering = false;
						unsubscribe = _disposed;
						break;
					}
					lines = _latest;
					progress = _progress;
					_latest = null;
					_progress = null;
				}
				_store.Invoke(() => _deliver(lines, progress));
			}
			if (unsubscribe)
			{
				_store.Unsubscribe(this);
			}
		}

		public void Dispose()
		{
			bool delivering;
			lock (_gate)
			{
				if (_disposed)
				{
					return;
				}
				_disposed = true;
				_latest = null;
				_progress = null;
				delivering = _delivering;
			}
			if (!delivering)
			{
				_store.Unsubscribe(this);
			}
		}
	}
}
