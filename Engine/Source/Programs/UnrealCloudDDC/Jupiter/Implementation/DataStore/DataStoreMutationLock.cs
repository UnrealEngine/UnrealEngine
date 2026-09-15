// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.DataStore;

/// <summary>
/// Serializes mutations of a key without retaining a semaphore for every resident record. Exclusive leases
/// fence partition deletion against all active mutations, including callers waiting for a key.
/// </summary>
internal sealed class DataStoreMutationLock : IDisposable
{
	private readonly Lock _sync = new();
	private readonly SemaphoreSlim _admission = new(1, 1);
	private readonly Dictionary<DataStorePartitionKey, Entry> _keys = new();
	private TaskCompletionSource _idle = CompletedSource();
	private TaskCompletionSource _fencesIdle = CompletedSource();
	private int _active;
	private int _fences;

	private sealed class Entry : IDisposable
	{
		public SemaphoreSlim Semaphore { get; } = new(1, 1);
		public int Users { get; set; }
		public void Dispose() => Semaphore.Dispose();
	}

	private static TaskCompletionSource CompletedSource()
	{
		TaskCompletionSource source = new(TaskCreationOptions.RunContinuationsAsynchronously);
		source.SetResult();
		return source;
	}

	public async Task<IDisposable> AcquireAsync(DataStorePartitionKey key, CancellationToken token)
	{
		await _admission.WaitAsync(token);
		Entry entry;
		try
		{
			lock (_sync)
			{
				if (_active++ == 0)
				{
					_idle = new(TaskCreationOptions.RunContinuationsAsynchronously);
				}
				if (!_keys.TryGetValue(key, out entry!))
				{
					_keys.Add(key, entry = new Entry());
				}
				entry.Users++;
			}
		}
		finally
		{
			_admission.Release();
		}

		try
		{
			await entry.Semaphore.WaitAsync(token);
		}
		catch
		{
			Release(key, entry, acquired: false);
			throw;
		}
		return new Lease(() => Release(key, entry, acquired: true));
	}

	public async Task<IDisposable> AcquireExclusiveAsync(CancellationToken token)
	{
		while (true)
		{
			await _admission.WaitAsync(token);
			bool admissionHeld = true;
			try
			{
				Task fencesIdle;
				lock (_sync)
				{
					fencesIdle = _fencesIdle.Task;
				}
				if (!fencesIdle.IsCompleted)
				{
					// A fenced operation can acquire ordinary key leases, so do not hold admission while
					// waiting for it. Once all fences leave, retry and close admission before draining keys.
					_admission.Release();
					admissionHeld = false;
					await fencesIdle.WaitAsync(token);
					continue;
				}

				Task idle;
				lock (_sync)
				{
					idle = _idle.Task;
				}
				await idle.WaitAsync(token);
				return new Lease(() => _admission.Release());
			}
			catch
			{
				if (admissionHeld)
				{
					_admission.Release();
				}
				throw;
			}
		}
	}

	/// <summary>Keeps exclusive admission out across a sequence of separately keyed mutations.</summary>
	public async Task<IDisposable> AcquireFenceAsync(CancellationToken token)
	{
		await _admission.WaitAsync(token);
		try
		{
			lock (_sync)
			{
				if (_fences++ == 0)
				{
					_fencesIdle = new(TaskCreationOptions.RunContinuationsAsynchronously);
				}
			}
		}
		finally
		{
			_admission.Release();
		}
		return new Lease(ReleaseFence);
	}

	private void ReleaseFence()
	{
		lock (_sync)
		{
			if (--_fences == 0)
			{
				_fencesIdle.TrySetResult();
			}
		}
	}

	private void Release(DataStorePartitionKey key, Entry entry, bool acquired)
	{
		lock (_sync)
		{
			if (acquired)
			{
				entry.Semaphore.Release();
			}
			if (--entry.Users == 0)
			{
				_keys.Remove(key);
				entry.Dispose();
			}
			if (--_active == 0)
			{
				_idle.TrySetResult();
			}
		}
	}

	public void Dispose() => _admission.Dispose();

	private sealed class Lease(Action release) : IDisposable
	{
		private Action? _release = release;
		public void Dispose() => Interlocked.Exchange(ref _release, null)?.Invoke();
	}
}
