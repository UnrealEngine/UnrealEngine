// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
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
	private TaskCompletionSource? _idle;
	private TaskCompletionSource? _fencesIdle;
	// Retain at most one unkeyed entry after a mutation. Live entries still belong to exactly one key.
	private Entry? _spareEntry;
	private bool _disposed;
	private int _active;
	private int _fences;

	private sealed class Entry : IDisposable
	{
		public SemaphoreSlim Semaphore { get; } = new(1, 1);
		public int Users { get; set; }
		public void Dispose() => Semaphore.Dispose();
	}

	public async ValueTask<IDisposable> AcquireAsync(DataStorePartitionKey key, CancellationToken token)
	{
		await _admission.WaitAsync(token);
		Entry entry;
		try
		{
			lock (_sync)
			{
				_active++;
				if (!_keys.TryGetValue(key, out entry!))
				{
					entry = _spareEntry ?? new Entry();
					_spareEntry = null;
					_keys.Add(key, entry);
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
		return new KeyLease(this, key, entry);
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
					fencesIdle = _fences == 0 ? Task.CompletedTask : (_fencesIdle ??= new(TaskCreationOptions.RunContinuationsAsynchronously)).Task;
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
					idle = _active == 0 ? Task.CompletedTask : (_idle ??= new(TaskCreationOptions.RunContinuationsAsynchronously)).Task;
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
				_fences++;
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
				_fencesIdle?.TrySetResult();
				_fencesIdle = null;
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
				// All holders and waiters have left; the semaphore is available before it can change keys.
				if (!_disposed && _spareEntry == null)
				{
					_spareEntry = entry;
				}
				else
				{
					entry.Dispose();
				}
			}
			if (--_active == 0)
			{
				_idle?.TrySetResult();
				_idle = null;
			}
		}
	}

	public void Dispose()
	{
		lock (_sync)
		{
			_disposed = true;
			_spareEntry?.Dispose();
			_spareEntry = null;
		}
		_admission.Dispose();
	}

	private sealed class KeyLease(DataStoreMutationLock owner, DataStorePartitionKey key, Entry entry) : IDisposable
	{
		[SuppressMessage("Usage", "CA2213", Justification = "The lease borrows its owner; disposing it releases one mutation, not the shared lock.")]
		private DataStoreMutationLock? _owner = owner;
		public void Dispose() => Interlocked.Exchange(ref _owner, null)?.Release(key, entry, acquired: true);
	}

	private sealed class Lease(Action release) : IDisposable
	{
		private Action? _release = release;
		public void Dispose() => Interlocked.Exchange(ref _release, null)?.Invoke();
	}
}
