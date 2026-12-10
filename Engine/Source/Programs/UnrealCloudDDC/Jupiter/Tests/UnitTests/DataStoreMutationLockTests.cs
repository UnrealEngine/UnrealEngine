// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DataStoreMutationLockTests
{
	private static readonly TimeSpan Timeout = TimeSpan.FromSeconds(10);
	private static DataStorePartitionKey Key(int value)
	{
		Span<byte> bytes = stackalloc byte[20];
		bytes.Clear();
		BinaryPrimitives.WriteInt32LittleEndian(bytes, value);
		return new(bytes);
	}

	[TestMethod]
	public async Task DisposingOldLeaseCannotReleaseReusedEntryAsync()
	{
		using DataStoreMutationLock mutations = new();
		using IDisposable old = await mutations.AcquireAsync(Key(1), default);
		old.Dispose();
		using IDisposable current = await mutations.AcquireAsync(Key(2), default);
		Task<IDisposable> waiting = mutations.AcquireAsync(Key(2), default).AsTask();
		Assert.IsFalse(waiting.IsCompleted);
		old.Dispose();
		Assert.IsFalse(waiting.IsCompleted, "A stale lease must not release a semaphore reused for another key.");
		using (await mutations.AcquireAsync(Key(1), default))
		{
		}
		current.Dispose();
		using (await waiting.WaitAsync(Timeout))
		{
		}
	}

	[TestMethod]
	public async Task CancelledExclusiveDoesNotLeaveStaleIdleNotificationAsync()
	{
		using DataStoreMutationLock mutations = new();
		for (int cycle = 0; cycle < 3; cycle++)
		{
			using IDisposable first = await mutations.AcquireAsync(Key(cycle), default);
			using CancellationTokenSource cancellation = new();
			Task<IDisposable> cancelled = mutations.AcquireExclusiveAsync(cancellation.Token);
			Task<IDisposable> queued = mutations.AcquireAsync(Key(cycle + 10), default).AsTask();
			Assert.IsFalse(queued.IsCompleted);
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => cancelled);
			using IDisposable other = await queued.WaitAsync(Timeout);
			Task<IDisposable> exclusive = mutations.AcquireExclusiveAsync(default);
			Assert.IsFalse(exclusive.IsCompleted);
			first.Dispose();
			Assert.IsFalse(exclusive.IsCompleted);
			other.Dispose();
			using (await exclusive.WaitAsync(Timeout))
			{
			}
		}
	}

	[TestMethod]
	public async Task CancelledExclusiveAndOverlappingFencesPreserveKeyAdmissionAsync()
	{
		using DataStoreMutationLock mutations = new();
		for (int cycle = 0; cycle < 3; cycle++)
		{
			using IDisposable first = await mutations.AcquireFenceAsync(default);
			using CancellationTokenSource cancellation = new();
			Task<IDisposable> cancelled = mutations.AcquireExclusiveAsync(cancellation.Token);
			Assert.IsFalse(cancelled.IsCompleted);
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => cancelled);
			using IDisposable second = await mutations.AcquireFenceAsync(default);
			Task<IDisposable> exclusive = mutations.AcquireExclusiveAsync(default);
			first.Dispose();
			Assert.IsFalse(exclusive.IsCompleted);
			using (await mutations.AcquireAsync(Key(cycle), default).AsTask().WaitAsync(Timeout))
			{
			}
			second.Dispose();
			using (await exclusive.WaitAsync(Timeout))
			{
			}
		}
	}

	[TestMethod]
	public async Task CancelledKeyWaitersDoNotReleaseCurrentHolderAsync()
	{
		using DataStoreMutationLock mutations = new();
		using IDisposable holder = await mutations.AcquireAsync(Key(1), default);
		using CancellationTokenSource cancellation = new();
		Task<IDisposable>[] cancelled = Enumerable.Range(0, 8).Select(_ => mutations.AcquireAsync(Key(1), cancellation.Token).AsTask()).ToArray();
		Task<IDisposable> surviving = mutations.AcquireAsync(Key(1), default).AsTask();
		await cancellation.CancelAsync();
		foreach (Task<IDisposable> task in cancelled)
		{
			await Assert.ThrowsAsync<OperationCanceledException>(() => task);
		}
		Assert.IsFalse(surviving.IsCompleted);
		Task<IDisposable> exclusive = mutations.AcquireExclusiveAsync(default);
		holder.Dispose();
		using IDisposable next = await surviving.WaitAsync(Timeout);
		Assert.IsFalse(exclusive.IsCompleted);
		next.Dispose();
		using (await exclusive.WaitAsync(Timeout))
		{
		}
	}

	[TestMethod]
	public async Task CancellationWhileAdmissionIsClosedDoesNotRetainAKeyAsync()
	{
		using DataStoreMutationLock mutations = new();
		using IDisposable exclusive = await mutations.AcquireExclusiveAsync(default);
		using CancellationTokenSource cancellation = new();
		Task<IDisposable> waiting = mutations.AcquireAsync(Key(1), cancellation.Token).AsTask();
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => waiting);
		await Assert.ThrowsAsync<OperationCanceledException>(() => mutations.AcquireAsync(Key(2), cancellation.Token).AsTask());
		exclusive.Dispose();
		using (await mutations.AcquireAsync(Key(1), default).AsTask().WaitAsync(Timeout))
		{
		}
		using (await mutations.AcquireExclusiveAsync(default).WaitAsync(Timeout))
		{
		}
	}

	[TestMethod]
	public async Task ConcurrentKeysFencesAndExclusiveLeasesRemainMutuallyConsistentAsync()
	{
		using DataStoreMutationLock mutations = new();
		int[] active = new int[4];
		int exclusiveActive = 0;
		Task[] writers = Enumerable.Range(0, 8).Select(worker => Task.Run(async () =>
		{
			for (int turn = 0; turn < 100; turn++)
			{
				int key = (worker + turn) % active.Length;
				using IDisposable lease = await mutations.AcquireAsync(Key(key), default);
				Assert.AreEqual(1, Interlocked.Increment(ref active[key]));
				try
				{
					Assert.AreEqual(0, Volatile.Read(ref exclusiveActive));
					await Task.Yield();
				}
				finally
				{
					Interlocked.Decrement(ref active[key]);
				}
			}
		})).ToArray();
		Task maintenance = Task.Run(async () =>
		{
			for (int turn = 0; turn < 30; turn++)
			{
				using IDisposable lease = await mutations.AcquireExclusiveAsync(default);
				Interlocked.Increment(ref exclusiveActive);
				try
				{
					Assert.IsTrue(active.All(value => value == 0));
					await Task.Yield();
				}
				finally
				{
					Interlocked.Decrement(ref exclusiveActive);
				}
			}
		});
		Task replay = Task.Run(async () =>
		{
			for (int turn = 0; turn < 30; turn++)
			{
				using IDisposable fence = await mutations.AcquireFenceAsync(default);
				using IDisposable lease = await mutations.AcquireAsync(Key(10), default);
				Assert.AreEqual(0, Volatile.Read(ref exclusiveActive));
				await Task.Yield();
			}
		});
		await Task.WhenAll(writers.Append(maintenance).Append(replay)).WaitAsync(Timeout);
	}

	[TestMethod]
	public async Task UncontendedMutationsAcrossDistinctKeysHaveBoundedAllocationAsync()
	{
		using DataStoreMutationLock mutations = new();
		for (int i = 0; i < 1024; i++)
		{
			using IDisposable warmup = await mutations.AcquireAsync(Key(i), default);
		}
		long before = GC.GetAllocatedBytesForCurrentThread();
		for (int i = 0; i < 4096; i++)
		{
			ValueTask<IDisposable> acquisition = mutations.AcquireAsync(Key(i + 1024), default);
			Assert.IsTrue(acquisition.IsCompletedSuccessfully);
			using IDisposable lease = await acquisition;
		}
		long allocated = GC.GetAllocatedBytesForCurrentThread() - before;
		// Leave room for Debug state-machine allocation while rejecting the old per-mutation object chain.
		Assert.IsTrue(allocated < 4096L * 256, $"Uncontended acquisition allocated {allocated / 4096.0} bytes per mutation.");
	}

	[TestMethod]
	public async Task ActiveKeyCanReleaseAfterOwnerDisposalAsync()
	{
		using DataStoreMutationLock mutations = new();
		using IDisposable lease = await mutations.AcquireAsync(Key(1), default);
		mutations.Dispose();
		lease.Dispose();
		lease.Dispose();
		await Assert.ThrowsAsync<ObjectDisposedException>(() => mutations.AcquireAsync(Key(2), default).AsTask());
	}
}
