// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.ExceptionServices;
using System.Threading;
using System.Threading.Tasks;

namespace UnrealBuildBase
{
	/// <summary>
	/// Parallel2 is a collection of concurrent utilities designed for wall time throughput.
	/// Proven to reduce wall time in UBT when running lots of Parallel.ForEach etc.
	/// </summary>
	public static class Parallel2
	{
		/// <summary>
		/// Loops through elements in an enumerator and run them in parallel.
		/// There is a very important difference compared to normal Parallel.ForEach
		/// and that is that there is no "join" of scheduled tasks.
		/// This will make Parallel2.ForEach much faster when there are lots of queued tasks since it will not wait
		/// for scheduled tasks before exiting.
		/// Parallel2.ForEach is much more friendly to nesting lots of parallel foreach.
		/// </summary>
		/// <typeparam name="TSource"></typeparam>
		/// <param name="source">enumerator to iterate elements</param>
		/// <param name="body">action to execute on each element</param>
		/// <param name="helperCount">Helper count. -1 means it will use as many cores as needed</param>
		/// <param name="useTasks">Use tasks or threads</param>
		public static void ForEach<TSource>(IEnumerable<TSource> source, Action<TSource> body, int helperCount = -1, bool useTasks = true)
		{
			ArgumentOutOfRangeException.ThrowIfLessThan(helperCount, -1);

			// Indexable sources don't need the shared enumerator, so work can be claimed with a
			// lock-free Interlocked increment instead of a Monitor per element.  The Monitor path
			// convoys badly when workers outnumber cores and the lock holder gets descheduled.
			if (source is IReadOnlyList<TSource> list)
			{
				For(0, list.Count, index => body(list[index]), helperCount, useTasks);
				return;
			}

			using ManualResetEventSlim handle = new(initialState: false, spinCount: 20);

			ForEachContext<TSource> context = new() { _enumerator = source.GetEnumerator(), _handle = handle };

			void WorkerLoop()
			{
				int finished = 0;
				ExceptionDispatchInfo? exception = null;
				while (true)
				{
					context._lock.Enter();

					if (!context._done)
					{
						if (!context._enumerator.MoveNext())
						{
							context._done = true;
						}
					}

					context._finished += finished;

					if (context._done)
					{
						context._exception ??= exception;

						if (context._finished == context._count)
						{
							++context._finished; // Just to prevent another Set call
							context._handle.Set();
						}

						context._lock.Exit();
						break;
					}

					++context._count;

					TSource? c = context._enumerator.Current;

					context._lock.Exit();

					try
					{
						body(c);
					}
					catch (Exception ex)
					{
						exception ??= ExceptionDispatchInfo.Capture(ex);
					}
					finished = 1;
				}
			}

			if (helperCount == -1)
			{
				helperCount = MaxHelperCount;
			}

			if (helperCount > 0 && source.TryGetNonEnumeratedCount(out int count))
			{
				if (count == 0)
				{
					return;
				}

				helperCount = Math.Min(count - 1, helperCount);
			}

			for (int i = 0; i < helperCount; ++i)
			{
				if (useTasks)
				{
					Task.Run(WorkerLoop);
				}
				else
				{
					(new Thread(WorkerLoop)).Start();
				}
			}

			WorkerLoop();

			context._handle.Wait();

			context._exception?.Throw();
		}

		/// <summary>
		/// Read information about Parallel2.ForEach
		/// </summary>
		/// <param name="from">Start index</param>
		/// <param name="to">End index</param>
		/// <param name="body">action to execute on each index</param>
		/// <param name="helperCount">Helper count. -1 means it will use as many cores as needed</param>
		/// <param name="useTasks">Use tasks or threads</param>
		public static void For(int from, int to, Action<int> body, int helperCount = -1, bool useTasks = true)
		{
			ArgumentOutOfRangeException.ThrowIfLessThan(helperCount, -1);

			int distance = to - from;
			if (distance <= 1)
			{
				if (distance == 1)
				{
					body(from);
				}
				return;
			}

			using ManualResetEventSlim handle = new(initialState: false, spinCount: 20);

			ForContext context = new() { _handle = handle, _index = from, _end = to, _finished = from };

			void WorkerLoop()
			{
				while (true)
				{
					int index = Interlocked.Increment(ref context._index) - 1;
					if (index >= context._end)
					{
						return;
					}

					try
					{
						body(index);
					}
					catch (Exception ex)
					{
						Interlocked.CompareExchange(ref context._exception, ExceptionDispatchInfo.Capture(ex), null);
					}

					if (Interlocked.Increment(ref context._finished) == context._end)
					{
						context._handle.Set();
						return;
					}
				}
			}

			if (helperCount == -1)
			{
				helperCount = MaxHelperCount;
			}

			if (helperCount > 0)
			{
				helperCount = Math.Min(distance - 1, helperCount);
			}

			for (int i = 0; i < helperCount; ++i)
			{
				if (useTasks)
				{
					Task.Run(WorkerLoop);
				}
				else
				{
					(new Thread(WorkerLoop)).Start();
				}
			}

			WorkerLoop();

			context._handle.Wait();

			context._exception?.Throw();
		}

