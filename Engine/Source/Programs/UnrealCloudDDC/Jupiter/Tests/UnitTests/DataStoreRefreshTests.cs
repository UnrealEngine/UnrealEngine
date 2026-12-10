// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit
{
	// Work owns no resources in these tests; successful enqueue transfers disposal to the coordinator.
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Reliability", "CA2000", Justification = "Test work is resource-free; accepted work is disposed by the refresh coordinator")]
	[TestClass]
	[DoNotParallelize]
	public class DataStoreRefreshTests
	{
		private static readonly TimeSpan Timeout = TimeSpan.FromSeconds(10);
		private static TaskCompletionSource Signal() => new(TaskCreationOptions.RunContinuationsAsynchronously);
		private static DataStorePartitionKey Key(int index = 1)
		{
			byte[] bytes = new byte[20];
			bytes[0] = (byte)index;
			return new DataStorePartitionKey(bytes);
		}
		private static DataStoreBlobRecord Record(ulong size = 1) => new(new IoHash(new byte[20]), size, size);

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task ReadReturnsAndCoalescesWhileAppendIsBlockedAsync(bool compact)
		{
			await using Fixture fixture = new(compact: compact);
			TaskCompletionSource entered = Signal(), release = Signal();
			fixture.Log.BeforeAppend = async token =>
			{
				entered.TrySetResult();
				await release.Task.WaitAsync(token);
			};
			await fixture.Refreshes.StartAsync(default);
			using CancellationTokenSource request = new();
			Assert.IsNotNull(await fixture.ReadAsync(request.Token).WaitAsync(Timeout));
			await entered.Task.WaitAsync(Timeout);
			await request.CancelAsync();
			for (int i = 0; i < 20; i++)
			{
				Assert.IsNotNull(await fixture.ReadAsync().WaitAsync(Timeout));
			}
			Assert.AreEqual(1, fixture.Refreshes.PendingCount);
			Assert.IsFalse(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			release.SetResult();
			await fixture.Refreshes.DrainAsync(default).WaitAsync(Timeout);
			Assert.AreEqual(1, fixture.Log.Appends.Count);
			Assert.IsTrue((await fixture.ReadAsync())!.Value.LastLogWriteTimeUtc > DateTime.UtcNow.AddMinutes(-1));
		}

		[TestMethod]
		public async Task DisabledFlagRetainsAwaitedReadRefreshAsync()
		{
			await using Fixture fixture = new(enabled: false);
			TaskCompletionSource entered = Signal(), release = Signal();
			fixture.Log.BeforeAppend = async token =>
			{
				entered.TrySetResult();
				await release.Task.WaitAsync(token);
			};
			Task<DataStorePartitionValue?> read = fixture.ReadAsync();
			await entered.Task.WaitAsync(Timeout);
			Assert.IsFalse(read.IsCompleted);
			release.SetResult();
			Assert.IsNotNull(await read.WaitAsync(Timeout));
			Assert.AreEqual(0, fixture.Refreshes.PendingCount);
		}

		[TestMethod]
		public async Task QueuedRefreshCannotOverwriteANewerPutOrFinalizeItAsync()
		{
			await using Fixture fixture = new();
			await fixture.ReadAsync(); // workers deliberately not started
			await fixture.Partition.InsertAsync(Key(), Record(2), isFinalized: false, default);
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.DrainAsync(default).WaitAsync(Timeout);
			DataStorePartitionValue value = (await fixture.ReadAsync())!.Value;
			Assert.IsFalse(value.IsFinalized);
			CollectionAssert.AreEqual(DataStoreBlobRecord.Serialize(Record(2)), value.GetFirstRow());
			Assert.AreEqual(1, fixture.Log.Appends.Count);
		}

		[TestMethod]
		public async Task QueuedRefreshCannotResurrectADeleteAsync()
		{
			await using Fixture fixture = new();
			await fixture.ReadAsync();
			await fixture.Partition.DeleteAsync(Key(), default);
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.DrainAsync(default).WaitAsync(Timeout);
			Assert.IsNull(await fixture.ReadAsync());
			Assert.AreEqual(1, fixture.Log.Appends.Count);
			Assert.AreEqual(0, fixture.Log.Appends[0].Payload.Length);
		}

		[TestMethod]
		public async Task DeleteWaitsForActiveRefreshThenWinsInTheLogAsync()
		{
			await using Fixture fixture = new();
			TaskCompletionSource entered = Signal(), release = Signal();
			fixture.Log.BeforeAppend = async token =>
			{
				entered.TrySetResult();
				await release.Task.WaitAsync(token);
			};
			await fixture.Refreshes.StartAsync(default);
			await fixture.ReadAsync();
			await entered.Task.WaitAsync(Timeout);
			Task delete = fixture.Partition.DeleteAsync(Key(), default);
			Assert.IsFalse(delete.IsCompleted);
			release.SetResult();
			await delete.WaitAsync(Timeout);
			await fixture.Refreshes.DrainAsync(default).WaitAsync(Timeout);
			Assert.IsNull(await fixture.ReadAsync());
			Assert.AreEqual(0, fixture.Log.Appends.Last().Payload.Length);
		}

		[TestMethod]
		public async Task DroppedPartitionInvalidatesOldQueuedWorkAsync()
		{
			await using Fixture fixture = new();
			await fixture.ReadAsync();
			await fixture.Partition.DropPartitionAsync(default);
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.DrainAsync(default).WaitAsync(Timeout);
			Assert.IsNull(await fixture.ReadAsync());
			Assert.AreEqual(0, fixture.Log.Appends.Count);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task RebuildPreservesAQueuedRecordWhoseSegmentWasCollectedAsync(bool compact)
		{
			await using Fixture fixture = new(compact: compact);
			await fixture.ReadAsync();
			fixture.Log.Entries.Clear();
			fixture.Log.Collected = 1;
			await fixture.Partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			Assert.IsNotNull(await fixture.ReadAsync());
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.DrainAsync(default).WaitAsync(Timeout);
			Assert.AreEqual(1, fixture.Log.Appends.Count);
			Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			Assert.IsNotNull(await fixture.ReadAsync());
		}

		[TestMethod]
		public async Task RefreshCompletesCallbackBeforeAppendAndRetriesAppendFailureAsync()
		{
			TaskCompletionSource callbackRelease = Signal();
			int notifications = 0, appends = 0;
			await using Fixture fixture = new(callback: async (_, _) =>
			{
				Interlocked.Increment(ref notifications);
				await callbackRelease.Task;
			});
			fixture.Log.BeforeAppend = _ => Interlocked.Increment(ref appends) == 1
				? Task.FromException(new InvalidOperationException("transient append failure")) : Task.CompletedTask;
			await fixture.Partition.EnsureHydrationAsync(default);
			// With a hydrated Dictionary partition, foreground refresh runs inline until the callback waits.
			Task refresh = fixture.Partition.EnsureRefreshAsync(Key(), default);
			try
			{
				Assert.AreEqual(1, notifications);
				Assert.IsFalse(refresh.IsCompleted, "Refresh must wait for the dependency callback.");
				Assert.AreEqual(0, Volatile.Read(ref appends), "Append must not start while the dependency callback is running.");
			}
			finally
			{
				callbackRelease.TrySetResult();
			}
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => refresh.WaitAsync(Timeout));
			await fixture.Refreshes.StartAsync(default);
			Assert.IsNotNull(await fixture.ReadAsync());
			await fixture.Refreshes.DrainAsync(default).WaitAsync(Timeout);
			Assert.AreEqual(2, notifications);
			Assert.AreEqual(2, appends);
			Assert.AreEqual(1, fixture.Log.Appends.Count);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task FailedCallbackLeavesOldRetentionEvidenceForReplayAndRetryAsync(bool compact)
		{
			int notifications = 0;
			await using Fixture fixture = new(compact: compact, callback: (_, _) => Interlocked.Increment(ref notifications) == 1
				? Task.FromException(new InvalidOperationException("transient blob refresh failure")) : Task.CompletedTask);
			TaskCompletionSource retryWaiting = Signal(), retryRelease = Signal();
			fixture.Refreshes.DelayAsync = async (_, token) =>
			{
				retryWaiting.TrySetResult();
				await retryRelease.Task.WaitAsync(token);
			};
			await fixture.Refreshes.StartAsync(default);
			await fixture.ReadAsync();
			await retryWaiting.Task.WaitAsync(Timeout);
			try
			{
				Assert.AreEqual(0, fixture.Log.Appends.Count);
				await fixture.Partition.IncrementallyHydrateAsync(fixture.Log.Entries[0].Segment, default);
				Assert.IsTrue((await fixture.ReadAsync())!.Value.LastLogWriteTimeUtc < DateTime.UtcNow.AddDays(-7));
			}
			finally
			{
				retryRelease.TrySetResult();
			}
			await fixture.Refreshes.DrainAsync(default).WaitAsync(Timeout);
			Assert.AreEqual(2, notifications);
			Assert.AreEqual(1, fixture.Log.Appends.Count);
		}

		[TestMethod]
		public async Task KnownNewerRedisValueIsNotOverwrittenByQueuedRefreshAsync()
		{
			await using Fixture fixture = new();
			await fixture.ReadAsync();
			fixture.Log.ReadRecentValueSupported = true;
			fixture.Log.RecentValue = DataStoreBlobRecord.Serialize(Record(3));
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.DrainAsync(default).WaitAsync(Timeout);
			Assert.AreEqual(0, fixture.Log.Appends.Count);
		}

		[TestMethod]
		public async Task ConcurrencyIsBoundedWhileBacklogGrowsAsync()
		{
			await using Fixture fixture = new(concurrency: 2);
			TaskCompletionSource twoRunning = Signal(), release = Signal();
			System.Threading.Lock peakLock = new();
			int active = 0, peak = 0, completed = 0;
			for (int i = 0; i < 20; i++)
			{
				Assert.IsTrue(fixture.Refreshes.TryEnqueue(new Work(async token =>
				{
					int count = Interlocked.Increment(ref active);
					lock (peakLock)
					{
						peak = Math.Max(peak, count);
					}
					if (count == 2)
					{
						twoRunning.TrySetResult();
					}
					await release.Task.WaitAsync(token);
					Interlocked.Decrement(ref active);
					Interlocked.Increment(ref completed);
				})));
			}
			await fixture.Refreshes.StartAsync(default);
			await twoRunning.Task.WaitAsync(Timeout);
			Assert.AreEqual(20, fixture.Refreshes.PendingCount);
			release.SetResult();
			await fixture.Refreshes.DrainAsync(default).WaitAsync(Timeout);
			Assert.AreEqual(2, peak);
			Assert.AreEqual(20, completed);
		}

		[TestMethod]
		public async Task StopDrainsDescendantsWithOneWorkerAndIsIdempotentAsync()
		{
			await using Fixture fixture = new(concurrency: 1);
			TaskCompletionSource entered = Signal(), release = Signal();
			int children = 0;
			Assert.IsTrue(fixture.Refreshes.TryEnqueue(new Work(async token =>
			{
				entered.SetResult();
				await release.Task.WaitAsync(token);
				Assert.IsTrue(fixture.Refreshes.TryEnqueue(new Work(_ =>
				{
					Interlocked.Increment(ref children);
					return Task.CompletedTask;
				})));
			})));
			await fixture.Refreshes.StartAsync(default);
			await entered.Task.WaitAsync(Timeout);
			Task stop = fixture.Refreshes.StopAsync(default);
			Assert.IsFalse(stop.IsCompleted);
			Assert.IsFalse(fixture.Refreshes.TryEnqueue(new Work(_ => Task.CompletedTask)));
			release.SetResult();
			await stop.WaitAsync(Timeout);
			await fixture.Refreshes.StopAsync(default);
			Assert.AreEqual(1, children);
			Assert.AreEqual(0, fixture.Refreshes.PendingCount);
		}

		[TestMethod]
		public async Task ExclusiveMutationWaitsForActiveKeysAndCancelledWaitersReleaseTheirLeaseAsync()
		{
			using DataStoreMutationLock mutations = new();
			IDisposable first = await mutations.AcquireAsync(Key(), default);
			using CancellationTokenSource cancellation = new();
			Task<IDisposable> waiting = mutations.AcquireAsync(Key(), cancellation.Token).AsTask();
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(async () => await waiting);
			Task<IDisposable> exclusive = mutations.AcquireExclusiveAsync(default);
			Assert.IsFalse(exclusive.IsCompleted);
			first.Dispose();
			using (await exclusive.WaitAsync(Timeout))
			{
			}
			using (await mutations.AcquireAsync(Key(), default).AsTask().WaitAsync(Timeout))
			{
			}
		}

		[TestMethod]
		public async Task MutationFenceSpansSeparatelyKeyedMutationsAsync()
		{
			using DataStoreMutationLock mutations = new();
			using IDisposable fence = await mutations.AcquireFenceAsync(default);
			using (await mutations.AcquireAsync(Key(1), default))
			{
			}
			Task<IDisposable> exclusive = mutations.AcquireExclusiveAsync(default);
			Assert.IsFalse(exclusive.IsCompleted);
			using (await mutations.AcquireAsync(Key(2), default).AsTask().WaitAsync(Timeout))
			{
			}
			Assert.IsFalse(exclusive.IsCompleted);

			fence.Dispose();
			using (await exclusive.WaitAsync(Timeout))
			{
			}
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task RejectedRefreshReturnsTheRecordAndReleasesReservationAsync(bool consistentRead)
		{
			await using Fixture fixture = new();
			await fixture.Partition.EnsureHydrationAsync(default);
			fixture.Log.ReadRecentValueSupported = consistentRead;
			fixture.Log.RecentValue = DataStoreBlobRecord.Serialize(Record());
			using MeterProbe probe = new();
			await fixture.Refreshes.DrainAsync(default);
			DataStorePartitionValue? value = await fixture.Partition.FindAsync(Key(), consistentRead, false, default);
			Assert.IsNotNull(value);
			Assert.AreEqual(1L, probe.Rejected);
			Assert.AreEqual(0, fixture.Refreshes.PendingCount);
			Assert.AreEqual(0, fixture.Log.Appends.Count);
			Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		}

		[TestMethod]
		public async Task MatchingRecentRedisValueStillAppendsAsync()
		{
			await using Fixture fixture = new();
			fixture.Log.ReadRecentValueSupported = true;
			fixture.Log.RecentValue = DataStoreBlobRecord.Serialize(Record());
			await fixture.Refreshes.StartAsync(default);
			Assert.IsNotNull(await fixture.Partition.FindAsync(Key(), true, false, default));
			await fixture.Refreshes.IdleTask.WaitAsync(Timeout);
			Assert.AreEqual(1, fixture.Log.Appends.Count);
			CollectionAssert.AreEqual(fixture.Log.RecentValue, fixture.Log.Appends[0].Payload);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task ConsistentReadOverlappingCollectionKeepsReturnedRecordAliveAsync(bool compact)
		{
			await using Fixture fixture = new(compact: compact);
			await fixture.Partition.EnsureHydrationAsync(default);
			fixture.Log.ReadRecentValueSupported = true;
			TaskCompletionSource<byte[]?> recent = new(TaskCreationOptions.RunContinuationsAsynchronously);
			fixture.Log.ReadRecent = () => recent.Task;
			Task<DataStorePartitionValue?> read = fixture.Partition.FindAsync(Key(), true, false, default);
			try
			{
				Assert.IsFalse(read.IsCompleted);
				fixture.Log.Entries.Clear();
				fixture.Log.Collected = 1;
				await fixture.Partition.RunGarbageCollectionAsync(default);
				Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			}
			finally
			{
				recent.TrySetResult(null);
			}
			Assert.IsNotNull(await read.WaitAsync(Timeout));
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.IdleTask.WaitAsync(Timeout);
			Assert.AreEqual(1, fixture.Log.Appends.Count, "the returned record still needs a durable refresh after its old segment is collected");
			Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			Assert.IsNotNull(await fixture.ReadAsync());
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task NewerConsistentReadReleasesRefreshEvenAfterRedisValueExpiresAsync(bool deleted)
		{
			await using Fixture fixture = new();
			await fixture.Partition.EnsureHydrationAsync(default);
			fixture.Log.ReadRecentValueSupported = true;
			TaskCompletionSource<byte[]?> recent = new(TaskCreationOptions.RunContinuationsAsynchronously);
			fixture.Log.ReadRecent = () => recent.Task;
			Task<DataStorePartitionValue?> read = fixture.Partition.FindAsync(Key(), true, false, default);
			byte[] newer = deleted ? Array.Empty<byte>() : DataStoreBlobRecord.Serialize(Record(3));
			recent.SetResult(newer);
			CollectionAssert.AreEqual(newer, (await read.WaitAsync(Timeout))!.Value.GetFirstRow());
			// The queued worker must keep what the request learned, even after the recent-value TTL expires.
			fixture.Log.ReadRecent = null;
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.IdleTask.WaitAsync(Timeout);
			Assert.AreEqual(0, fixture.Log.Appends.Count);
			Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		}

		[TestMethod]
		public async Task FailedConsistentReadDoesNotPoisonRefreshRetriesAsync()
		{
			await using Fixture fixture = new();
			fixture.Log.ReadRecentValueSupported = true;
			fixture.Log.ReadRecent = () => Task.FromException<byte[]?>(new InvalidOperationException("transient Redis read failure"));
			fixture.Refreshes.RetryDelay = _ => TimeSpan.Zero;
			await Assert.ThrowsAsync<InvalidOperationException>(() => fixture.Partition.FindAsync(Key(), true, false, default));
			fixture.Log.ReadRecent = null;
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.IdleTask.WaitAsync(Timeout);
			Assert.AreEqual(1, fixture.Log.Appends.Count, "a retry must query Redis again instead of awaiting the failed request read forever");
		}

		[TestMethod]
		[DataRow(false, false)]
		[DataRow(true, false)]
		[DataRow(false, true)]
		[DataRow(true, true)]
		public async Task PendingReadCannotOverwriteReplayedUpdateOrDeleteAsync(bool compact, bool deleted)
		{
			await using Fixture fixture = new(compact: compact);
			await fixture.ReadAsync();
			fixture.Log.Entries.Add((DataStoreSegmentId.NewId(), Key(), deleted ? Array.Empty<byte>() : DataStoreBlobRecord.Serialize(Record(2))));
			fixture.Log.Collected = 1;
			await fixture.Partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			DataStorePartitionValue? current = await fixture.ReadAsync();
			if (deleted)
			{
				Assert.IsNull(current);
			}
			else
			{
				CollectionAssert.AreEqual(DataStoreBlobRecord.Serialize(Record(2)), current!.Value.GetFirstRow());
			}
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.IdleTask.WaitAsync(Timeout);
			Assert.AreEqual(0, fixture.Log.Appends.Count);
		}

		[TestMethod]
		public async Task ExhaustedAppendReleasesPartitionAndLaterReadRetriesAsync()
		{
			await using Fixture fixture = new(maxAttempts: 3);
			int attempts = 0;
			fixture.Log.BeforeAppend = _ =>
			{
				attempts++;
				throw new InvalidOperationException("poison append");
			};
			fixture.Refreshes.RetryDelay = _ => TimeSpan.Zero;
			using MeterProbe probe = new();
			await fixture.Refreshes.StartAsync(default);
			await fixture.ReadAsync();
			await fixture.Refreshes.IdleTask.WaitAsync(Timeout);
			Assert.AreEqual(3, attempts);
			Assert.AreEqual(1L, probe.Abandoned);
			Assert.AreEqual(3, probe.FailedAttemptDurations);
			Assert.AreEqual(0, probe.CompletionLatencies);
			Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			fixture.Log.BeforeAppend = null;
			await fixture.ReadAsync();
			await fixture.Refreshes.IdleTask.WaitAsync(Timeout);
			Assert.AreEqual(1, fixture.Log.Appends.Count);
			Assert.AreEqual(1, probe.CompletionLatencies);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task ExhaustedCallbackCanRetryAfterReplayAndDehydrationAsync(bool compact)
		{
			bool poison = true;
			int notifications = 0;
			await using Fixture fixture = new(compact: compact, maxAttempts: 2, callback: (_, _) =>
			{
				notifications++;
				return poison ? Task.FromException(new InvalidOperationException("poison callback")) : Task.CompletedTask;
			});
			TaskCompletionSource retryWaiting = Signal(), retryRelease = Signal();
			fixture.Refreshes.DelayAsync = async (_, token) =>
			{
				retryWaiting.TrySetResult();
				await retryRelease.Task.WaitAsync(token);
			};
			await fixture.Refreshes.StartAsync(default);
			await fixture.ReadAsync();
			await retryWaiting.Task.WaitAsync(Timeout);
			try
			{
				Assert.AreEqual(0, fixture.Log.Appends.Count);
				await fixture.Partition.IncrementallyHydrateAsync(fixture.Log.Entries[0].Segment, default);
			}
			finally
			{
				retryRelease.TrySetResult();
			}
			await fixture.Refreshes.IdleTask.WaitAsync(Timeout);
			Assert.AreEqual(2, notifications);
			Assert.AreEqual(0, fixture.Log.Appends.Count);
			Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			poison = false;
			await fixture.ReadAsync();
			await fixture.Refreshes.IdleTask.WaitAsync(Timeout);
			Assert.AreEqual(3, notifications);
			Assert.AreEqual(1, fixture.Log.Appends.Count);
		}

		[TestMethod]
		public async Task CoalescedReadDoesNotWaitForPublicationLockAsync()
		{
			await using Fixture fixture = new();
			TaskCompletionSource appendEntered = Signal(), appendRelease = Signal(), lockHeld = Signal();
			fixture.Log.BeforeAppend = async token =>
			{
				appendEntered.TrySetResult();
				await appendRelease.Task.WaitAsync(token);
			};
			await fixture.Refreshes.StartAsync(default);
			await fixture.ReadAsync();
			await appendEntered.Task.WaitAsync(Timeout);
			System.Threading.Lock publication = (System.Threading.Lock)typeof(DataStoreTablePartition<DataStoreBlobRecord>)
				.GetField("_swapLock", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(fixture.Partition)!;
			using ManualResetEventSlim release = new();
			Task holder = Task.Run(() =>
			{
				publication.Enter();
				try
				{
					lockHeld.SetResult();
					release.Wait();
				}
				finally
				{
					publication.Exit();
				}
			});
			await lockHeld.Task.WaitAsync(Timeout);
			try
			{
				Assert.IsNotNull(await fixture.ReadAsync().WaitAsync(Timeout));
			}
			finally
			{
				release.Set();
				appendRelease.TrySetResult();
				await holder;
			}
			await fixture.Refreshes.IdleTask.WaitAsync(Timeout);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task NestedBackgroundHydrationIsNotARequestWaitAsync(bool explicitFlag)
		{
			await using Fixture fixture = new();
			DataStoreTable<DataStoreBlobRecord> nested = fixture.CreateTable();
			using MeterProbe probe = new();
			using Work work = new(_ => explicitFlag
				? nested.EnsureRefreshAsync(new KeyspaceId("refresh-tests"), "nested", Key(), default, onRequestPath: false)
				: nested.EnsureRefreshAsync(new KeyspaceId("refresh-tests"), "nested", Key(), default));
			Assert.IsTrue(fixture.Refreshes.TryEnqueue(work));
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.IdleTask.WaitAsync(Timeout);
			Assert.AreEqual(0L, probe.HydrationWaits);
			Assert.AreEqual(0, probe.HydrationWaitDurations);
			Assert.AreEqual(1, fixture.Log.Appends.Count);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task ReadCanHydrateWhileDetachedStoreIsStillClearingAsync(bool compact)
		{
			await using Fixture fixture = new(compact: compact);
			await fixture.Partition.EnsureHydrationAsync(default);
			FieldInfo field = typeof(DataStoreTablePartition<DataStoreBlobRecord>).GetField("_store", BindingFlags.Instance | BindingFlags.NonPublic)!;
			IPartitionRecordStore original = (IPartitionRecordStore)field.GetValue(fixture.Partition)!;
			TaskCompletionSource clearing = Signal();
			using ManualResetEventSlim release = new();
			// No operation is active while the test installs its blocking Clear wrapper.
			field.SetValue(fixture.Partition, new BlockingClearStore(original, () =>
			{
				clearing.SetResult();
				release.Wait();
			}));
			Task<bool> dehydration = Task.Run(() => fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			await clearing.Task.WaitAsync(Timeout);
			try
			{
				Assert.IsNotNull(await fixture.ReadAsync().WaitAsync(Timeout));
				Assert.IsTrue(fixture.Partition.IsHydrated);
			}
			finally
			{
				release.Set();
			}
			Assert.IsTrue(await dehydration.WaitAsync(Timeout));
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.IdleTask.WaitAsync(Timeout);
			Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		}

		private sealed class BlockingClearStore : IPartitionRecordStore
		{
			private readonly IPartitionRecordStore _inner;
			private readonly Action _beforeClear;
			public BlockingClearStore(IPartitionRecordStore inner, Action beforeClear)
			{
				_inner = inner;
				_beforeClear = beforeClear;
			}
			public bool TryGetValue(DataStorePartitionKey key, out DataStorePartitionValue value) => _inner.TryGetValue(key, out value);
			public long Upsert(DataStorePartitionKey key, DataStorePartitionValue value, bool deferMerge = false) => _inner.Upsert(key, value, deferMerge);
			public long Remove(DataStorePartitionKey key, bool deferMerge = false) => _inner.Remove(key, deferMerge);
			public long MergeIfDue() => _inner.MergeIfDue();
			public bool IsFoldDue() => _inner.IsFoldDue();
			public Task<long> BulkLoadAsync<TObjectType>(IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> entries) where TObjectType : struct, IDataStoreTableObject<TObjectType> => _inner.BulkLoadAsync<TObjectType>(entries);
			public void Clear()
			{
				_beforeClear();
				_inner.Clear();
			}
			public IEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Enumerate() => _inner.Enumerate();
			public IEnumerable<DataStorePartitionKey> EnumerateKeys() => _inner.EnumerateKeys();
			public bool IsEmpty => _inner.IsEmpty;
			public int Count => _inner.Count;
			public long MergeCount => _inner.MergeCount;
		}

		private sealed class MeterProbe : IDisposable
		{
			private readonly MeterListener _listener = new();
			private long _rejected;
			private long _abandoned;
			private long _hydrationWaits;
			private int _hydrationWaitDurations;
			private int _failedAttemptDurations;
			private int _completionLatencies;

			public long Rejected => Interlocked.Read(ref _rejected);
			public long Abandoned => Interlocked.Read(ref _abandoned);
			public long HydrationWaits => Interlocked.Read(ref _hydrationWaits);
			public int HydrationWaitDurations => Volatile.Read(ref _hydrationWaitDurations);
			public int FailedAttemptDurations => Volatile.Read(ref _failedAttemptDurations);
			public int CompletionLatencies => Volatile.Read(ref _completionLatencies);

			public MeterProbe()
			{
				_listener.InstrumentPublished = (instrument, listener) =>
				{
					if (instrument.Meter.Name == DataStoreTelemetry.Name)
					{
						listener.EnableMeasurementEvents(instrument);
					}
				};
				_listener.SetMeasurementEventCallback<long>((instrument, value, _, _) =>
				{
					if (instrument.Name == "datastore.refresh.rejected")
					{
						Interlocked.Add(ref _rejected, value);
					}
					if (instrument.Name == "datastore.refresh.abandoned")
					{
						Interlocked.Add(ref _abandoned, value);
					}
					if (instrument.Name == "datastore.partition.hydration.waits")
					{
						Interlocked.Add(ref _hydrationWaits, value);
					}
				});
				_listener.SetMeasurementEventCallback<double>((instrument, _, tags, _) =>
				{
					if (instrument.Name == "datastore.partition.hydration.wait.duration")
					{
						Interlocked.Increment(ref _hydrationWaitDurations);
					}
					if (instrument.Name == "datastore.refresh.completion_latency")
					{
						Interlocked.Increment(ref _completionLatencies);
					}
					if (instrument.Name == "datastore.refresh.attempt_duration")
					{
						foreach (KeyValuePair<string, object?> tag in tags)
						{
							if (tag.Key == "outcome" && Equals(tag.Value, "failure"))
							{
								Interlocked.Increment(ref _failedAttemptDurations);
							}
						}
					}
				});
				_listener.Start();
			}
			public void Dispose() => _listener.Dispose();
		}

		private sealed class Work : IDataStoreRefreshWork
		{
			private readonly Func<CancellationToken, Task> _execute;
			public Work(Func<CancellationToken, Task> execute) => _execute = execute;
			public TableType Type => TableType.Blob;
			public Task ExecuteAsync(CancellationToken cancellationToken) => _execute(cancellationToken);
			public void Dispose() { }
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task KeyScanHydratesAndReservesPartitionUntilDisposedAsync(bool compact)
		{
			await using Fixture fixture = new Fixture(compact: compact);
			Assert.IsFalse(fixture.Partition.IsHydrated);
			await using (IAsyncEnumerator<DataStorePartitionKey> keys = fixture.Partition.EnumerateKeysAsync(default).GetAsyncEnumerator())
			{
				Assert.IsTrue(await keys.MoveNextAsync());
				Assert.AreEqual(Key(), keys.Current);
				Assert.IsTrue(fixture.Partition.IsHydrated);
				Assert.IsFalse(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
				Assert.AreEqual(0, fixture.Refreshes.PendingCount);
			}
			Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task TableKeyScanMatchesRecordsAndHonorsCancellationAsync(bool compact)
		{
			await using Fixture fixture = new Fixture(compact: compact);
			byte[] secondKeyBytes = new byte[DataStorePartitionKey.Length];
			secondKeyBytes[0] = 0xff;
			fixture.Log.Entries.Add((DataStoreSegmentId.NewId(), new DataStorePartitionKey(secondKeyBytes), DataStoreBlobRecord.Serialize(Record(2))));
			DataStoreTable<DataStoreBlobRecord> table = fixture.CreateTable();
			List<DataStorePartitionKey> expected = new List<DataStorePartitionKey>();
			await foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in table.EnumerateRecordsAsync(fixture.Log.Keyspace, fixture.Log.Prefix, default))
			{
				expected.Add(key);
			}
			List<DataStorePartitionKey> actual = new List<DataStorePartitionKey>();
			await foreach (DataStorePartitionKey key in table.EnumerateKeysAsync(fixture.Log.Keyspace, fixture.Log.Prefix, default))
			{
				actual.Add(key);
			}
			Assert.AreEqual(2, actual.Count);
			CollectionAssert.AreEqual(expected, actual);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			await using IAsyncEnumerator<DataStorePartitionKey> keys = table.EnumerateKeysAsync(fixture.Log.Keyspace, fixture.Log.Prefix, cancellation.Token).GetAsyncEnumerator();
			Assert.IsTrue(await keys.MoveNextAsync());
			await cancellation.CancelAsync();
			await Assert.ThrowsExactlyAsync<OperationCanceledException>(async () =>
			{
				await keys.MoveNextAsync();
			});
		}

		private sealed class Fixture : IAsyncDisposable
		{
			private readonly ServiceProvider _provider;
			private readonly string _tempPayloadRoot = Path.Combine(Path.GetTempPath(), "jupiter-refresh-spools-" + Guid.NewGuid().ToString("N"));
			public RecordingLog Log { get; } = new();
			public DataStoreRefreshService Refreshes { get; }
			public DataStoreTablePartition<DataStoreBlobRecord> Partition { get; }

			public Fixture(bool enabled = true, bool compact = false, int concurrency = 8, int maxAttempts = 8, Func<KeyspaceId, DataStoreBlobRecord, Task>? callback = null)
			{
				DataStoreSettings settings = new() { BackgroundReadRefreshEnabled = enabled, BackgroundRefreshConcurrency = concurrency, BackgroundRefreshMaxAttempts = maxAttempts, CompactPartitionsEnabled = compact };
				Mock<IOptionsMonitor<DataStoreSettings>> options = new();
				options.SetupGet(x => x.CurrentValue).Returns(settings);
				Refreshes = new(options.Object, NullLogger<DataStoreRefreshService>.Instance);
				Mock<IDataStoreTableLogService> logs = new();
				logs.Setup(x => x.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>())).Returns(Log);
				ServiceCollection services = new();
				services.AddLogging();
				services.Configure<BufferedPayloadOptions>(o => o.FilesystemTempPayloadRoot = _tempPayloadRoot);
				services.AddSingleton(options.Object);
				services.AddSingleton(logs.Object);
				services.AddSingleton(Refreshes);
				services.AddSingleton(TracerProvider.Default.GetTracer("refresh-tests"));
				_provider = services.BuildServiceProvider();
				Log.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key(), DataStoreBlobRecord.Serialize(Record())));
				Partition = new(_provider, new KeyspaceId("refresh-tests"), TableType.Blob, "00", compactPartitions: compact, callback == null ? null : (keyspace, _, record, _) => callback(keyspace, record));
			}

			public DataStoreTable<DataStoreBlobRecord> CreateTable() => new(_provider, TableType.Blob);

			public Task<DataStorePartitionValue?> ReadAsync(CancellationToken token = default) => Partition.FindAsync(Key(), consistentRead: false, throwOnIncompleteState: false, token);
			public async ValueTask DisposeAsync()
			{
				await Refreshes.StartAsync(default);
				using CancellationTokenSource timeout = new(Timeout);
				try
				{
					await Refreshes.StopAsync(timeout.Token);
				}
				catch (OperationCanceledException) when (timeout.IsCancellationRequested)
				{
					// Cleanup deadlines should not replace the test failure that left work blocked.
				}
				try
				{
					try
					{
						await Refreshes.DisposeAsync();
					}
					finally
					{
						Partition.Dispose();
					}
				}
				finally
				{
					await _provider.DisposeAsync();
					if (Directory.Exists(_tempPayloadRoot))
					{
						Directory.Delete(_tempPayloadRoot, true);
					}
				}
			}
		}

		private sealed class RecordingLog : IDataStoreTableLog
		{
			private readonly System.Threading.Lock _entriesLock = new();
			public List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> Entries { get; } = new();
			public List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> Appends { get; } = new();
			public Func<CancellationToken, Task>? BeforeAppend { get; set; }
			public int Collected { get; set; }
			public byte[]? RecentValue { get; set; }
			public Func<Task<byte[]?>>? ReadRecent { get; set; }
			public TableType Type => TableType.Blob;
			public KeyspaceId Keyspace => new("refresh-tests");
			public string Prefix => "00";
			public bool ReadRecentValueSupported { get; set; }

			public async Task InsertAsync(DataStorePartitionKey key, byte[] data, CancellationToken cancellationToken = default)
			{
				if (BeforeAppend != null)
				{
					await BeforeAppend(cancellationToken);
				}
				lock (_entriesLock)
				{
					(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload) entry = (DataStoreSegmentId.NewId(), key, data);
					Appends.Add(entry);
					Entries.Add(entry);
				}
			}
			public async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> GetEntriesAsync(DataStoreSegmentId? startSegment = null, Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, [EnumeratorCancellation] CancellationToken cancellationToken = default)
			{
				await Task.CompletedTask;
				(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)[] entries;
				lock (_entriesLock)
				{
					entries = Entries.ToArray();
				}
				foreach ((DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload) entry in entries)
				{
					cancellationToken.ThrowIfCancellationRequested();
					if (startSegment == null || entry.Segment.CompareTo(startSegment.Value) >= 0)
					{
						yield return entry;
					}
				}
			}
			public Task<byte[]?> ReadRecentValueAsync(DataStorePartitionKey key) => ReadRecent?.Invoke() ?? Task.FromResult(RecentValue);
			public Task FlushAsync() => Task.CompletedTask;
			public Task DownloadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken) => Task.CompletedTask;
			public Task ReconcileLogEntriesAsync(bool allowUploads = true, CancellationToken cancellationToken = default) => Task.CompletedTask;
			public Task DropPartitionAsync(CancellationToken cancellationToken)
			{
				Entries.Clear();
				return Task.CompletedTask;
			}
			public Task<int> RunGarbageCollectionAsync(CancellationToken cancellationToken) => Task.FromResult(Collected);
		}
	}
}
