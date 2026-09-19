// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Immutable;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A journey's output, as a store: one producer publishes lines into it and any number of subscribers read them, each
/// handed the whole of the output so far rather than a fragment of it. <see cref="Subscribe"/> delivers the current
/// snapshot synchronously and registers for every later one in a single step under the same lock
/// <see cref="Publish"/> takes, so a line published while a subscriber is registering reaches it exactly once —
/// there is no read-then-subscribe window to lose or duplicate a line in.
/// <para>
/// The lock guards an in-memory list and nothing else — no file access, no domain type it does not own — so it is held
/// briefly and cannot block on anything outside this type. A subscriber's callback runs <b>while the lock is held</b>,
/// which serializes it with every other publish and subscribe: a callback must do bounded, non-blocking work — copy
/// what it needs, buffer it, or post it to a dispatcher — and must never wait on another thread or re-enter this
/// store.
/// </para>
/// <para>
/// <see cref="WhenIdle"/> is how an owner holding the store's lines in memory learns nothing is reading them any more.
/// It is one step under the same lock — "is anything reading, and if so tell me when it stops" — so an owner cannot
/// read a count and lose the last reader before it registers. The handler runs outside the lock, so it is not bound by
/// the callback rules above.
/// </para>
/// </summary>
sealed class OutputStore
{
	readonly object _gate = new object();
	readonly OnboardProgress _progress = new OnboardProgress();

	// The lines published so far, as one immutable value: a subscriber is handed this reference itself, so delivering
	// the whole snapshot on every line costs an append rather than a copy of the output so far. ImmutableList over a
	// List copied per publish: the copy is quadratic over a run that writes thousands of lines.
	ImmutableList<OutputLine> _lines;

	// Swapped rather than mutated, so the delivery walk below runs over a set that cannot change under it.
	ImmutableArray<Action<IReadOnlyList<OutputLine>>> _subscribers = ImmutableArray<Action<IReadOnlyList<OutputLine>>>.Empty;

	// Registered by WhenIdle while the store still has a subscriber, and taken — emptied, so each runs once — by the
	// release that leaves it with none.
	ImmutableArray<Action> _idleWaiters = ImmutableArray<Action>.Empty;

	/// <summary>
	/// A store holding <paramref name="initial"/> — empty for a journey that has yet to run, or the output a finished
	/// journey's log already carries, read by whoever built the journey (the domain reads no files itself).
	/// </summary>
	public OutputStore(IReadOnlyList<OutputLine> initial)
	{
		_lines = ImmutableList.CreateRange(initial);
		for (int index = 0; index < initial.Count; index++)
		{
			_progress.Append(initial[index], index);
		}
	}

	/// <summary>The immutable structured state derived from the output so far.</summary>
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

	/// <summary>
	/// Delivers current structured state synchronously and again on every raw line, under the same callback and
	/// lifetime rules as Subscribe. Dispose the handle when the consumer closes.
	/// </summary>
	public IDisposable SubscribeProgress(Action<OnboardProgressSnapshot> onSnapshot)
		=> Subscribe(_ => onSnapshot(_progress.Snapshot));

	/// <summary>The output so far, for a one-shot read that does not want the updates after it.</summary>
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

	/// <summary>
	/// Runs <paramref name="onIdle"/> once, when nothing is reading this store — immediately and synchronously if
	/// nothing is reading it already, otherwise on the thread that releases the last subscription. Exactly once: the
	/// test and the registration are one step under the lock <see cref="Subscribe"/> takes, so a subscription released
	/// while a caller is registering runs the handler on one side of it and not both. A store left idle and then read
	/// again does not re-run a handler that has already run; a caller wanting the next idle registers again.
	/// <para>
	/// The handler runs outside the lock, so it may do unbounded work — including releasing whatever owns this store.
	/// </para>
	/// </summary>
	public void WhenIdle(Action onIdle)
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
			onIdle();
		}
	}

	/// <summary>
	/// Appends a line and hands every subscriber the snapshot that now includes it. The producer's own thread runs the
	/// subscriber callbacks.
	/// </summary>
	public void Publish(OutputLine line)
	{
		lock (_gate)
		{
			_lines = _lines.Add(line);
			_progress.Append(line, _lines.Count - 1);
			foreach (Action<IReadOnlyList<OutputLine>> subscriber in _subscribers)
			{
				subscriber(_lines);
			}
		}
	}

	/// <summary>
	/// Registers <paramref name="onSnapshot"/> and invokes it once, synchronously, with the output so far — one step,
	/// so the subscriber's first snapshot and the updates after it partition the output with nothing lost between them.
	/// Dispose the returned handle to stop receiving snapshots.
	/// </summary>
	public IDisposable Subscribe(Action<IReadOnlyList<OutputLine>> onSnapshot)
	{
		lock (_gate)
		{
			_subscribers = _subscribers.Add(onSnapshot);
			onSnapshot(_lines);
		}
		return new Subscription(this, onSnapshot);
	}

	void Unsubscribe(Action<IReadOnlyList<OutputLine>> onSnapshot)
	{
		ImmutableArray<Action> waiting = ImmutableArray<Action>.Empty;
		lock (_gate)
		{
			ImmutableArray<Action<IReadOnlyList<OutputLine>>> remaining = _subscribers.Remove(onSnapshot);
			if (remaining.IsEmpty && !_subscribers.IsEmpty)
			{
				// Taken, not read: emptying the set under the same lock that fills it is what makes each handler run once,
				// whichever thread releases the last subscription.
				waiting = _idleWaiters;
				_idleWaiters = ImmutableArray<Action>.Empty;
			}
			_subscribers = remaining;
		}

		// Run outside the lock: a handler releases whatever holds this store, so it does unbounded work and must not be
		// able to re-enter the lock it was called under.
		foreach (Action onIdle in waiting)
		{
			onIdle();
		}
	}

	// A subscriber's registration, released by disposing it. Releasing takes the store's lock, so it never races a
	// delivery in flight: the callback has either already run for that line or will never run again.
	sealed class Subscription : IDisposable
	{
		readonly OutputStore _store;
		Action<IReadOnlyList<OutputLine>>? _onSnapshot;

		public Subscription(OutputStore store, Action<IReadOnlyList<OutputLine>> onSnapshot)
		{
			_store = store;
			_onSnapshot = onSnapshot;
		}

		public void Dispose()
		{
			// Cleared first so a second dispose cannot unregister a callback another subscription registered — two
			// subscriptions over the same method group hold equal delegates.
			Action<IReadOnlyList<OutputLine>>? onSnapshot = Interlocked.Exchange(ref _onSnapshot, null);
			if (onSnapshot != null)
			{
				_store.Unsubscribe(onSnapshot);
			}
		}
	}
}