		private class ForEachContext<TSource>
		{
			internal readonly Lock _lock = new();
			internal required IEnumerator<TSource> _enumerator;
			internal required ManualResetEventSlim _handle;
			internal int _count;
			internal int _finished;
			internal bool _done;
			internal ExceptionDispatchInfo? _exception;
		}

		private class ForContext
		{
			internal required ManualResetEventSlim _handle;
			internal int _index;
			internal int _end;
			internal int _finished;
			internal ExceptionDispatchInfo? _exception;
		}

		public static readonly int MaxHelperCount = Math.Max(Environment.ProcessorCount - 1, 0);
	}

	/// <summary>
	/// Parallel queue. Enqueue actions and then call Drain() to execute actions in parallel
	/// Actions are allowed to enqueue more actions from inside the actions
	/// There is a very important implementation detail
	/// and that is that there is no "join" of scheduled tasks. It will really exit as early as possible
	/// </summary>
	public sealed class ParallelQueue : IDisposable
	{
		/// <summary>
		/// Enqueue work which will directly be picked up by workers if inside Run
		/// <param name="body">action to run</param>
		/// </summary>
		public void Enqueue(Action body)
		{
			if (Volatile.Read(ref _accepting) == 0)
			{
				throw new Exception("Queue is closed");
			}

			Interlocked.Increment(ref _outstanding);
			_queue.Enqueue(body);
			_available.Release();
		}

		/// <summary>
		/// Drain the queue. Can only be done once
		/// </summary>
		/// <param name="helperCount">Helper count. -1 means it will use as many cores as needed</param>
		/// <param name="useTasks">Use tasks or threads</param>
		public void Drain(int helperCount = -1, bool useTasks = true)
		{
			ArgumentOutOfRangeException.ThrowIfLessThan(helperCount, -1);

			if (_queue.IsEmpty)
			{
				return;
			}

			_helperCount = helperCount == -1 ? MaxHelperCount : helperCount;
			_workerCount = _helperCount + 1;

			void WorkerLoop()
			{
				while (true)
				{
					_available.Wait();

					if (Volatile.Read(ref _done) == 1)
					{
						break;
					}

					if (!_queue.TryDequeue(out Action? action))
					{
						continue;
					}

					try
					{
						action();
					}
					catch (Exception ex)
					{
						_exception = ExceptionDispatchInfo.Capture(ex);
					}

					if (Interlocked.Decrement(ref _outstanding) != 0)
					{
						continue;
					}

					Interlocked.Exchange(ref _accepting, 0);

					if (Volatile.Read(ref _outstanding) == 0 && Interlocked.Exchange(ref _done, 1) == 0)
					{
						_available.Release(_workerCount);
					}
				}
			}

			for (int i = 0; i < _helperCount; ++i)
			{
				if (useTasks)
				{
					Task.Run(WorkerLoop);
				}
				else
				{
					(new Thread(WorkerLoop)).Start();
				}
			}

			WorkerLoop();

			_exception?.Throw();
		}

		public void Dispose()
		{
			// Note, we can not dispose _available here if there are tasks since it needs to outlive
			// all started tasks which could start after ParallelQueue goes out of scope.
			if (_helperCount == 0)
			{
				_available.Dispose();
			}
		}

		private readonly ConcurrentQueue<Action> _queue = new();
		private readonly SemaphoreSlim _available = new(0);
		private int _outstanding;
		private int _accepting = 1;
		private int _done;
		private int _helperCount;
		private int _workerCount;
		private ExceptionDispatchInfo? _exception;

		public static readonly int MaxHelperCount = Math.Max(Environment.ProcessorCount - 1, 0);
	}
}