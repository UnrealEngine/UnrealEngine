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
public class PartitionBuildArrayTests
{
	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(16)]
	[DataRow(17)]
	[DataRow(1023)]
	[DataRow(1024)]
	[DataRow(1025)]
	[DataRow(16384)]
	[DataRow(65539)]
	public void SortMatchesArrayAcrossPageBoundaries(int count)
	{
		Random random = new(20261009);
		for (int shape = 0; shape < 5; shape++)
		{
			int[] expected = Enumerable.Range(0, count).Select(i => shape switch
			{
				0 => i,
				1 => -i,
				2 => random.Next(),
				3 => i % 7,
				_ => Math.Min(i, count - i)
			}).ToArray();
			PartitionBuildArray<int> values = new(count);
			for (int i = 0; i < count; i++)
			{
				values[i] = expected[i];
			}
			Array.Sort(expected);
			values.Sort(static (left, right) => left.CompareTo(right));
			CollectionAssert.AreEqual(expected, values.ToArray());
		}
	}

	[TestMethod]
	public void WideRecordsRetainMetadataThroughKeyAndFileOrdering()
	{
		const int count = 5003;
		PartitionBuildArray<KeyValuePair<DataStorePartitionKey, PartitionSpoolEntry>> entries = new(count);
		Random random = new(731);
		int[] order = Enumerable.Range(0, count).OrderBy(_ => random.Next()).ToArray();
		for (int i = 0; i < count; i++)
		{
			entries[i] = new(Key(order[i]), new(count - order[i], order[i] + 1, order[i] * 17, order[i] % 2 == 0));
		}
		entries.Sort(static (left, right) => left.Key.CompareTo(right.Key));
		for (int i = 0; i < count; i++)
		{
			Assert.AreEqual(Key(i), entries[i].Key);
			Assert.AreEqual(new PartitionSpoolEntry(count - i, i + 1, i * 17, i % 2 == 0), entries[i].Value);
		}
		PartitionBuildArray<int> readOrder = BlockPartitionStore.CreateSpoolReadOrder(entries, default);
		CollectionAssert.AreEqual(Enumerable.Range(0, count).Reverse().ToArray(), readOrder.ToArray());
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(1023)]
	[DataRow(1024)]
	[DataRow(1025)]
	[DataRow(4095)]
	[DataRow(4096)]
	[DataRow(4097)]
	[DataRow(16383)]
	[DataRow(16384)]
	[DataRow(16385)]
	[DataRow(65539)]
	public void SpoolReadOrderPreservesPositionsAndMetadataAcrossPages(int count)
	{
		Random random = new(20261016);
		for (int shape = 0; shape < 5; shape++)
		{
			PartitionBuildArray<KeyValuePair<DataStorePartitionKey, PartitionSpoolEntry>> entries = new(count);
			for (int i = 0; i < count; i++)
			{
				long offset = shape switch
				{
					0 => i,
					1 => long.MaxValue - i,
					2 => random.NextInt64(),
					3 => i % 7,
					_ => i % 2 == 0 ? 0 : long.MaxValue
				};
				entries[i] = new(Key(i), new(offset, i + 1, i * 17, i % 2 == 0));
			}
			KeyValuePair<DataStorePartitionKey, PartitionSpoolEntry>[] original = entries.ToArray();
			long[] expectedOffsets = original.Select(entry => entry.Value.Offset).Order().ToArray();
			PartitionBuildArray<int> readOrder = BlockPartitionStore.CreateSpoolReadOrder(entries, default);
			Assert.AreEqual(count, readOrder.Length);
			bool[] seen = new bool[count];
			for (int i = 0; i < count; i++)
			{
				int position = readOrder[i];
				Assert.IsTrue(position >= 0 && position < count);
				Assert.IsFalse(seen[position]);
				seen[position] = true;
				Assert.AreEqual(expectedOffsets[i], entries[position].Value.Offset);
				Assert.AreEqual(original[position], entries[position]);
			}
			CollectionAssert.AreEqual(original, entries.ToArray());
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(4097)]
	public void SpoolReadOrderHonorsCancellation(int count)
	{
		PartitionBuildArray<KeyValuePair<DataStorePartitionKey, PartitionSpoolEntry>> entries = new(count);
		using CancellationTokenSource cancellation = new();
		cancellation.Cancel();
		Assert.ThrowsExactly<OperationCanceledException>(() => BlockPartitionStore.CreateSpoolReadOrder(entries, cancellation.Token));
	}

	[TestMethod]
	public void HeapFallbackSortsAnInteriorRange()
	{
		Random random = new(991);
		int[] expected = Enumerable.Range(0, 35003).Select(_ => random.Next()).ToArray();
		PartitionBuildArray<int> values = new(expected.Length);
		for (int i = 0; i < expected.Length; i++)
		{
			values[i] = expected[i];
		}
		Array.Sort(expected, 101, 33001);
		Comparison<int> comparison = static (left, right) => left.CompareTo(right);
		typeof(PartitionBuildArray<int>).GetMethod("SortRange", BindingFlags.Instance | BindingFlags.NonPublic)!
			.Invoke(values, new object[] { 101, 33101, 0, comparison, CancellationToken.None });
		CollectionAssert.AreEqual(expected, values.ToArray());
	}

	[TestMethod]
	[DataRow(100)]
	[DataRow(100000)]
	public void ConstructionAndSortHonorBoundsAndCancellation(int count)
	{
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => new PartitionBuildArray<int>(-1));
		PartitionBuildArray<int> values = new(count);
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => values[-1]);
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => values[values.Length]);
		using CancellationTokenSource cancellation = new();
		int comparisons = 0;
		Assert.ThrowsExactly<OperationCanceledException>(() => values.Sort((left, right) =>
		{
			if (++comparisons == 100)
			{
				cancellation.Cancel();
			}
			return left.CompareTo(right);
		}, cancellation.Token));
		Assert.ThrowsExactly<OperationCanceledException>(() => new PartitionBuildArray<int>(0, cancellation.Token));
	}

	[TestMethod]
	public void SortingRetainsSmallPagesWithoutAllocatingScratchArrays()
	{
		PartitionBuildArray<long> values = new(100000);
		for (int i = 0; i < values.Length; i++)
		{
			values[i] = values.Length - i;
		}
		long[][] pages = (long[][])typeof(PartitionBuildArray<long>).GetField("_pages", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(values)!;
		long[][] original = pages.ToArray();
		Assert.IsTrue(pages.All(page => page.Length * sizeof(long) <= 65536));
		Comparison<long> comparison = static (left, right) => left.CompareTo(right);
		new PartitionBuildArray<long>(100).Sort(comparison);
		long start = GC.GetAllocatedBytesForCurrentThread();
		values.Sort(comparison);
		Assert.AreEqual(0L, GC.GetAllocatedBytesForCurrentThread() - start);
		for (int page = 0; page < pages.Length; page++)
		{
			Assert.AreSame(original[page], pages[page]);
		}
		CollectionAssert.AreEqual(Enumerable.Range(1, values.Length).Select(i => (long)i).ToArray(), values.ToArray());
	}

	[TestMethod]
	public void SortedBuilderWritesFinalLeavesAndTransfersOwnership()
	{
		const int count = 10003;
		BlockRecordIndex.SortedBuilder builder = new(count, count);
		for (int i = count - 1; i >= 0; i--)
		{
			builder.Set(i, new(Key(i), new(i * 13, 0)));
		}
		BlockRecordIndex index = builder.Build();
		Assert.AreEqual(count, index.Count);
		for (int i = 0; i < count; i++)
		{
			Assert.IsTrue(index.TryGetValue(Key(i), out Location value));
			Assert.AreEqual(i * 13L, value.BlockId);
		}
		Assert.ThrowsExactly<InvalidOperationException>(() => builder.Set(0, new(Key(0), new(-1, 0))));
		Assert.ThrowsExactly<InvalidOperationException>(() => builder.Build());
		Assert.ThrowsExactly<PartitionCapacityException>(() => index.Set(Key(count), new(1, 0)));
		Assert.AreEqual(0, new BlockRecordIndex.SortedBuilder(0, 0).Build().Count);
	}

	[TestMethod]
	public void SortedBuilderRejectsInvalidOrderCapacityAndCancellation()
	{
		Assert.ThrowsExactly<PartitionCapacityException>(() => new BlockRecordIndex.SortedBuilder(2, 1));
		BlockRecordIndex.SortedBuilder builder = new(257, 257);
		for (int i = 0; i < 257; i++)
		{
			builder.Set(i, new(Key(i), new(i, 0)));
		}
		builder.Set(256, new(Key(255), new(256, 0)));
		Assert.ThrowsExactly<ArgumentException>(() => builder.Build());
		builder.Set(256, new(Key(256), new(256, 0)));
		using CancellationTokenSource cancellation = new();
		cancellation.Cancel();
		Assert.ThrowsExactly<OperationCanceledException>(() => builder.Build(cancellation.Token));
		Assert.AreEqual(257, builder.Build().Count);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task DiskPackingPreservesPayloadsAcrossPagesAndBlockBoundariesAsync(bool block)
	{
		IOptionsMonitor<DataStoreSettings> settings = Mock.Of<IOptionsMonitor<DataStoreSettings>>(monitor => monitor.CurrentValue == new DataStoreSettings());
		IPartitionRecordStore store = block ? new BlockPartitionStore(settings, new() { TargetBlockBytes = 2048, MaxBlockRecords = 17, HandoffToReaders = false }, new()) : new CompactPartitionStore(settings, 10);
		string root = Directory.CreateTempSubdirectory("jupiter-paged-pack-").FullName;
		Dictionary<DataStorePartitionKey, DataStorePartitionValue> expected = new();
		List<(DataStorePartitionKey, DataStorePartitionValue)> log = new();
		Random random = new(901);
		foreach (int i in Enumerable.Range(0, 17003).OrderBy(_ => random.Next()))
		{
			byte[] payload = new byte[i % 100 + 1];
			random.NextBytes(payload);
			DataStorePartitionValue value = new(payload, i % 2 == 0, new DateTime(i + 1, DateTimeKind.Utc));
			log.Add((Key(i), value));
			expected[Key(i)] = value;
		}
		for (int i = 0; i < 2000; i++)
		{
			DataStorePartitionValue value = new(i % 2 == 0 ? Array.Empty<byte>() : new byte[3073], false, new DateTime(1, DateTimeKind.Utc));
			log.Add((Key(i), value));
			if (i % 2 == 0)
			{
				expected.Remove(Key(i));
			}
			else
			{
				expected[Key(i)] = value;
			}
		}
		try
		{
			await ((IPartitionDiskBuildStore)store).BulkLoadFromDiskAsync<ReplayTestRecord>(Replay(), new(), root, NullLogger.Instance, token: default);
			Assert.AreEqual(expected.Count, store.Count);
			foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in expected)
			{
				Assert.IsTrue(store.TryGetValue(key, out DataStorePartitionValue actual));
				CollectionAssert.AreEqual(value.GetFirstRow(), actual.GetFirstRow());
				Assert.AreEqual(value.IsFinalized, actual.IsFinalized);
				Assert.AreEqual(value.LastLogWriteTimeUtc, actual.LastLogWriteTimeUtc);
			}
			Assert.AreEqual(0, Directory.GetFiles(root, "*", SearchOption.AllDirectories).Length);
		}
		finally
		{
			store.Clear();
			Directory.Delete(root, true);
		}
		async IAsyncEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Replay()
		{
			await Task.Yield();
			foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in log)
			{
				yield return (key, value);
			}
		}
	}

	private static DataStorePartitionKey Key(int value)
	{
		Span<byte> bytes = stackalloc byte[20];
		bytes.Clear();
		BinaryPrimitives.WriteInt32BigEndian(bytes[16..], value);
		return new(bytes);
	}
}
