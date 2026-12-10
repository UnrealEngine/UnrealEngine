// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using Location = Jupiter.DataStore.BlockPartitionStore.Location;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class BlockPartitionStoreTests
{

	private static DataStorePartitionKey Key(int id)
	{
		Span<byte> bytes = stackalloc byte[20];
		bytes.Clear();
		// Identical leading bytes exercise the complete key comparison, including index branch separators.
		BinaryPrimitives.WriteInt32BigEndian(bytes[16..], id);
		return new(bytes);
	}

	private static DataStorePartitionValue Value(int id, int length = 100, long ticks = 1000)
	{
		byte[] bytes = new byte[length];
		new Random(id).NextBytes(bytes);
		return new(bytes, (id & 1) == 0, new DateTime(ticks, DateTimeKind.Utc));
	}

	private static IOptionsMonitor<DataStoreSettings> Settings(int cadence = 32, long bytes = 1024 * 1024)
	{
		DataStoreSettings settings = new() { PartitionMergeMinEntries = cadence, PartitionMergeMaxEntries = cadence, PartitionMergeDeltaBytesBudget = bytes };
		return Mock.Of<IOptionsMonitor<DataStoreSettings>>(monitor => monitor.CurrentValue == settings);
	}

	private static BlockPartitionStore Store(int cadence = 32, int target = 4096, BlockMaintenanceBudget? budget = null, long bytes = 1024 * 1024, int publish = 65536, bool handoff = false, bool contentionOnly = false)
		=> new(Settings(cadence, bytes), new() { TargetBlockBytes = target, MaxPublishRecords = publish, HandoffToReaders = handoff, HandoffOnlyOnContention = contentionOnly, RetryDelay = TimeSpan.Zero }, budget ?? new());

	private static void AssertContents(BlockPartitionStore store, Dictionary<DataStorePartitionKey, DataStorePartitionValue> expected)
	{
		Assert.AreEqual(expected.Count, store.Count);
		Assert.AreEqual(expected.Values.Sum(value => (long)value.GetFirstRow().Length), store.GetStatistics().LogicalPayloadBytes);
		DataStorePartitionKey[] keys = store.EnumerateKeys().ToArray();
		Assert.AreEqual(keys.Length, keys.Distinct().Count());
		CollectionAssert.AreEquivalent(expected.Keys.ToArray(), keys);
		CollectionAssert.AreEquivalent(keys, store.Enumerate().Select(pair => pair.Item1).ToArray());
		foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in expected)
		{
			Assert.IsTrue(store.TryGetValue(key, out DataStorePartitionValue actual));
			byte[] payload = actual.GetFirstRow();
			Assert.IsNotNull(payload, $"Missing payload for {key}.");
			Assert.IsTrue(value.GetFirstRow().AsSpan().SequenceEqual(payload), $"Payload mismatch for {key}.");
			Assert.AreEqual(value.IsFinalized, actual.IsFinalized);
			Assert.AreEqual(value.LastLogWriteTimeUtc, actual.LastLogWriteTimeUtc);
		}
	}

	[TestMethod]
	public void NativeCapacityDoesNotRequireCompactCompatibility()
	{
		BlockPartitionStoreOptions options = new();
		Assert.IsTrue(options.MaxPartitionRecords > Array.MaxLength / DataStorePartitionKey.Length);
		Assert.AreEqual(939524096, options.MaxPartitionRecords);
		options.Validate();
		Assert.ThrowsExactly<ArgumentException>(() => (options with { TargetBlockBytes = int.MaxValue }).Validate());
	}

	[TestMethod]
	public void IndexRejectsNewKeysBeforeSplittingButAllowsUpdatesAndReinsertion()
	{
		BlockRecordIndex index = new(BlockRecordIndex.PageSize);
		for (int i = 0; i < BlockRecordIndex.PageSize; i++)
		{
			index.Set(Key(i), new(i, 0));
		}
		long capacity = index.Capacity;
		Assert.ThrowsExactly<PartitionCapacityException>(() => index.Set(Key(1000), new(1000, 0)));
		Assert.AreEqual(capacity, index.Capacity);
		Assert.AreEqual(BlockRecordIndex.PageSize, index.Count);
		Assert.IsFalse(index.TryGetValue(Key(1000), out _));
		index.Set(Key(0), new(-1, 0));
		Assert.IsTrue(index.TryGetValue(Key(0), out Location value));
		Assert.AreEqual(-1L, value.BlockId);
		Assert.IsTrue(index.Remove(Key(0)));
		index.Set(Key(1000), new(1000, 0));
		Assert.AreEqual(BlockRecordIndex.PageSize, index.Count);
	}

	[TestMethod]
	public void IndexCountOverflowRejectsBeforeLogicalOrStructuralMutation()
	{
		BlockRecordIndex index = new(int.MaxValue);
		index.Set(Key(0), new(1, 0));
		typeof(BlockRecordIndex).GetProperty(nameof(index.Count))!.SetValue(index, int.MaxValue);
		Assert.ThrowsExactly<PartitionCapacityException>(() => index.Set(Key(1), new(2, 0)));
		Assert.AreEqual(int.MaxValue, index.Count);
		Assert.IsFalse(index.TryGetValue(Key(1), out _));
		index.Set(Key(0), new(3, 0));
		Assert.IsTrue(index.TryGetValue(Key(0), out Location value));
		Assert.AreEqual(3L, value.BlockId);
	}

	[TestMethod]
	public void BulkBuiltIndexPreservesItsCapacityLimit()
	{
		BlockRecordIndex.Entry[] entries = [new(Key(0), new(1, 0)), new(Key(1), new(2, 0))];
		Assert.ThrowsExactly<PartitionCapacityException>(() => BlockRecordIndex.FromSorted(entries, maxRecords: 1));
		BlockRecordIndex index = BlockRecordIndex.FromSorted(entries, maxRecords: 2);
		Assert.ThrowsExactly<PartitionCapacityException>(() => index.Set(Key(2), new(3, 0)));
		index.Set(Key(0), new(4, 0));
		Assert.IsTrue(index.Remove(Key(1)));
		index.Set(Key(2), new(3, 0));
		Assert.AreEqual(2, index.Count);
	}

	[TestMethod]
	public void StoreCapacityFailurePreservesStateAndClearPreservesLimit()
	{
		BlockPartitionStore store = new(Settings(), new() { MaxPartitionRecords = 2 }, new());
		store.Upsert(Key(0), Value(0), deferMerge: true);
		store.Upsert(Key(1), Value(1), deferMerge: true);
		Assert.IsTrue(store.Drain());
		BlockStoreStatistics before = store.GetStatistics();
		Assert.ThrowsExactly<PartitionCapacityException>(() => store.Upsert(Key(2), Value(2)));
		Assert.AreEqual(before, store.GetStatistics());
		store.Upsert(Key(0), Value(3), deferMerge: true);
		store.Remove(Key(1), deferMerge: true);
		store.Upsert(Key(2), Value(2), deferMerge: true);
		AssertContents(store, new() { [Key(0)] = Value(3), [Key(2)] = Value(2) });
		store.Clear();
		store.Upsert(Key(0), Value(0), deferMerge: true);
		store.Upsert(Key(1), Value(1), deferMerge: true);
		Assert.ThrowsExactly<PartitionCapacityException>(() => store.Upsert(Key(2), Value(2)));
	}

	[TestMethod]
	public async Task BulkCapacityChecksSurvivorsAndFailureCanBeRetriedAsync()
	{
		BlockPartitionStore store = new(Settings(), new() { MaxPartitionRecords = 2 }, new());
		Task Replay(PartitionPayloadConsumer append)
		{
			for (int i = 0; i < 3; i++)
			{
				append(Key(i), Value(i).GetFirstRow(), 1000, true);
			}
			return Task.CompletedTask;
		}
		await Assert.ThrowsExactlyAsync<PartitionCapacityException>(() => store.BulkLoadPayloadsAsync<ReplayTestRecord>(Replay));
		Assert.IsTrue(store.IsEmpty);
		Assert.AreEqual(0L, store.GetStatistics().LogicalPayloadBytes);
		await store.BulkLoadPayloadsAsync<ReplayTestRecord>(async append =>
		{
			await Replay(append);
			append(Key(1), ReadOnlySpan<byte>.Empty, 1000, false);
		});
		Assert.AreEqual(2, store.Count);
		Assert.IsFalse(store.TryGetValue(Key(1), out _));
		Assert.ThrowsExactly<PartitionCapacityException>(() => store.Upsert(Key(3), Value(3)));
	}

	[TestMethod]
	public void ReplayCapacityIsIndependentOfSurvivorCapacityAndAllowsUpdatesAndDeletes()
	{
		using PartitionReplayBuffer replay = new(4, maxReplayRecords: 2);
		replay.Add<ReplayTestRecord>(Key(0), Value(0));
		replay.Add<ReplayTestRecord>(Key(1), Value(1));
		Assert.ThrowsExactly<PartitionCapacityException>(() => replay.Add<ReplayTestRecord>(Key(2), Value(2)));
		replay.Add<ReplayTestRecord>(Key(0), Value(3));
		replay.AddPayload<ReplayTestRecord>(Key(1), ReadOnlySpan<byte>.Empty, 1000, false);
		replay.Add<ReplayTestRecord>(Key(2), Value(2));
		Assert.ThrowsExactly<PartitionCapacityException>(() => replay.TakeEntries(maxRecords: 1));
		Assert.AreEqual(2, replay.TakeEntries().Length);
	}

	[TestMethod]
	public void IndexSplitsCoalescesAndOrdersFullKeys()
	{
		BlockRecordIndex index = new(int.MaxValue);
		Random random = new(117);
		int[] order = Enumerable.Range(0, 30000).OrderBy(_ => random.Next()).ToArray();
		foreach (int id in order)
		{
			index.Set(Key(id), new(id * 3L, 0));
		}
		Assert.AreEqual(order.Length, index.Count);
		Assert.IsTrue(index.Capacity <= 2L * order.Length + BlockRecordIndex.PageSize);
		BlockRecordIndex.Entry[] batch = new BlockRecordIndex.Entry[71];
		DataStorePartitionKey? after = null;
		int seen = 0, count;
		while ((count = index.CopyNext(after, batch)) != 0)
		{
			for (int i = 0; i < count; i++, seen++)
			{
				Assert.AreEqual(Key(seen), batch[i].Key);
				Assert.AreEqual(seen * 3L, batch[i].Value.BlockId);
			}
			after = batch[count - 1].Key;
		}
		Assert.AreEqual(order.Length, seen);
		foreach (int id in order)
		{
			Assert.IsTrue(index.TryGetValue(Key(id), out Location found));
			Assert.AreEqual(id * 3L, found.BlockId);
			Assert.IsTrue(index.Remove(Key(id)));
			Assert.IsFalse(index.TryGetValue(Key(id), out _));
		}
		Assert.AreEqual(0, index.Count);
		Assert.AreEqual((long)BlockRecordIndex.PageSize, index.Capacity);
		index.Set(Key(8), new(123, 0));
		Assert.IsTrue(index.TryGetValue(Key(8), out Location reinserted));
		Assert.AreEqual(123L, reinserted.BlockId);
	}

	[TestMethod]
	public void GeneratedHistoriesMatchCompactStoreAndReferenceMap()
	{
		BlockPartitionStore store = Store();
		CompactPartitionStore compact = new(Settings());
		Dictionary<DataStorePartitionKey, DataStorePartitionValue> expected = new();
		Random random = new(730);
		long reported = 0;
		for (int i = 0; i < 20000; i++)
		{
			DataStorePartitionKey key = Key(random.Next(1200));
			if (random.Next(5) == 0)
			{
				reported += store.Remove(key);
				compact.Remove(key);
				expected.Remove(key);
			}
			else
			{
				DataStorePartitionValue value = Value(i, random.Next(0, 1300), i + 1000);
				reported += store.Upsert(key, value);
				compact.Upsert(key, value);
				expected[key] = value;
			}
			if (i % 251 == 0)
			{
				AssertContents(store, expected);
				Assert.AreEqual(expected.Values.Sum(value => (long)value.Size), reported);
				foreach ((DataStorePartitionKey known, DataStorePartitionValue value) in expected)
				{
					Assert.IsTrue(compact.TryGetValue(known, out DataStorePartitionValue control));
					byte[] payload = control.GetFirstRow();
					Assert.IsNotNull(payload, $"Missing compact payload for {known}.");
					Assert.IsTrue(value.GetFirstRow().AsSpan().SequenceEqual(payload), $"Compact payload mismatch for {known}.");
					Assert.AreEqual(value.LastLogWriteTimeUtc, control.LastLogWriteTimeUtc);
					Assert.AreEqual(value.IsFinalized, control.IsFinalized);
				}
			}
		}
		Assert.IsTrue(store.Drain());
		AssertContents(store, expected);
		Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
		Assert.AreEqual(0, store.GetStatistics().PendingEntries);
	}

	[TestMethod]
	public void BulkBuiltIndexSupportsSplitsUpdatesAndCompleteRemoval()
	{
		const int Count = 9000;
		BlockRecordIndex.Entry[] entries = Enumerable.Range(0, Count)
			.Select(i => new BlockRecordIndex.Entry(Key(2 * i), new(i, 0))).ToArray();
		BlockRecordIndex index = BlockRecordIndex.FromSorted(entries);
		Random random = new(731);
		int[] order = Enumerable.Range(0, Count * 2).OrderBy(_ => random.Next()).ToArray();
		foreach (int i in order)
		{
			index.Set(Key(i), new(i * 7L, 0));
		}
		Assert.AreEqual(Count * 2, index.Count);
		foreach (int i in order)
		{
			Assert.IsTrue(index.TryGetValue(Key(i), out Location value));
			Assert.AreEqual(i * 7L, value.BlockId);
			Assert.IsTrue(index.Remove(Key(i)));
		}
		Assert.AreEqual(0, index.Count);
		Assert.AreEqual((long)BlockRecordIndex.PageSize, index.Capacity);
		index.Set(Key(5), new(17, 0));
		Assert.IsTrue(index.TryGetValue(Key(5), out Location reinserted));
		Assert.AreEqual(17L, reinserted.BlockId);
	}

	[TestMethod]
	public void BulkIndexRejectsDuplicateAndDecreasingKeys()
	{
		BlockRecordIndex.Entry first = new(Key(1), new(1, 0));
		BlockRecordIndex.Entry second = new(Key(2), new(2, 0));
		Assert.ThrowsExactly<ArgumentException>(() => BlockRecordIndex.FromSorted(new[] { first, first }));
		Assert.ThrowsExactly<ArgumentException>(() => BlockRecordIndex.FromSorted(new[] { second, first }));
		Assert.AreEqual(0, BlockRecordIndex.FromSorted(Array.Empty<BlockRecordIndex.Entry>()).Count);
	}

	[TestMethod]
	public async Task DirectBulkLoadResolvesRecycledPayloadsAndSpanningValuesAsync()
	{
		BlockPartitionStore store = Store(target: 65536);
		Dictionary<DataStorePartitionKey, DataStorePartitionValue> expected = new();
		await store.BulkLoadPayloadsAsync<ReplayTestRecord>(append =>
		{
			byte[] reused = new byte[1003];
			for (int i = 0; i < 3000; i++)
			{
				reused.AsSpan().Fill((byte)i);
				long ticks = 10000 - i; // Replay order wins even when timestamps move backwards.
				DataStorePartitionKey key = Key(i % 1500);
				expected[key] = new(reused.ToArray(), (i & 1) == 0, new DateTime(ticks, DateTimeKind.Utc));
				append(key, reused, ticks, (i & 1) == 0);
			}
			reused.AsSpan().Clear();
			append(Key(0), ReadOnlySpan<byte>.Empty, 2000, true);
			expected.Remove(Key(0));
			DataStorePartitionValue big = Value(42, 1024 * 1024 + 17, 17);
			append(Key(1), big.GetFirstRow(), 17, big.IsFinalized);
			expected[Key(1)] = big;
			DataStorePartitionValue small = Value(5, 17, 3);
			append(Key(2), small.GetFirstRow(), 3, small.IsFinalized);
			expected[Key(2)] = small;
			append(Key(0), small.GetFirstRow(), 3, small.IsFinalized);
			expected[Key(0)] = small;
			return Task.CompletedTask;
		});
		AssertContents(store, expected);
		Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
		Assert.AreEqual(0, store.GetStatistics().PendingEntries);
		Assert.AreEqual(0L, store.GetStatistics().CompactionCount);
		Assert.AreEqual(store.GetStatistics().LogicalPayloadBytes, store.LastBulkLoad!.PackedPayloadBytes);
		// The final index and blocks remain fully mutable through the ordinary path.
		for (int i = 0; i < 2000; i++)
		{
			if (i % 3 == 0)
			{
				store.Remove(Key(i));
				expected.Remove(Key(i));
			}
			else
			{
				DataStorePartitionValue value = Value(i, 25, 101);
				store.Upsert(Key(i), value);
				expected[Key(i)] = value;
			}
		}
		Assert.IsTrue(await store.DrainAsync());
		AssertContents(store, expected);
	}

	[TestMethod]
	public async Task DirectBulkFailureCancellationAndAdmissionLeaveStoreRetryableAsync()
	{
		BlockMaintenanceBudget budget = new();
		BlockPartitionStore store = Store(budget: budget);
		Task Replay(PartitionPayloadConsumer append)
		{
			append(Key(1), Value(1).GetFirstRow(), 1000, false);
			return Task.CompletedTask;
		}
		await Assert.ThrowsExactlyAsync<IOException>(() => store.BulkLoadPayloadsAsync<ReplayTestRecord>(append =>
		{
			append(Key(1), Value(1).GetFirstRow(), 1000, false);
			throw new IOException("injected replay failure");
		}));
		Assert.IsTrue(store.IsEmpty);
		using (BlockMaintenanceBudget.Lease held = budget.TryReserve(1)!)
		{
			using CancellationTokenSource pressure = new();
			Task load = store.BulkLoadPayloadsAsync<ReplayTestRecord>(Replay, token: pressure.Token);
			Assert.IsFalse(load.IsCompleted);
			await pressure.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => load);
		}
		Assert.IsTrue(store.IsEmpty);
		using CancellationTokenSource stop = new();
		store.BeforeBulkPublish = stop.Cancel;
		await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => store.BulkLoadPayloadsAsync<ReplayTestRecord>(Replay, token: stop.Token));
		Assert.IsTrue(store.IsEmpty);
		Assert.IsNull(store.LastBulkLoad);
		Assert.AreEqual(0L, budget.Usage.ScratchBytes);
		store.BeforeBulkPublish = null;
		await store.BulkLoadPayloadsAsync<ReplayTestRecord>(Replay);
		AssertContents(store, new() { [Key(1)] = Value(1) });
	}

	[TestMethod]
	public void FlushCopiesRecentChangesAndNoOpTouchesDoNotAdvanceCadence()
	{
		BlockPartitionStore store = Store(cadence: 4, target: 64 * 1024);
		for (int i = 0; i < 10000; i++)
		{
			store.Upsert(Key(i), Value(i, 1000), deferMerge: true);
		}
		Assert.IsTrue(store.Drain());
		BlockStoreStatistics before = store.GetStatistics();
		for (int i = 0; i < 1000; i++)
		{
			Assert.AreEqual(0L, store.Upsert(Key(i), Value(i, 1000)));
		}
		Assert.AreEqual(before.FlushCount, store.MergeCount);
		for (int i = 0; i < 4; i++)
		{
			store.Upsert(Key(i * 100), Value(10000 + i, 1000, ticks: 9000), deferMerge: true);
		}
		Assert.IsTrue(store.IsFoldDue());
		store.MergeIfDue();
		BlockStoreStatistics after = store.GetStatistics();
		Assert.AreEqual(4000L, after.FlushCopiedBytes - before.FlushCopiedBytes);
		Assert.AreEqual(0L, after.CompactionCopiedBytes - before.CompactionCopiedBytes);
		Assert.AreEqual(before.LogicalPayloadBytes, after.LogicalPayloadBytes);
		Assert.AreEqual(0, after.PendingEntries);
	}

	[TestMethod]
	public void ByteTriggerFlushesButPartialReclamationWaitsForMaintenance()
	{
		BlockPartitionStore store = Store(cadence: 100000, bytes: 1000);
		for (int i = 0; i < 10; i++)
		{
			store.Upsert(Key(i), Value(i), deferMerge: true);
		}
		Assert.IsTrue(store.IsFoldDue());
		Assert.AreEqual(0L, store.MergeCount);
		store.MergeIfDue();
		Assert.AreEqual(1L, store.MergeCount);
		for (int i = 0; i < 4; i++)
		{
			store.Remove(Key(i), deferMerge: true);
		}
		Assert.IsFalse(store.IsFoldDue(), "Obsolete storage must wait for explicit maintenance.");
		store.MergeIfDue();
		Assert.AreEqual(1L, store.MergeCount);
		Assert.AreEqual(400L, store.GetStatistics().ObsoletePayloadBytes);
		Assert.AreEqual(0L, store.GetStatistics().CompactionCount);
		Assert.IsTrue(store.Drain());
		Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
		Assert.IsTrue(store.GetStatistics().CompactionCount > 0);
	}

	[TestMethod]
	public void ExpiryReclaimsFullyDeadBlocksImmediatelyAndPartialBlocksAtMaintenance()
	{
		BlockPartitionStore store = Store(cadence: 1000, target: 400);
		for (int i = 0; i < 12; i++)
		{
			store.Upsert(Key(i), Value(i), deferMerge: true);
		}
		Assert.IsTrue(store.Drain());
		Assert.AreEqual(3, store.GetStatistics().Blocks);
		// Retire one whole block, then leave two partial blocks through a skipped maintenance boundary.
		for (int i = 0; i < 4; i++)
		{
			store.Remove(Key(i));
		}
		Assert.AreEqual(2, store.GetStatistics().Blocks);
		Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
		store.Remove(Key(4));
		store.Remove(Key(8));
		store.MergeIfDue();
		Assert.AreEqual(200L, store.GetStatistics().ObsoletePayloadBytes);
		Assert.AreEqual(0L, store.GetStatistics().CompactionCount);
		Assert.IsTrue(store.Drain());
		Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
		Assert.AreEqual(600L, store.GetStatistics().CompactionCopiedBytes);
		AssertContents(store, Enumerable.Range(5, 7).Where(i => i != 8).ToDictionary(Key, i => Value(i)));
	}

	[TestMethod]
	public void RefreshAndFinalizationPreservePackedPayloadAndDoNotAdvanceCadence()
	{
		BlockPartitionStore store = Store(cadence: 1);
		store.Upsert(Key(1), Value(1));
		BlockStoreStatistics before = store.GetStatistics();
		DataStorePartitionValue latest = default;
		for (int i = 0; i < 1000; i++)
		{
			latest = new(Value(1).GetFirstRow(), (i & 1) == 0, new DateTime(2000 + i, DateTimeKind.Utc));
			Assert.AreEqual(0L, store.Upsert(Key(1), latest));
		}
		AssertContents(store, new() { [Key(1)] = latest });
		BlockStoreStatistics after = store.GetStatistics();
		Assert.AreEqual(before.FlushCount, after.FlushCount);
		Assert.AreEqual(before.FlushCopiedBytes, after.FlushCopiedBytes);
		Assert.AreEqual(0L, after.ObsoletePayloadBytes);
		Assert.AreEqual(0, after.PendingEntries);
		Assert.AreEqual(1000L, after.MetadataUpdates);
		Assert.IsFalse(store.IsFoldDue());
	}

	[TestMethod]
	public async Task MetadataUpdateDuringFlushPreservesNewerStateAsync()
	{
		BlockPartitionStore store = Store(cadence: 1000);
		store.Upsert(Key(1), Value(1), deferMerge: true);
		DataStorePartitionValue latest = new(Value(1).GetFirstRow(), true, new DateTime(9000, DateTimeKind.Utc));
		using ManualResetEventSlim captured = new(), resume = new();
		store.BeforeFlushPublish = () =>
		{
			captured.Set();
			Assert.IsTrue(resume.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<bool> flush = Task.Run(() => store.Drain());
		try
		{
			Assert.IsTrue(captured.Wait(TimeSpan.FromSeconds(10)));
			Assert.AreEqual(0L, store.Upsert(Key(1), latest, deferMerge: true));
		}
		finally
		{
			resume.Set();
		}
		Assert.IsTrue(await flush);
		AssertContents(store, new() { [Key(1)] = latest });
		Assert.AreEqual(1, store.GetStatistics().PendingEntries);
		store.BeforeFlushPublish = null;
		Assert.IsTrue(await store.DrainAsync());
		AssertContents(store, new() { [Key(1)] = latest });
		Assert.IsTrue(store.GetStatistics().PendingCapacity <= 3, "A drained store must release peak dictionary capacity.");
	}

	[TestMethod]
	public async Task MetadataUpdateDuringCompactionSurvivesPublicationAsync()
	{
		BlockPartitionStore store = Store(cadence: 1000);
		store.Upsert(Key(1), Value(1), deferMerge: true);
		store.Upsert(Key(2), Value(2), deferMerge: true);
		Assert.IsTrue(await store.DrainAsync());
		store.Remove(Key(2), deferMerge: true);
		DataStorePartitionValue latest = new(Value(1).GetFirstRow(), true, new DateTime(9000, DateTimeKind.Utc));
		using ManualResetEventSlim captured = new(), resume = new();
		store.BeforeCompactionPublish = () =>
		{
			captured.Set();
			Assert.IsTrue(resume.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<bool> compaction = Task.Run(() => store.Drain());
		try
		{
			Assert.IsTrue(captured.Wait(TimeSpan.FromSeconds(10)));
			Assert.AreEqual(0L, store.Upsert(Key(1), latest, deferMerge: true));
		}
		finally
		{
			resume.Set();
		}
		Assert.IsTrue(await compaction);
		AssertContents(store, new() { [Key(1)] = latest });
		Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
		Assert.AreEqual(0, store.GetStatistics().PendingEntries);
	}

	[TestMethod]
	public async Task ReaderCapturesConsistentMetadataWhileRefreshChangesPackedRowAsync()
	{
		BlockPartitionStore store = Store();
		store.Upsert(Key(1), Value(1), deferMerge: true);
		Assert.IsTrue(await store.DrainAsync());
		using ManualResetEventSlim captured = new(), resume = new();
		store.AfterReadCapture = () =>
		{
			captured.Set();
			Assert.IsTrue(resume.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<DataStorePartitionValue> read = Task.Run(() =>
		{
			Assert.IsTrue(store.TryGetValue(Key(1), out DataStorePartitionValue value));
			return value;
		});
		DataStorePartitionValue latest = new(Value(1).GetFirstRow(), true, new DateTime(9000, DateTimeKind.Utc));
		try
		{
			Assert.IsTrue(captured.Wait(TimeSpan.FromSeconds(10)));
			store.Upsert(Key(1), latest);
		}
		finally
		{
			resume.Set();
		}
		DataStorePartitionValue original = await read;
		Assert.AreEqual(Value(1).LastLogWriteTimeUtc, original.LastLogWriteTimeUtc);
		Assert.AreEqual(Value(1).IsFinalized, original.IsFinalized);
		store.AfterReadCapture = null;
		AssertContents(store, new() { [Key(1)] = latest });
	}

	[TestMethod]
	public async Task LaterVersionsIncludingDeleteReinsertWinDuringFlushAsync()
	{
		BlockPartitionStore store = Store(cadence: 1000);
		store.Upsert(Key(1), Value(1), deferMerge: true);
		store.Upsert(Key(2), Value(2), deferMerge: true);
		using ManualResetEventSlim captured = new(), resume = new();
		store.BeforeFlushPublish = () =>
		{
			captured.Set();
			Assert.IsTrue(resume.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<bool> flush = Task.Run(() => store.Drain());
		try
		{
			Assert.IsTrue(captured.Wait(TimeSpan.FromSeconds(10)));
			store.Remove(Key(1), deferMerge: true);
			store.Upsert(Key(1), Value(1), deferMerge: true); // same content and timestamp, but a later publication
			store.Remove(Key(2), deferMerge: true);
			store.Upsert(Key(3), Value(3), deferMerge: true);
		}
		finally
		{
			resume.Set();
		}
		Assert.IsTrue(await flush);
		Assert.AreEqual(3, store.GetStatistics().PendingEntries);
		store.BeforeFlushPublish = null;
		Assert.IsTrue(await store.DrainAsync());
		AssertContents(store, new() { [Key(1)] = Value(1), [Key(3)] = Value(3) });
		Assert.IsFalse(store.TryGetValue(Key(2), out _));
	}

	[TestMethod]
	public async Task ClearInvalidatesAnUnpublishedFlushAsync()
	{
		BlockPartitionStore store = Store();
		store.Upsert(Key(1), Value(1), deferMerge: true);
		using ManualResetEventSlim captured = new(), resume = new();
		store.BeforeFlushPublish = () =>
		{
			captured.Set();
			Assert.IsTrue(resume.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<bool> flush = Task.Run(() => store.Drain());
		try
		{
			Assert.IsTrue(captured.Wait(TimeSpan.FromSeconds(10)));
			store.Clear();
			store.Upsert(Key(2), Value(2), deferMerge: true);
		}
		finally
		{
			resume.Set();
		}
		await flush;
		AssertContents(store, new() { [Key(2)] = Value(2) });
		Assert.AreEqual(0, store.GetStatistics().Blocks);
	}

	[TestMethod]
	public async Task CompactionCannotOverwriteConcurrentMutationsAsync()
	{
		BlockPartitionStore store = Store(cadence: 1000);
		for (int i = 0; i < 4; i++)
		{
			store.Upsert(Key(i), Value(i), deferMerge: true);
		}
		Assert.IsTrue(await store.DrainAsync());
		store.Remove(Key(0), deferMerge: true);
		using ManualResetEventSlim captured = new(), resume = new();
		store.BeforeCompactionPublish = () =>
		{
			captured.Set();
			Assert.IsTrue(resume.Wait(TimeSpan.FromSeconds(10)));
		};
		Task compaction = Task.Run(() => store.Drain());
		try
		{
			Assert.IsTrue(captured.Wait(TimeSpan.FromSeconds(10)));
			store.Upsert(Key(1), Value(50), deferMerge: true);
			store.Remove(Key(2), deferMerge: true);
			store.Upsert(Key(2), Value(60), deferMerge: true);
		}
		finally
		{
			resume.Set();
		}
		await compaction;
		AssertContents(store, new() { [Key(1)] = Value(50), [Key(2)] = Value(60), [Key(3)] = Value(3) });
		store.BeforeCompactionPublish = null;
		Assert.IsTrue(await store.DrainAsync());
		Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
	}

	[TestMethod]
	public async Task CapturedReaderOwnsRetiredBlockUntilCopyCompletesAsync()
	{
		BlockMaintenanceBudget budget = new();
		BlockPartitionStore store = Store(budget: budget);
		store.Upsert(Key(1), Value(1, 20000), deferMerge: true);
		Assert.IsTrue(await store.DrainAsync());
		using ManualResetEventSlim captured = new(), resume = new();
		store.AfterReadCapture = () =>
		{
			captured.Set();
			Assert.IsTrue(resume.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<DataStorePartitionValue> read = Task.Run(() =>
		{
			Assert.IsTrue(store.TryGetValue(Key(1), out DataStorePartitionValue value));
			return value;
		});
		try
		{
			Assert.IsTrue(captured.Wait(TimeSpan.FromSeconds(10)));
			store.Clear();
			Assert.IsTrue(budget.Usage.RetiredBytes >= 20000);
			store.Upsert(Key(1), Value(2, 20000), deferMerge: true);
			Assert.IsTrue(await store.DrainAsync());
		}
		finally
		{
			resume.Set();
		}
		CollectionAssert.AreEqual(Value(1, 20000).GetFirstRow(), (await read).GetFirstRow());
		Assert.AreEqual(0L, budget.Usage.RetiredBytes);
		store.AfterReadCapture = null;
		Assert.IsTrue(store.TryGetValue(Key(1), out DataStorePartitionValue latest));
		CollectionAssert.AreEqual(Value(2, 20000).GetFirstRow(), latest.GetFirstRow());
	}

	[TestMethod]
	public void DeniedScratchPreservesPendingValuesAndRetrySucceeds()
	{
		BlockMaintenanceBudget budget = new(8192);
		BlockPartitionStore store = Store(cadence: 1, budget: budget);
		using (BlockMaintenanceBudget.Lease? reservation = budget.TryReserve(8192))
		{
			Assert.IsNotNull(reservation);
			store.Upsert(Key(1), Value(1));
			Assert.IsTrue(store.TryGetValue(Key(1), out _));
			Assert.AreEqual(1, store.GetStatistics().PendingEntries);
			Assert.AreEqual(0L, store.MergeCount);
			Assert.IsTrue(store.GetStatistics().AdmissionDenials > 0);
		}
		Assert.IsTrue(store.Drain());
		Assert.AreEqual(0L, budget.Usage.ScratchBytes);
		Assert.AreEqual(0, budget.Usage.Operations);
	}

	[TestMethod]
	public async Task RetiredReaderBytesPreventAdditionalMaintenanceUntilReleasedAsync()
	{
		BlockMaintenanceBudget budget = new(2000);
		BlockPartitionStore store = Store(cadence: 1, budget: budget);
		store.Upsert(Key(1), Value(1, 700));
		using ManualResetEventSlim captured = new(), resume = new();
		store.AfterReadCapture = () =>
		{
			captured.Set();
			Assert.IsTrue(resume.Wait(TimeSpan.FromSeconds(10)));
		};
		Task read = Task.Run(() => Assert.IsTrue(store.TryGetValue(Key(1), out _)));
		try
		{
			Assert.IsTrue(captured.Wait(TimeSpan.FromSeconds(10)));
			store.Upsert(Key(1), Value(2, 700));
			Assert.IsTrue(budget.Usage.RetiredBytes >= 700);
			Assert.AreEqual(1, store.GetStatistics().PendingEntries);
			Assert.AreEqual(1L, store.MergeCount);
			Assert.IsTrue(store.GetStatistics().AdmissionDenials > 0);
		}
		finally
		{
			resume.Set();
		}
		await read;
		store.AfterReadCapture = null;
		Assert.IsTrue(await store.DrainAsync());
		AssertContents(store, new() { [Key(1)] = Value(2, 700) });
		Assert.AreEqual(0L, budget.Usage.RetiredBytes);
	}

	[TestMethod]
	public void FailureAfterOnePublishedBlockKeepsRemainingBatchRetryable()
	{
		BlockPartitionStore store = Store(target: 100);
		for (int i = 0; i < 3; i++)
		{
			store.Upsert(Key(i), Value(i), deferMerge: true);
		}
		int attempts = 0;
		store.BeforeFlushPublish = () =>
		{
			if (++attempts == 2)
			{
				throw new IOException("second block failed");
			}
		};
		Assert.ThrowsExactly<IOException>(() => store.Drain());
		Assert.AreEqual(1L, store.MergeCount);
		Assert.AreEqual(2, store.GetStatistics().PendingEntries);
		AssertContents(store, new() { [Key(0)] = Value(0), [Key(1)] = Value(1), [Key(2)] = Value(2) });
		store.BeforeFlushPublish = null;
		Assert.IsTrue(store.Drain());
		Assert.AreEqual(400L, store.GetStatistics().FlushCopiedBytes);
		Assert.AreEqual(0, store.GetStatistics().PendingEntries);
	}

	[TestMethod]
	public void OversizedRecordUsesDedicatedBlockAndImpossibleReservationFailsWithoutLoss()
	{
		BlockPartitionStore store = Store(target: 64);
		store.Upsert(Key(1), Value(1, 100000), deferMerge: true);
		Assert.IsTrue(store.Drain());
		AssertContents(store, new() { [Key(1)] = Value(1, 100000) });
		BlockMaintenanceBudget budget = new(1000);
		BlockPartitionStore limited = Store(budget: budget);
		limited.Upsert(Key(1), Value(1, 1000), deferMerge: true);
		Assert.ThrowsExactly<InvalidOperationException>(() => limited.Drain());
		AssertContents(limited, new() { [Key(1)] = Value(1, 1000) });
		Assert.AreEqual(0L, budget.Usage.ScratchBytes);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task AdmittedOversizedRecordCanBeReloadedAsync(bool disk)
	{
		const long allowance = 16L * 1024 * 1024;
		DataStoreSettings settings = new() { BlockPartitions = new() { Enabled = true, MaintenanceBytes = allowance } };
		IOptionsMonitor<DataStoreSettings> monitor = Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == settings);
		BlockPartitionStoreOptions options = PartitionStoreSelection.Resolve(settings, hasSortKey: false).BlockOptions;
		BlockMaintenanceBudget budget = new(allowance);
		BlockPartitionStore foreground = new(monitor, options, budget);
		Dictionary<DataStorePartitionKey, DataStorePartitionValue> expected = new()
		{
			[Key(0)] = Value(0),
			[Key(1)] = Value(1, 17 * 1024 * 1024),
			[Key(2)] = Value(2),
		};
		foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in expected)
		{
			using BlockPartitionStore.WriteReservation admission = foreground.ReserveWrite(key, value.GetFirstRow());
			admission.Publish(value);
			Assert.IsTrue(await foreground.DrainAsync());
		}
		AssertContents(foreground, expected);
		foreground.Clear();
		BlockPartitionStore reloaded = new(monitor, options, budget);
		string root = Directory.CreateTempSubdirectory("jupiter-block-oversized-").FullName;
		async IAsyncEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Replay()
		{
			foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in expected)
			{
				yield return (key, value);
			}
			await Task.CompletedTask;
		}
		try
		{
			long bytes = disk
				? await reloaded.BulkLoadFromDiskAsync<ReplayTestRecord>(Replay(), new(), root, NullLogger.Instance, token: default)
				: await reloaded.BulkLoadAsync<ReplayTestRecord>(Replay());
			Assert.AreEqual(expected.Values.Sum(v => (long)v.GetFirstRow().Length), bytes);
			AssertContents(reloaded, expected);
			Assert.AreEqual((0L, 0L, 0), budget.Usage);
			if (disk)
			{
				Assert.AreEqual(0, Directory.GetFiles(PartitionReplaySpool.GetDirectory(root)).Length);
			}
		}
		finally
		{
			reloaded.Clear();
			Directory.Delete(root, true);
		}
	}

	[TestMethod]
	public async Task OversizedConstructionWaitsForOtherWorkAndRetiredReadersAsync()
	{
		BlockMaintenanceBudget budget = new(1000, maxOperations: 3);
		using CancellationTokenSource deadline = new(TimeSpan.FromSeconds(10));
		using (BlockMaintenanceBudget.Lease ordinary = budget.TryReserve(1)!)
		{
			using CancellationTokenSource cancellation = new();
			Task<BlockMaintenanceBudget.Lease> blocked = budget.ReserveAsync(2000, cancellation.Token, allowOversizedRecord: true).AsTask();
			Assert.AreEqual(1, budget.WaitingOperations);
			Assert.IsFalse(blocked.IsCompleted);
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => blocked);
		}
		budget.AddRetired(1);
		Task<BlockMaintenanceBudget.Lease> waiting = budget.ReserveAsync(2000, deadline.Token, allowOversizedRecord: true).AsTask();
		Assert.AreEqual(1, budget.WaitingOperations);
		Assert.IsFalse(waiting.IsCompleted, "A retained reader must also leave before oversized construction starts.");
		budget.AddRetired(-1);
		using (BlockMaintenanceBudget.Lease oversized = await waiting)
		{
			Assert.AreEqual((2000L, 0L, 1), budget.Usage, "Account the full allocation, including the bytes above the allowance.");
			Assert.IsNull(budget.TryReserve(1));
			using CancellationTokenSource cancellation = new();
			Task<BlockMaintenanceBudget.Lease> second = budget.ReserveAsync(2000, cancellation.Token, allowOversizedRecord: true).AsTask();
			Assert.AreEqual(1, budget.WaitingOperations);
			Assert.IsFalse(second.IsCompleted, "Only one oversized construction may run, even with concurrency above one.");
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => second);
			Assert.AreEqual(0, budget.WaitingOperations);
			Assert.AreEqual((2000L, 0L, 1), budget.Usage);
		}
		Assert.AreEqual((0L, 0L, 0), budget.Usage);
		Assert.ThrowsExactly<InvalidOperationException>(() => budget.TryReserve(2000));
		using BlockMaintenanceBudget.Lease retry = await budget.ReserveAsync(2000, deadline.Token, allowOversizedRecord: true);
	}

	[TestMethod]
	public void CancellationAndFailedCompactionLeaveRetryableState()
	{
		BlockMaintenanceBudget budget = new();
		BlockPartitionStore store = Store(budget: budget);
		for (int i = 0; i < 4; i++)
		{
			store.Upsert(Key(i), Value(i), deferMerge: true);
		}
		using CancellationTokenSource cancellation = new();
		store.BeforeFlushPublish = cancellation.Cancel;
		Assert.ThrowsExactly<OperationCanceledException>(() => store.Drain(cancellation.Token));
		Assert.AreEqual(4, store.GetStatistics().PendingEntries);
		Assert.AreEqual(400L, store.GetStatistics().FlushCopiedBytes, "Abandoned output still incurred copying.");
		Assert.AreEqual(0L, budget.Usage.ScratchBytes);
		store.BeforeFlushPublish = null;
		Assert.IsTrue(store.Drain());
		store.Remove(Key(0), deferMerge: true);
		store.BeforeCompactionPublish = () => throw new IOException("injected packing failure");
		Assert.ThrowsExactly<IOException>(() => store.Drain());
		AssertContents(store, new() { [Key(1)] = Value(1), [Key(2)] = Value(2), [Key(3)] = Value(3) });
		Assert.AreEqual(0L, budget.Usage.ScratchBytes);
		Assert.AreEqual(0L, budget.Usage.RetiredBytes);
		store.BeforeCompactionPublish = null;
		Assert.IsTrue(store.Drain());
		Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
	}

	[TestMethod]
	public async Task HandoffWaitsForCapturedCohortWithoutWaitingForLaterArrivalsAsync()
	{
		BlockReaderHandoff handoff = new();
		int first = handoff.Enter(), second = handoff.Enter();
		using ManualResetEventSlim waiting = new();
		handoff.BeforeWait = waiting.Set;
		Task writer = Task.Run(() => handoff.Wait(CancellationToken.None));
		Assert.IsTrue(waiting.Wait(TimeSpan.FromSeconds(10)));
		int later = handoff.Enter();
		Assert.AreNotEqual(first, later);
		handoff.Exit(first);
		Assert.IsFalse(writer.IsCompleted, "The second reader from the captured cohort has not finished.");
		handoff.Exit(second);
		await writer.WaitAsync(TimeSpan.FromSeconds(10));
		Assert.AreEqual((1L, 2L, 1), handoff.GetStatistics());
		handoff.Exit(later);
		handoff.Wait(CancellationToken.None);
		Assert.AreEqual((1L, 2L, 0), handoff.GetStatistics());
	}

	[TestMethod]
	public async Task CanceledHandoffRetainsOldCohortForRetryAsync()
	{
		BlockReaderHandoff handoff = new();
		using CancellationTokenSource cancellation = new();
		using AutoResetEvent waiting = new(false);
		handoff.BeforeWait = () => waiting.Set();
		int old = handoff.Enter();
		Task writer = Task.Run(() => handoff.Wait(cancellation.Token));
		Assert.IsTrue(waiting.WaitOne(TimeSpan.FromSeconds(10)));
		int next = handoff.Enter();
		await cancellation.CancelAsync();
		await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => writer.WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.AreEqual((1L, 1L, 2), handoff.GetStatistics());
		Task retry = Task.Run(() => handoff.Wait(CancellationToken.None));
		Assert.IsTrue(waiting.WaitOne(TimeSpan.FromSeconds(10)));
		Assert.AreEqual(1L, handoff.GetStatistics().Handoffs, "The old cohort must drain before its slot can be reused.");
		handoff.Exit(old);
		Assert.IsTrue(SpinWait.SpinUntil(() => handoff.GetStatistics().Handoffs == 2, TimeSpan.FromSeconds(10)));
		Assert.IsFalse(retry.IsCompleted);
		handoff.Exit(next);
		await retry.WaitAsync(TimeSpan.FromSeconds(10));
		Assert.AreEqual((2L, 2L, 0), handoff.GetStatistics());
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(true, false)]
	[DataRow(false, true)]
	[DataRow(true, true)]
	public async Task PublicationHandoffWaitsForReaderCaptureButNotPayloadCopyAsync(bool compact, bool contentionOnly)
	{
		BlockMaintenanceBudget budget = new();
		BlockPartitionStore store = PublicationStore(compact, budget, out Dictionary<DataStorePartitionKey, DataStorePartitionValue> expected, handoff: true, contentionOnly: contentionOnly);
		using ManualResetEventSlim batch = new(), resumeWriter = new(), admitted = new(), resumeCapture = new(), captured = new(), resumeCopy = new();
		SetPublicationSeam(store, compact, () =>
		{
			batch.Set();
			Assert.IsTrue(resumeWriter.Wait(TimeSpan.FromSeconds(10)));
		});
		Task<bool> writer = Task.Run(() => store.Drain());
		Task<DataStorePartitionValue>? reader = null;
		int first = compact ? 1 : 0;
		try
		{
			Assert.IsTrue(batch.Wait(TimeSpan.FromSeconds(10)));
			store.AfterReadAdmission = () =>
			{
				admitted.Set();
				Assert.IsTrue(resumeCapture.Wait(TimeSpan.FromSeconds(10)));
			};
			store.AfterReadCapture = () =>
			{
				captured.Set();
				Assert.IsTrue(resumeCopy.Wait(TimeSpan.FromSeconds(10)));
			};
			reader = StartAdmittedRead(store, contentionOnly, admitted, () =>
			{
				Assert.IsTrue(store.TryGetValue(Key(first), out DataStorePartitionValue value));
				return value;
			});
			Assert.IsTrue(admitted.Wait(TimeSpan.FromSeconds(10)));
			resumeWriter.Set();
			Assert.IsTrue(SpinWait.SpinUntil(() => store.GetStatistics().ReaderHandoffs == 1, TimeSpan.FromSeconds(10)));
			Assert.IsFalse(writer.IsCompleted);
			Assert.AreEqual(compact ? 0 : 6, store.GetStatistics().PendingEntries);
			resumeCapture.Set();
			Assert.IsTrue(captured.Wait(TimeSpan.FromSeconds(10)));
			Assert.IsTrue(await writer.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.IsFalse(reader.IsCompleted, "Payload copying must not extend the maintenance handoff.");
			Assert.AreEqual(0, store.GetStatistics().ReadersAwaitingCapture);
			Assert.AreEqual(1L, store.GetStatistics().HandedOffReaders);
			Assert.AreEqual((0L, 0L, 0), budget.Usage);
		}
		finally
		{
			resumeWriter.Set();
			resumeCapture.Set();
			resumeCopy.Set();
		}
		Assert.IsNotNull(reader);
		CollectionAssert.AreEqual(Value(first).GetFirstRow(), (await reader).GetFirstRow());
		store.AfterReadAdmission = store.AfterReadCapture = null;
		AssertContents(store, expected);
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(true, false)]
	[DataRow(false, true)]
	[DataRow(true, true)]
	public async Task CancellationDuringHandoffAndClearDoNotStrandReaderAccountingAsync(bool compact, bool contentionOnly)
	{
		BlockMaintenanceBudget budget = new();
		BlockPartitionStore store = PublicationStore(compact, budget, out _, handoff: true, contentionOnly: contentionOnly);
		using CancellationTokenSource cancellation = new();
		using ManualResetEventSlim batch = new(), resumeWriter = new(), admitted = new(), resumeReader = new();
		SetPublicationSeam(store, compact, () =>
		{
			batch.Set();
			Assert.IsTrue(resumeWriter.Wait(TimeSpan.FromSeconds(10)));
		});
		Task<bool> writer = Task.Run(() => store.Drain(cancellation.Token));
		Task<bool>? reader = null;
		try
		{
			Assert.IsTrue(batch.Wait(TimeSpan.FromSeconds(10)));
			store.AfterReadAdmission = () =>
			{
				admitted.Set();
				Assert.IsTrue(resumeReader.Wait(TimeSpan.FromSeconds(10)));
			};
			reader = StartAdmittedRead(store, contentionOnly, admitted, () => store.TryGetValue(Key(compact ? 1 : 0), out _));
			Assert.IsTrue(admitted.Wait(TimeSpan.FromSeconds(10)));
			resumeWriter.Set();
			Assert.IsTrue(SpinWait.SpinUntil(() => store.GetStatistics().ReaderHandoffs == 1, TimeSpan.FromSeconds(10)));
			await cancellation.CancelAsync();
			await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => writer.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.AreEqual((0L, 0L, 0), budget.Usage);
			store.Clear();
			store.Upsert(Key(99), Value(99), deferMerge: true);
			Assert.AreEqual(1, store.GetStatistics().ReadersAwaitingCapture);
		}
		finally
		{
			resumeWriter.Set();
			resumeReader.Set();
		}
		Assert.IsNotNull(reader);
		Assert.IsFalse(await reader);
		store.AfterReadAdmission = null;
		SetPublicationSeam(store, compact, null);
		Assert.IsTrue(await store.DrainAsync());
		AssertContents(store, new() { [Key(99)] = Value(99) });
		Assert.AreEqual(0, store.GetStatistics().ReadersAwaitingCapture);
		Assert.AreEqual((0L, 0L, 0), budget.Usage);
	}

	[TestMethod]
	public void PendingPackedMissingAndFailedReadsReleaseHandoffAdmission()
	{
		BlockPartitionStore store = Store(handoff: true);
		store.Upsert(Key(1), Value(1), deferMerge: true);
		Assert.IsTrue(store.TryGetValue(Key(1), out _));
		Assert.IsFalse(store.TryGetValue(Key(2), out _));
		Assert.AreEqual(0, store.GetStatistics().ReadersAwaitingCapture);
		Assert.IsTrue(store.Drain());
		Assert.IsTrue(store.TryGetValue(Key(1), out _));
		Assert.AreEqual(0, store.GetStatistics().ReadersAwaitingCapture);
		store.AfterReadAdmission = () => throw new IOException("failed before reader capture");
		Assert.ThrowsExactly<IOException>(() => store.TryGetValue(Key(1), out _));
		Assert.AreEqual(0, store.GetStatistics().ReadersAwaitingCapture);
		Assert.IsTrue(store.Drain());
	}

	private static Lock StoreGate(BlockPartitionStore store)
		=> (Lock)typeof(BlockPartitionStore).GetField("_gate", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(store)!;

	[TestMethod]
	[DataRow("pending")]
	[DataRow("packed")]
	[DataRow("missing")]
	[DataRow("failed")]
	public async Task ContendedAdmissionReleasesCohortOnEveryReturnPathAsync(string path)
	{
		BlockPartitionStore store = Store(handoff: true, contentionOnly: true);
		store.Upsert(Key(1), Value(1), deferMerge: true);
		if (path == "packed")
		{
			Assert.IsTrue(await store.DrainAsync());
		}
		using ManualResetEventSlim admitted = new();
		store.AfterReadAdmission = () =>
		{
			Assert.IsFalse(StoreGate(store).IsHeldByCurrentThread);
			admitted.Set();
			if (path == "failed")
			{
				throw new IOException("failed after contended admission");
			}
		};
		Task<bool> read = StartAdmittedRead(store, true, admitted, () => store.TryGetValue(Key(path == "missing" ? 2 : 1), out _));
		if (path == "failed")
		{
			await Assert.ThrowsExactlyAsync<IOException>(() => read.WaitAsync(TimeSpan.FromSeconds(10)));
		}
		else
		{
			Assert.AreEqual(path != "missing", await read.WaitAsync(TimeSpan.FromSeconds(10)));
		}
		store.AfterReadAdmission = null;
		Assert.AreEqual(0, store.GetStatistics().ReadersAwaitingCapture);
		Assert.IsTrue(await Task.Run(() => store.Drain()).WaitAsync(TimeSpan.FromSeconds(10)));
	}

	[TestMethod]
	public void ContendedAdmissionRequiresReaderHandoff()
	{
		Assert.ThrowsExactly<ArgumentException>(() => Store(contentionOnly: true));
	}

	[TestMethod]
	public async Task UncontendedAdmissionOwnsLockAndReleasesItOnEveryReturnPathAsync()
	{
		BlockPartitionStore store = Store(handoff: true, contentionOnly: true);
		store.AfterReadAdmission = () =>
		{
			Assert.IsTrue(StoreGate(store).IsHeldByCurrentThread);
			Assert.AreEqual(0, store.GetStatistics().ReadersAwaitingCapture);
		};
		store.Upsert(Key(1), Value(1), deferMerge: true);
		Assert.IsTrue(await Task.Run(() => store.TryGetValue(Key(1), out _)).WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.IsFalse(await Task.Run(() => store.TryGetValue(Key(2), out _)).WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.IsTrue(await store.DrainAsync());
		Assert.IsTrue(await Task.Run(() => store.TryGetValue(Key(1), out _)).WaitAsync(TimeSpan.FromSeconds(10)));
		store.AfterReadAdmission = () => throw new IOException("fail while owning the store lock");
		await Assert.ThrowsExactlyAsync<IOException>(() => Task.Run(() => store.TryGetValue(Key(1), out _)));
		store.AfterReadAdmission = null;
		Assert.IsTrue(await Task.Run(() => store.Drain()).WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.AreEqual(0, store.GetStatistics().ReadersAwaitingCapture);
	}

	[TestMethod]
	public async Task ReaderDelayedBeforeContendedAdmissionObservesNewGenerationAsync()
	{
		BlockPartitionStore store = Store(handoff: true, contentionOnly: true);
		store.Upsert(Key(1), Value(1), deferMerge: true);
		using ManualResetEventSlim contended = new(), resume = new();
		store.BeforeContendedReadAdmission = () =>
		{
			contended.Set();
			Assert.IsTrue(resume.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<DataStorePartitionValue> reader;
		try
		{
			lock (StoreGate(store))
			{
				reader = Task.Run(() =>
				{
					Assert.IsTrue(store.TryGetValue(Key(1), out DataStorePartitionValue value));
					return value;
				});
				Assert.IsTrue(contended.Wait(TimeSpan.FromSeconds(10)));
			}
			// This reader has not registered or joined the store lock queue yet.
			Assert.IsTrue(await store.DrainAsync());
			Assert.AreEqual(0L, store.GetStatistics().ReaderHandoffs);
			store.Clear();
			store.Upsert(Key(1), Value(99), deferMerge: true);
			Assert.IsTrue(await store.DrainAsync());
		}
		finally
		{
			resume.Set();
		}
		CollectionAssert.AreEqual(Value(99).GetFirstRow(), (await reader.WaitAsync(TimeSpan.FromSeconds(10))).GetFirstRow());
		Assert.AreEqual(0, store.GetStatistics().ReadersAwaitingCapture);
	}

	// Force a real failed TryEnter before waiting for admission; never hold this lock across await.
	private static Task<T> StartAdmittedRead<T>(BlockPartitionStore store, bool contentionOnly, ManualResetEventSlim admitted, Func<T> read)
	{
		if (!contentionOnly)
		{
			return Task.Run(read);
		}
		lock (StoreGate(store))
		{
			Task<T> reader = Task.Run(read);
			Assert.IsTrue(admitted.Wait(TimeSpan.FromSeconds(10)));
			return reader;
		}
	}

	private static BlockPartitionStore PublicationStore(bool compact, BlockMaintenanceBudget budget,
		out Dictionary<DataStorePartitionKey, DataStorePartitionValue> expected, bool handoff = false, bool contentionOnly = false)
	{
		BlockPartitionStore store = Store(cadence: 1000, budget: budget, publish: 2, handoff: handoff, contentionOnly: contentionOnly);
		expected = new();
		for (int i = 0; i < 8; i++)
		{
			expected.Add(Key(i), Value(i));
			store.Upsert(Key(i), Value(i), deferMerge: true);
		}
		if (compact)
		{
			Assert.IsTrue(store.Drain());
			store.Remove(Key(0), deferMerge: true);
			expected.Remove(Key(0));
		}
		return store;
	}

	private static void SetPublicationSeam(BlockPartitionStore store, bool compact, Action? action)
	{
		if (compact)
		{
			store.BetweenCompactionPublishBatches = action;
		}
		else
		{
			store.BetweenFlushPublishBatches = action;
		}
	}

	[TestMethod]
	[DataRow(false, false, false)]
	[DataRow(false, false, true)]
	[DataRow(false, true, false)]
	[DataRow(false, true, true)]
	[DataRow(true, false, false)]
	[DataRow(true, false, true)]
	[DataRow(true, true, false)]
	[DataRow(true, true, true)]
	public async Task PublicationBatchesPreserveMutationsAndTemporarilyEmptyDestinationAsync(bool compact, bool emptyDestination, bool handoff)
	{
		BlockMaintenanceBudget budget = new();
		BlockPartitionStore store = PublicationStore(compact, budget, out Dictionary<DataStorePartitionKey, DataStorePartitionValue> expected, handoff);
		using ManualResetEventSlim published = new(), resume = new();
		SetPublicationSeam(store, compact, () =>
		{
			published.Set();
			Assert.IsTrue(resume.Wait(TimeSpan.FromSeconds(10)));
		});
		Task<bool> maintenance = Task.Run(() => store.Drain());
		int first = compact ? 1 : 0;
		try
		{
			Assert.IsTrue(published.Wait(TimeSpan.FromSeconds(10)));
			AssertContents(store, expected); // Both published and not-yet-published rows are readable.
			Assert.AreEqual(compact ? 2 : 1, store.GetStatistics().Blocks);
			Assert.AreEqual(compact ? 0 : 6, store.GetStatistics().PendingEntries);
			if (emptyDestination)
			{
				store.Remove(Key(first), deferMerge: true);
				expected.Remove(Key(first));
				store.Upsert(Key(first + 1), Value(50), deferMerge: true);
				expected[Key(first + 1)] = Value(50);
				// The destination now has no live rows. Later batches must still be able to use it.
				Assert.AreEqual(compact ? 2 : 1, store.GetStatistics().Blocks);
			}
			else
			{
				DataStorePartitionValue publishedLatest = new(Value(first).GetFirstRow(), false, new DateTime(8000, DateTimeKind.Utc));
				store.Upsert(Key(first), publishedLatest, deferMerge: true);
				expected[Key(first)] = publishedLatest;
			}
			DataStorePartitionValue latest = new(Value(first + 2).GetFirstRow(), false, new DateTime(9000, DateTimeKind.Utc));
			store.Upsert(Key(first + 2), latest, deferMerge: true);
			expected[Key(first + 2)] = latest;
			store.Remove(Key(first + 3), deferMerge: true);
			store.Upsert(Key(first + 3), Value(first + 3), deferMerge: true);
			AssertContents(store, expected);
		}
		finally
		{
			resume.Set();
		}
		Assert.IsTrue(await maintenance);
		AssertContents(store, expected);
		Assert.AreEqual((0L, 0L, 0), budget.Usage);
		SetPublicationSeam(store, compact, null);
		Assert.IsTrue(await store.DrainAsync());
		AssertContents(store, expected);
		Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
	}

	[TestMethod]
	[DataRow(false, false, false, false)]
	[DataRow(false, false, false, true)]
	[DataRow(false, true, false, false)]
	[DataRow(false, true, false, true)]
	[DataRow(false, false, true, false)]
	[DataRow(false, false, true, true)]
	[DataRow(false, true, true, false)]
	[DataRow(false, true, true, true)]
	[DataRow(true, false, false, false)]
	[DataRow(true, false, false, true)]
	[DataRow(true, true, false, false)]
	[DataRow(true, true, false, true)]
	[DataRow(true, false, true, false)]
	[DataRow(true, false, true, true)]
	[DataRow(true, true, true, false)]
	[DataRow(true, true, true, true)]
	public void InterruptedPublicationKeepsPublishedRowsAndRetryableRemainder(bool compact, bool cancel, bool emptyDestination, bool handoff)
	{
		BlockMaintenanceBudget budget = new();
		BlockPartitionStore store = PublicationStore(compact, budget, out Dictionary<DataStorePartitionKey, DataStorePartitionValue> expected, handoff);
		using CancellationTokenSource cancellation = new();
		SetPublicationSeam(store, compact, () =>
		{
			if (emptyDestination)
			{
				int first = compact ? 1 : 0;
				for (int i = first; i < first + 2; i++)
				{
					store.Remove(Key(i), deferMerge: true);
					expected.Remove(Key(i));
				}
			}
			if (cancel)
			{
				cancellation.Cancel();
			}
			else
			{
				throw new IOException("interrupted publication");
			}
		});
		if (cancel)
		{
			Assert.ThrowsExactly<OperationCanceledException>(() => store.Drain(cancellation.Token));
		}
		else
		{
			Assert.ThrowsExactly<IOException>(() => store.Drain());
		}
		AssertContents(store, expected);
		Assert.AreEqual((0L, 0L, 0), budget.Usage);
		Assert.AreEqual((compact ? 2 : 1) - (emptyDestination ? 1 : 0), store.GetStatistics().Blocks);
		Assert.AreEqual(compact ? 700L : 800L, compact ? store.GetStatistics().CompactionCopiedBytes : store.GetStatistics().FlushCopiedBytes);
		SetPublicationSeam(store, compact, null);
		Assert.IsTrue(store.Drain());
		AssertContents(store, expected);
		Assert.AreEqual(0, store.GetStatistics().PendingEntries);
		Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
		Assert.AreEqual((0L, 0L, 0), budget.Usage);
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task ClearBetweenPublicationBatchesPreservesCapturedReaderAndNewGenerationAsync(bool compact, bool handoff)
	{
		BlockMaintenanceBudget budget = new();
		BlockPartitionStore store = PublicationStore(compact, budget, out _, handoff);
		using ManualResetEventSlim published = new(), resumeMaintenance = new(), captured = new(), resumeReader = new();
		SetPublicationSeam(store, compact, () =>
		{
			published.Set();
			Assert.IsTrue(resumeMaintenance.Wait(TimeSpan.FromSeconds(10)));
		});
		Task<bool> maintenance = Task.Run(() => store.Drain());
		Task<DataStorePartitionValue>? reader = null;
		int first = compact ? 1 : 0;
		try
		{
			Assert.IsTrue(published.Wait(TimeSpan.FromSeconds(10)));
			store.AfterReadCapture = () =>
			{
				captured.Set();
				Assert.IsTrue(resumeReader.Wait(TimeSpan.FromSeconds(10)));
			};
			reader = Task.Run(() =>
			{
				Assert.IsTrue(store.TryGetValue(Key(first), out DataStorePartitionValue value));
				return value;
			});
			Assert.IsTrue(captured.Wait(TimeSpan.FromSeconds(10)));
			store.Clear();
			store.Upsert(Key(99), Value(99), deferMerge: true);
			Assert.IsTrue(budget.Usage.RetiredBytes >= 700);
			resumeMaintenance.Set();
			Assert.IsTrue(await maintenance);
			Assert.AreEqual(0L, budget.Usage.ScratchBytes);
			Assert.AreEqual(0, budget.Usage.Operations);
			Assert.IsTrue(budget.Usage.RetiredBytes >= 700, "The reader still owns the retired destination after builder cleanup.");
		}
		finally
		{
			resumeMaintenance.Set();
			resumeReader.Set();
		}
		Assert.IsNotNull(reader);
		CollectionAssert.AreEqual(Value(first).GetFirstRow(), (await reader).GetFirstRow());
		Assert.AreEqual((0L, 0L, 0), budget.Usage);
		AssertContents(store, new() { [Key(99)] = Value(99) });
		Assert.AreEqual(0, store.GetStatistics().Blocks);
		store.AfterReadCapture = null;
		SetPublicationSeam(store, compact, null);
		Assert.IsTrue(await store.DrainAsync());
		AssertContents(store, new() { [Key(99)] = Value(99) });
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public void PublicationCapIncludesTombstonesAndDoesNotChangeBlockLayout(bool handoff)
	{
		BlockPartitionStore store = Store(publish: 2, handoff: handoff);
		for (int i = 0; i < 7; i++)
		{
			store.Upsert(Key(i), Value(i), deferMerge: true);
		}
		for (int i = 0; i < 7; i += 2)
		{
			store.Remove(Key(i), deferMerge: true);
		}
		int batches = 0;
		store.BetweenFlushPublishBatches = () =>
		{
			batches++;
			Assert.AreEqual(7 - batches * 2, store.GetStatistics().PendingEntries);
		};
		Assert.IsTrue(store.Drain());
		Assert.AreEqual(3, batches);
		Assert.AreEqual(1, store.GetStatistics().Blocks);
		Assert.AreEqual(1L, store.GetStatistics().FlushCount);
		Assert.AreEqual(300L, store.GetStatistics().FlushCopiedBytes);
		AssertContents(store, new() { [Key(1)] = Value(1), [Key(3)] = Value(3), [Key(5)] = Value(5) });
	}

	[TestMethod]
	public void EnumerationDoesNotPinBlocksAndRemainsDuplicateFreeAcrossMaintenance()
	{
		BlockMaintenanceBudget budget = new();
		BlockPartitionStore store = Store(budget: budget);
		for (int i = 0; i < 1000; i++)
		{
			store.Upsert(Key(i), Value(i));
		}
		Assert.IsTrue(store.Drain());
		using IEnumerator<(DataStorePartitionKey, DataStorePartitionValue)> enumerator = store.Enumerate().GetEnumerator();
		Assert.IsTrue(enumerator.MoveNext());
		HashSet<DataStorePartitionKey> seen = new() { enumerator.Current.Item1 };
		for (int i = 0; i < 1000; i++)
		{
			store.Upsert(Key(i), Value(i + 1000));
		}
		Assert.IsTrue(store.Drain());
		Assert.AreEqual(0L, budget.Usage.RetiredBytes);
		while (enumerator.MoveNext())
		{
			Assert.IsTrue(seen.Add(enumerator.Current.Item1));
		}
		Assert.AreEqual(1000, seen.Count);
	}

	private static async IAsyncEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> HistoryAsync(bool fail = false)
	{
		byte[] reusable = new byte[100];
		for (int i = 0; i < 100; i++)
		{
			await Task.Yield();
			reusable.AsSpan().Fill((byte)i);
			yield return (Key(i % 13), new DataStorePartitionValue(reusable, true, new DateTime(1000 + i, DateTimeKind.Utc)));
		}
		yield return (Key(0), new DataStorePartitionValue(Array.Empty<byte>(), true));
		if (fail)
		{
			throw new IOException("injected replay failure");
		}
	}

	[TestMethod]
	public async Task BulkLoadOwnsInputBuffersAndPublishesOnlyAfterSuccessfulReplayAsync()
	{
		BlockPartitionStore store = Store();
		await Assert.ThrowsExactlyAsync<IOException>(() => store.BulkLoadAsync<ReplayTestRecord>(HistoryAsync(fail: true)));
		Assert.IsTrue(store.IsEmpty);
		Assert.AreEqual(0L, store.GetStatistics().LogicalPayloadBytes);
		Assert.AreEqual(1200L, await store.BulkLoadAsync<ReplayTestRecord>(HistoryAsync()));
		Assert.AreEqual(12, store.Count);
		Assert.IsFalse(store.TryGetValue(Key(0), out _));
		for (int i = 1; i < 13; i++)
		{
			int last = Enumerable.Range(0, 100).Last(n => n % 13 == i);
			Assert.IsTrue(store.TryGetValue(Key(i), out DataStorePartitionValue value));
			CollectionAssert.AreEqual(Enumerable.Repeat((byte)last, 100).ToArray(), value.GetFirstRow());
			Assert.AreEqual(1000L + last, value.LastLogWriteTimeUtc.Ticks);
		}
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => store.BulkLoadAsync<ReplayTestRecord>(HistoryAsync()));
	}

	[TestMethod]
	public async Task ClearDuringBulkBuildCannotResurrectPreviousGenerationAsync()
	{
		BlockPartitionStore store = Store();
		store.BeforeBulkPublish = () =>
		{
			store.Clear();
			store.Upsert(Key(1000), Value(1000), deferMerge: true);
		};
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => store.BulkLoadAsync<ReplayTestRecord>(HistoryAsync()));
		AssertContents(store, new() { [Key(1000)] = Value(1000) });
	}
	[TestMethod]
	[DataRow("clear")]
	[DataRow("write")]
	[DataRow("cancel")]
	[DataRow("admission")]
	public async Task DiskBuildPublicationAndAdmissionFailuresReleasePrivateBlocksAsync(string failure)
	{
		string root = Directory.CreateTempSubdirectory("jupiter-block-disk-").FullName;
		BlockMaintenanceBudget budget = new();
		BlockPartitionStore store = Store(budget: budget);
		using CancellationTokenSource cancellation = new();
		try
		{
			store.BeforeBulkPublish = () =>
			{
				if (failure == "clear")
				{
					store.Clear();
				}
				if (failure == "write")
				{
					store.Upsert(Key(1000), Value(1000), deferMerge: true);
				}
				if (failure == "cancel")
				{
					cancellation.Cancel();
				}
			};
			using (BlockMaintenanceBudget.Lease? held = failure == "admission" ? budget.TryReserve(1) : null)
			{
				Func<Task> build = () => store.BulkLoadFromDiskAsync<ReplayTestRecord>(HistoryAsync(), new(), root, NullLogger.Instance, token: cancellation.Token);
				if (failure == "admission")
				{
					Task waiting = build();
					using CancellationTokenSource deadline = new(TimeSpan.FromSeconds(5));
					while (budget.WaitingOperations == 0)
					{
						await Task.Delay(1, deadline.Token);
					}
					await cancellation.CancelAsync();
					await Assert.ThrowsAsync<OperationCanceledException>(() => waiting);
				}
				else if (failure == "cancel")
				{
					await Assert.ThrowsExactlyAsync<OperationCanceledException>(build);
				}
				else
				{
					await Assert.ThrowsExactlyAsync<InvalidOperationException>(build);
				}
			}
			AssertContents(store, failure == "write" ? new() { [Key(1000)] = Value(1000) } : new());
			Assert.AreEqual((0L, 0L, 0), budget.Usage);
			Assert.AreEqual(0, Directory.GetFiles(PartitionReplaySpool.GetDirectory(root)).Length);
			store.Clear();
			store.BeforeBulkPublish = null;
			Assert.AreEqual(1200L, await store.BulkLoadFromDiskAsync<ReplayTestRecord>(HistoryAsync(), new(), root, NullLogger.Instance, token: default));
			Assert.AreEqual((0L, 0L, 0), budget.Usage);
		}
		finally
		{
			store.Clear();
			Directory.Delete(root, true);
		}
	}

	[TestMethod]
	public async Task DiskCapacityChecksSurvivorsAndRetainsLimitAfterPublicationAsync()
	{
		string root = Directory.CreateTempSubdirectory("jupiter-block-capacity-").FullName;
		BlockMaintenanceBudget budget = new();
		BlockPartitionStore store = new(Settings(), new() { MaxPartitionRecords = 1 }, budget);
		async IAsyncEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Replay(bool delete)
		{
			yield return (Key(0), Value(0));
			yield return (Key(1), Value(1));
			if (delete)
			{
				yield return (Key(0), new(Array.Empty<byte>(), true));
			}
			await Task.CompletedTask;
		}
		try
		{
			await Assert.ThrowsExactlyAsync<PartitionCapacityException>(() => store.BulkLoadFromDiskAsync<ReplayTestRecord>(Replay(false), new(), root, NullLogger.Instance, token: default));
			Assert.IsTrue(store.IsEmpty);
			Assert.AreEqual(100L, await store.BulkLoadFromDiskAsync<ReplayTestRecord>(Replay(true), new(), root, NullLogger.Instance, token: default));
			Assert.ThrowsExactly<PartitionCapacityException>(() => store.Upsert(Key(2), Value(2)));
			store.Upsert(Key(1), Value(3));
			AssertContents(store, new() { [Key(1)] = Value(3) });
			Assert.AreEqual((0L, 0L, 0), budget.Usage);
			Assert.AreEqual(0, Directory.GetFiles(PartitionReplaySpool.GetDirectory(root)).Length);
		}
		finally
		{
			store.Clear();
			Directory.Delete(root, true);
		}
	}
}
