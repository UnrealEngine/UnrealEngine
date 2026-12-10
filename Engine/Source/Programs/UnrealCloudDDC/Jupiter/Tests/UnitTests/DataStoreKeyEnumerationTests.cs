// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DataStoreKeyEnumerationTests
{
	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task KeysMatchRecordsAcrossUpdatesDeletesAndMergesAsync(bool compact)
	{
		IPartitionRecordStore store = CreateStore(compact);
		AssertKeys(store, Array.Empty<DataStorePartitionKey>());
		await store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync(4, new byte[65]));
		AssertKeys(store, new[] { Key(0), Key(1), Key(2), Key(3) });

		store.Upsert(Key(0), new DataStorePartitionValue(new byte[17], false), deferMerge: true);
		store.Remove(Key(1), deferMerge: true);
		store.Remove(Key(99), deferMerge: true);
		store.Upsert(Key(4), new DataStorePartitionValue(new byte[33], true), deferMerge: true);
		store.Upsert(Key(5), new DataStorePartitionValue(new byte[1], true), deferMerge: true);
		store.Remove(Key(5), deferMerge: true);
		store.Remove(Key(2), deferMerge: true);
		store.Upsert(Key(2), new DataStorePartitionValue(new byte[2], true), deferMerge: true);
		DataStorePartitionKey[] expected = { Key(0), Key(2), Key(3), Key(4) };
		AssertKeys(store, expected);
		store.MergeIfDue();
		AssertKeys(store, expected);
		store.Clear();
		AssertKeys(store, Array.Empty<DataStorePartitionKey>());
	}

	[TestMethod]
	public async Task KeysDoNotAllocatePerSnapshotRecordAsync()
	{
		const int Count = 4096;
		IPartitionRecordStore store = CreateStore(compact: true);
		await store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync(Count, new byte[1024]));
		// Warm the iterator before measuring only the scan, without collecting its results into another array.
		CountKeys(store);
		long before = GC.GetAllocatedBytesForCurrentThread();
		int count = CountKeys(store);
		long allocated = GC.GetAllocatedBytesForCurrentThread() - before;
		Assert.AreEqual(Count, count);
		Assert.IsTrue(allocated < 4096, $"Key scan allocated {allocated} bytes; only iterator overhead is expected.");
	}

	private static int CountKeys(IPartitionRecordStore store)
	{
		int count = 0;
		foreach (DataStorePartitionKey key in store.EnumerateKeys())
		{
			count++;
		}
		return count;
	}

	private static void AssertKeys(IPartitionRecordStore store, DataStorePartitionKey[] expected)
	{
		DataStorePartitionKey[] actual = store.EnumerateKeys().ToArray();
		CollectionAssert.AreEquivalent(expected, actual);
		CollectionAssert.AreEqual(store.Enumerate().Select(pair => pair.Item1).ToArray(), actual);
	}

	private static IPartitionRecordStore CreateStore(bool compact)
	{
		DataStoreSettings settings = new DataStoreSettings
		{
			PartitionMergeMinEntries = 1,
			PartitionMergeMaxEntries = 1,
			PartitionMergeDeltaBytesBudget = 0,
		};
		return compact
			? new CompactPartitionStore(Mock.Of<IOptionsMonitor<DataStoreSettings>>(monitor => monitor.CurrentValue == settings), payloadChunkShift: 10)
			: new DictionaryRecordStore();
	}

	private static DataStorePartitionKey Key(int index)
	{
		Span<byte> bytes = stackalloc byte[DataStorePartitionKey.Length];
		bytes.Fill(0xa5);
		BinaryPrimitives.WriteInt32BigEndian(bytes[16..], index);
		return new DataStorePartitionKey(bytes);
	}

	private static async IAsyncEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> EntriesAsync(int count, byte[] payload)
	{
		await Task.CompletedTask;
		for (int index = 0; index < count; index++)
		{
			yield return (Key(index), new DataStorePartitionValue(payload, true));
		}
	}
}
