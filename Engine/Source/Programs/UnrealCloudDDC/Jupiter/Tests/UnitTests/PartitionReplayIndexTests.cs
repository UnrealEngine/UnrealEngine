// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit;

[TestClass]
public class PartitionReplayIndexTests
{
	[TestMethod]
	[DataRow(0u)]
	[DataRow(0x80000000u)]
	[DataRow(uint.MaxValue)]
	public void CollisionsSurviveGrowthDeletionAndReinsertion(uint hash)
	{
		PartitionReplayIndex index = new();
		Dictionary<DataStorePartitionKey, PartitionSpoolEntry> expected = new();
		for (int i = 0; i < 2400; i++)
		{
			DataStorePartitionKey key = Key(i, hash);
			Assert.AreEqual(hash, unchecked((uint)key.GetHashCode()));
			Assert.AreEqual(default, index.Set(key, Value(i)));
			expected[key] = Value(i);
		}
		// Remove chain heads, middle entries and tails, including pages from before growth.
		foreach (int i in Enumerable.Range(0, 2400).Where(i => i % 3 != 1).Reverse())
		{
			Assert.IsTrue(index.Remove(Key(i, hash), out PartitionSpoolEntry removed));
			Assert.AreEqual(expected[Key(i, hash)], removed);
			expected.Remove(Key(i, hash));
			Assert.IsFalse(index.Remove(Key(i, hash), out _));
		}
		for (int i = 0; i < 4800; i++)
		{
			expected.TryGetValue(Key(i, hash), out PartitionSpoolEntry previous);
			Assert.AreEqual(previous, index.Set(Key(i, hash), Value(9000 - i)));
			expected[Key(i, hash)] = Value(9000 - i);
		}
		Check(index, expected);
	}

	[TestMethod]
	public void RandomReplayMatchesDictionaryAcrossBucketPages()
	{
		PartitionReplayIndex index = new();
		Dictionary<DataStorePartitionKey, PartitionSpoolEntry> expected = new();
		Random random = new(20261009);
		for (int i = 0; i < 400000; i++)
		{
			DataStorePartitionKey key = Key(random.Next(100000));
			if (random.Next(4) == 0)
			{
				Assert.AreEqual(expected.Remove(key, out PartitionSpoolEntry old), index.Remove(key, out PartitionSpoolEntry removed));
				Assert.AreEqual(old, removed);
			}
			else
			{
				expected.TryGetValue(key, out PartitionSpoolEntry previous);
				Assert.AreEqual(previous, index.Set(key, Value(i)));
				expected[key] = Value(i);
			}
			Assert.AreEqual(expected.Count, index.Count);
		}
		Check(index, expected);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(46)]
	[DataRow(82)]
	public void GrowthUsesSmallPagesAndDoesNotCopyEntryArrays(int headerLength)
	{
		PartitionReplayIndex warm = new(headerLength);
		warm.Set(Key(0), Value(0));
		PartitionReplayIndex index = new(headerLength);
		index.Set(Key(0), Value(0));
		object firstPage = Pages(index, "_entries")[0]!;
		long start = GC.GetAllocatedBytesForCurrentThread();
		for (int i = 1; i < 100000; i++)
		{
			index.Set(Key(i), Value(i));
		}
		long allocated = GC.GetAllocatedBytesForCurrentThread() - start;
		long headerBytes = 98L * 1024 * headerLength;
		Console.WriteLine($"Header length {headerLength}: {allocated} bytes allocated for 100000 keys; {headerBytes} header bytes.");
		Assert.IsTrue(allocated < 8 * 1024 * 1024 + headerBytes, $"Replay index allocated {allocated} bytes.");
		Assert.AreSame(firstPage, Pages(index, "_entries")[0]);
		foreach (string field in new[] { "_entries", "_buckets", "_headers" })
		{
			foreach (Array page in Pages(index, field))
			{
				int size = (int)typeof(PartitionReplayIndexTests).GetMethod(nameof(ElementSize), BindingFlags.Static | BindingFlags.NonPublic)!
					.MakeGenericMethod(page.GetType().GetElementType()!).Invoke(null, null)!;
				Assert.IsTrue((long)page.Length * size + 24 < 85000, "Resolver pages must stay off the large-object heap.");
			}
		}
		Assert.AreEqual(100000, index.TakeEntries(default).Length);
		Assert.AreEqual(0, Pages(index, "_entries").Count);
		Assert.AreEqual(0, Pages(index, "_buckets").Count);
		Assert.AreEqual(0, index.Count);
		index.Set(Key(1), Value(2));
		Assert.AreEqual(Value(2), index.TakeEntries(default).Single().Value);
	}

