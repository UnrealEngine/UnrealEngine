// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class BlockPackingTests
{
	[TestMethod]
	public void CompactRowsPreserveEveryBitAndUseExpectedArrayStrides()
	{
		Assert.AreEqual(24, Unsafe.SizeOf<DataStorePartitionKey>());
		Assert.AreEqual(40, Unsafe.SizeOf<BlockPartitionStore.Row>());
		Assert.IsFalse(RuntimeHelpers.IsReferenceOrContainsReferences<BlockPartitionStore.Row>());
		BlockPartitionStore.Row[] rows = new BlockPartitionStore.Row[2];
		Assert.AreEqual((nint)40, Unsafe.ByteOffset(ref rows[0], ref rows[1]));
		Random random = new(1729);
		for (int i = 0; i < 1000; i++)
		{
			byte[] bytes = new byte[20];
			random.NextBytes(bytes);
			DataStorePartitionKey key = new(bytes);
			BlockPartitionStore.Row row = new(key, DateTime.MaxValue.Ticks - i, int.MaxValue - i, i, (i & 1) == 0);
			CollectionAssert.AreEqual(bytes, row.Key.ToByteArray());
			Assert.AreEqual(DateTime.MaxValue.Ticks - i, row.Ticks);
			Assert.AreEqual(int.MaxValue - i, row.Offset);
			Assert.AreEqual(i, row.Length);
			Assert.AreEqual((i & 1) == 0, row.Finalized);
		}
	}

	[TestMethod]
	public void CompactMetadataKeepsAllWideFieldsAligned()
	{
		Assert.AreEqual((nint)0, Marshal.OffsetOf<BlockPartitionStore.Row>("<Ticks>k__BackingField"));
		Assert.AreEqual((nint)8, Marshal.OffsetOf<BlockPartitionStore.Row>("<Prefix>k__BackingField"));
		Assert.AreEqual((nint)16, Marshal.OffsetOf<BlockPartitionStore.Row>("<Middle>k__BackingField"));
		Assert.AreEqual((nint)24, Marshal.OffsetOf<BlockPartitionStore.Row>("<Suffix>k__BackingField"));
		Assert.AreEqual(16, Unsafe.SizeOf<BlockPartitionStore.Location>());
		Assert.AreEqual(32, Unsafe.SizeOf<BlockRecordIndex.Entry>());
		Assert.IsFalse(RuntimeHelpers.IsReferenceOrContainsReferences<BlockRecordIndex.Entry>());
		BlockRecordIndex.Entry widest = new(new(ulong.MaxValue, ulong.MaxValue, uint.MaxValue), new(long.MaxValue, int.MaxValue));
		Assert.AreEqual(new DataStorePartitionKey(ulong.MaxValue, ulong.MaxValue, uint.MaxValue), widest.Key);
		Assert.AreEqual(new BlockPartitionStore.Location(long.MaxValue, int.MaxValue), widest.Value);
		Assert.AreEqual((nint)0, Marshal.OffsetOf<BlockRecordIndex.Entry>("<Prefix>k__BackingField"));
		Assert.AreEqual((nint)8, Marshal.OffsetOf<BlockRecordIndex.Entry>("<Middle>k__BackingField"));
		Assert.AreEqual((nint)16, Marshal.OffsetOf<BlockRecordIndex.Entry>("<BlockId>k__BackingField"));
		Assert.AreEqual((nint)24, Marshal.OffsetOf<BlockRecordIndex.Entry>("<Suffix>k__BackingField"));
		Assert.AreEqual((nint)28, Marshal.OffsetOf<BlockRecordIndex.Entry>("<Row>k__BackingField"));
	}

	[TestMethod]
	public async Task CompactMetadataSizesSurviveLoadAndClearAsync()
	{
		IOptionsMonitor<DataStoreSettings> monitor = Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == new DataStoreSettings());
		BlockPartitionStore store = new(monitor, new(), new());
		try
		{
			const int Count = 10000;
			Task Replay(PartitionPayloadConsumer append)
			{
				for (int i = 0; i < Count; i++)
				{
					append(new(ulong.MaxValue, (ulong)i, uint.MaxValue), BitConverter.GetBytes(i), 1000 + i, (i & 1) == 0);
				}
				return Task.CompletedTask;
			}
			await store.BulkLoadPayloadsAsync<ReplayTestRecord>(Replay);
			BlockStoreStatistics statistics = store.GetStatistics();
			long slots = ((Count + 255L) / 256) * 256;
			Assert.AreEqual(slots * 32, statistics.IndexCapacityBytes);
			Assert.AreEqual(Count * 40L, statistics.BlockMetadataBytes);
			for (int i = 0; i < Count; i++)
			{
				Assert.IsTrue(store.TryGetValue(new(ulong.MaxValue, (ulong)i, uint.MaxValue), out DataStorePartitionValue actual));
				CollectionAssert.AreEqual(BitConverter.GetBytes(i), actual.GetFirstRow());
				Assert.AreEqual(1000L + i, actual.LastLogWriteTimeUtc.Ticks);
				Assert.AreEqual((i & 1) == 0, actual.IsFinalized);
			}
			for (int i = 0; i < 17; i++)
			{
				store.Upsert(new(ulong.MaxValue, (ulong)i, uint.MaxValue), new(new byte[33], true), deferMerge: true);
			}
			Assert.AreEqual(17, store.GetStatistics().PendingEntries);
			Assert.IsTrue(store.GetStatistics().PendingMetadataBytes > 0);
			store.Clear();
			Assert.AreEqual(256L * 32, store.GetStatistics().IndexCapacityBytes);
			Assert.AreEqual(0L, store.GetStatistics().BlockMetadataBytes);
			await store.BulkLoadPayloadsAsync<ReplayTestRecord>(Replay);
			Assert.AreEqual(statistics.BlockMetadataBytes, store.GetStatistics().BlockMetadataBytes);
		}
		finally
		{
			store.Clear();
		}
	}

	[TestMethod]
	public async Task ReplayThroughSerializedKeysPreservesPayloadsAndMetadataAsync()
	{
		IOptionsMonitor<DataStoreSettings> monitor = Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == new DataStoreSettings());
		BlockPartitionStore first = new(monitor, new(), new());
		BlockPartitionStore second = new(monitor, new(), new());
		try
		{
			for (int i = 0; i < 1000; i++)
			{
				first.Upsert(new(ulong.MaxValue, 1, (uint)i), new(BitConverter.GetBytes(i), (i & 1) == 0, new DateTime(1000 + i, DateTimeKind.Utc)), deferMerge: true);
			}
			Assert.IsTrue(await first.DrainAsync());
			// Replay crosses the explicit key serialization boundary used by durable records.
			await second.BulkLoadPayloadsAsync<ReplayTestRecord>(append =>
			{
				foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in first.Enumerate())
				{
					append(new(key.ToByteArray()), value.GetFirstRow(), value.LastLogWriteTimeUtc.Ticks, value.IsFinalized);
				}
				return Task.CompletedTask;
			});
			CollectionAssert.AreEqual(first.EnumerateKeys().ToArray(), second.EnumerateKeys().ToArray());
			foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in first.Enumerate())
			{
				Assert.IsTrue(second.TryGetValue(key, out DataStorePartitionValue actual));
				CollectionAssert.AreEqual(value.GetFirstRow(), actual.GetFirstRow());
				Assert.AreEqual(value.LastLogWriteTimeUtc, actual.LastLogWriteTimeUtc);
				Assert.AreEqual(value.IsFinalized, actual.IsFinalized);
			}
		}
		finally
		{
			first.Clear();
			second.Clear();
		}
	}
}