	[TestMethod]
	public void DeleteChurnReusesSlotsWithoutAllocating()
	{
		PartitionReplayIndex index = new();
		for (int i = 0; i < 4096; i++)
		{
			index.Set(Key(i), Value(i));
		}
		index.Remove(Key(0), out _);
		index.Set(Key(0), Value(0));
		int cycle = 0;
		Churn(index, ref cycle);
		// The runtime occasionally allocates on this thread (tiered JIT promotion, OSR), so a real
		// leak shows up on every attempt while that noise only hits some of them.
		List<long> attempts = new();
		for (int attempt = 0; attempt < 5 && (attempts.Count == 0 || attempts[^1] != 0); attempt++)
		{
			long start = GC.GetAllocatedBytesForCurrentThread();
			Churn(index, ref cycle);
			attempts.Add(GC.GetAllocatedBytesForCurrentThread() - start);
		}
		Assert.AreEqual(0L, attempts[^1], $"Delete churn allocated on every attempt: {string.Join(", ", attempts)} bytes.");
		Assert.AreEqual(4096, index.Count);
		CollectionAssert.AreEquivalent(Enumerable.Range(cycle * 4096, 4096).Select(i => Key(i)).ToArray(), index.TakeEntries(default).Select(pair => pair.Key).ToArray());

		static void Churn(PartitionReplayIndex index, ref int cycle)
		{
			for (int end = cycle + 20; cycle < end; cycle++)
			{
				for (int i = 0; i < 4096; i++)
				{
					index.Remove(Key(cycle * 4096 + i), out _);
				}
				for (int i = 0; i < 4096; i++)
				{
					index.Set(Key((cycle + 1) * 4096 + i), Value(i));
				}
			}
		}
	}

	[TestMethod]
	public void CancelledConsumptionPreservesEntries()
	{
		PartitionReplayIndex index = new();
		index.Set(Key(1), Value(1));
		using CancellationTokenSource cancellation = new();
		cancellation.Cancel();
		Assert.ThrowsExactly<OperationCanceledException>(() => index.TakeEntries(cancellation.Token));
		Assert.AreEqual(Value(1), index.TakeEntries(default).Single().Value);
		Assert.AreEqual(0, index.TakeEntries(default).Length);
	}

	[TestMethod]
	public async Task DiskReplayPacksOnlyFinalSurvivorsInKeyOrderAsync()
	{
		string root = Path.Combine(Path.GetTempPath(), "paged-replay-" + Guid.NewGuid().ToString("N"));
		List<(DataStorePartitionKey, DataStorePartitionValue)> log = new();
		Dictionary<DataStorePartitionKey, DataStorePartitionValue> expected = new();
		for (int i = 0; i < 4097; i++)
		{
			DataStorePartitionValue value = new(BitConverter.GetBytes(i + 1), i % 2 == 0) { LastLogWriteTimeUtc = new DateTime(10000 + i, DateTimeKind.Utc) };
			log.Add((Key(i), value));
			expected[Key(i)] = value;
		}
		for (int i = 0; i < 4097; i++)
		{
			DataStorePartitionValue value = new(i % 2 == 0 ? Array.Empty<byte>() : BitConverter.GetBytes(-i), false) { LastLogWriteTimeUtc = new DateTime(i + 1, DateTimeKind.Utc) };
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
			long bytes = await PartitionDiskBuild.BuildAsync<ReplayTestRecord>(Replay(), new DiskBackedRebuildSettings(), root, NullLogger.Instance,
				async (sorted, spool, token) =>
				{
					CollectionAssert.AreEqual(expected.Keys.Order().ToArray(), sorted.Select(pair => pair.Key).ToArray());
					foreach ((DataStorePartitionKey key, PartitionSpoolEntry entry) in sorted)
					{
						byte[] payload = new byte[entry.Length];
						await spool.ReadExactlyAsync(entry.Offset, payload, token);
						CollectionAssert.AreEqual(expected[key].GetFirstRow(), payload);
						Assert.AreEqual(expected[key].LastLogWriteTimeUtc.Ticks, entry.Ticks);
						Assert.AreEqual(expected[key].IsFinalized, entry.Finalized);
					}
					return sorted.Sum(pair => (long)pair.Value.Length);
				}, default, maxRecords: expected.Count);
			Assert.AreEqual(4L * expected.Count, bytes);
			Assert.AreEqual(0, Directory.GetFiles(root, "*", SearchOption.AllDirectories).Length);
		}
		finally
		{
			if (Directory.Exists(root))
			{
				Directory.Delete(root, true);
			}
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

	private static IList Pages(PartitionReplayIndex index, string field) => (IList)typeof(PartitionReplayIndex).GetField(field, BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(index)!;
	private static int ElementSize<T>() => Unsafe.SizeOf<T>();
	private static PartitionSpoolEntry Value(int i) => new(i, i % 100 + 1, -i, i % 2 == 0);
	private static DataStorePartitionKey Key(int i) => Key(i, unchecked((uint)i * 2654435761u));
	private static DataStorePartitionKey Key(int i, uint hash)
	{
		Span<byte> bytes = stackalloc byte[20];
		bytes.Clear();
		BinaryPrimitives.WriteInt32BigEndian(bytes, i);
		BinaryPrimitives.WriteUInt32BigEndian(bytes[16..], (uint)i ^ hash);
		return new(bytes);
	}
	private static void Check(PartitionReplayIndex index, Dictionary<DataStorePartitionKey, PartitionSpoolEntry> expected)
	{
		Assert.AreEqual(expected.Count, index.Count);
		CollectionAssert.AreEqual(expected.OrderBy(pair => pair.Key).ToArray(), index.TakeEntries(default).OrderBy(pair => pair.Key).ToArray());
	}
}
