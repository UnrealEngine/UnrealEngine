// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

/// <summary>Exercises packed hydration with adversarial hashes and compares the published state with a dictionary.</summary>
[TestClass]
public class FlatReplayTests
{
	[TestMethod]
	[DataRow(0u, false)]
	[DataRow(0u, true)]
	[DataRow(uint.MaxValue, false)]
	[DataRow(uint.MaxValue, true)]
	[DataRow(0x80000000u, false)]
	[DataRow(0x80000000u, true)]
	public async Task IdenticalHashesWrapGrowAndFindPastTombstonesAsync(uint hash, bool direct)
	{
		List<(DataStorePartitionKey, DataStorePartitionValue)> log = new();
		for (int i = 0; i < 1200; i++)
		{
			log.Add((Key(i, hash), Value(i)));
		}
		for (int i = 0; i < 600; i += 2)
		{
			log.Add((Key(i, hash), Deleted()));
		}
		// These existing keys lie beyond deleted slots in the shared probe sequence.
		for (int i = 600; i < 1200; i++)
		{
			log.Add((Key(i, hash), Value(4000 + i)));
		}
		for (int i = 0; i < 600; i += 2)
		{
			log.Add((Key(i, hash), Value(8000 + i)));
		}
		for (int i = 1200; i < 2400; i++)
		{
			log.Add((Key(i, hash), Value(i)));
		}
		log.Add((Key(9999, hash), Deleted()));
		Assert.IsTrue(log.All(x => unchecked((uint)x.Item1.GetHashCode()) == hash));
		await CheckAsync(log, direct);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task SustainedDeleteChurnAndReinsertionAsync(bool direct)
	{
		List<(DataStorePartitionKey, DataStorePartitionValue)> log = new();
		log.Add((Key(0, 0x12345678), Value(0)));
		for (int round = 0; round < 500; round++)
		{
			for (int i = 1; i <= 20; i++)
			{
				int id = round * 20 + i;
				log.Add((Key(id, unchecked((uint)id * 2654435761u)), Value(id)));
			}
			for (int i = 1; i <= 20; i++)
			{
				int id = round * 20 + i;
				log.Add((Key(id, unchecked((uint)id * 2654435761u)), Deleted()));
			}
		}
		await CheckAsync(log, direct);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task RandomizedGrowthAndMixedReplayMatchesDictionaryAsync(bool direct)
	{
		Random random = new(58310606);
		DataStorePartitionKey[] keys = Enumerable.Range(0, 6000).Select(i => Key(i, (uint)random.NextInt64(1L << 32))).ToArray();
		List<(DataStorePartitionKey, DataStorePartitionValue)> log = new();
		for (int i = 0; i < 40000; i++)
		{
			log.Add((keys[random.Next(keys.Length)], i % 5 == 0 ? Deleted() : Value(i)));
		}
		await CheckAsync(log, direct);
	}

	[TestMethod]
	public void DeleteChurnReclaimsTombstonesWithoutGrowingWithHistory()
	{
		using ReplayProbe builder = new ReplayProbe();
		builder.Add(Key(0, 0), Value(0));
		for (int round = 0; round < 200; round++)
		{
			for (int i = 1; i <= 20; i++)
			{
				int id = round * 20 + i;
				builder.Add(Key(id, unchecked((uint)id * 2654435761u)), Value(id));
			}
			for (int i = 1; i <= 20; i++)
			{
				int id = round * 20 + i;
				builder.Add(Key(id, unchecked((uint)id * 2654435761u)), Deleted());
			}
			Assert.IsTrue(builder.Capacity <= 32, "Capacity must follow live keys, not the number of deleted keys.");
		}
	}

	[TestMethod]
	public void UpdatesAndTombstoneReuseAtGrowthLimitKeepCapacity()
	{
		using ReplayProbe builder = new ReplayProbe();
		for (int i = 0; i < 14; i++)
		{
			builder.Add(Key(i, 0), Value(i));
		}
		Assert.AreEqual(16, builder.Capacity);
		for (int i = 0; i < 14; i++)
		{
			builder.Add(Key(i, 0), Value(i + 100));
		}
		Assert.AreEqual(16, builder.Capacity, "Updating existing keys must not grow the table.");
		builder.Add(Key(0, 0), Deleted());
		builder.Add(Key(14, 0), Value(14));
		Assert.AreEqual(16, builder.Capacity, "Reusing a tombstone must not grow the table.");
		builder.Add(Key(15, 0), Value(15));
		Assert.AreEqual(32, builder.Capacity, "A new live key past the occupancy limit must grow the table.");
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task SameCapacityRehashPreservesSurvivorsAsync(bool direct)
	{
		List<(DataStorePartitionKey, DataStorePartitionValue)> log = new();
		for (int i = 0; i < 28; i++)
		{
			log.Add((Key(i, 0), Value(i)));
		}
		for (int i = 0; i < 14; i++)
		{
			log.Add((Key(i, 0), Deleted()));
		}
		// This key starts in the second group, which has empty slots but no tombstones. With 28 occupied
		// controls and only 14 live keys, insertion must rehash at capacity 32 before consuming an empty slot.
		log.Add((Key(28, 16), Value(28)));
		using (ReplayProbe builder = new ReplayProbe())
		{
			foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in log)
			{
				builder.Add(key, value);
			}
			Assert.AreEqual(32, builder.Capacity);
			Assert.AreEqual(15, builder.Occupied, "Same-capacity rehash must discard the deleted controls.");
		}
		await CheckAsync(log, direct);
	}

	[TestMethod]
	public void CapacityOverflowIsCheckedWithoutAllocating()
	{
		Type table = typeof(PartitionReplayBuffer).GetNestedType("FlatReplayTable", BindingFlags.NonPublic)!;
		MethodInfo next = table.GetMethod("NextCapacity", BindingFlags.Static | BindingFlags.NonPublic)!;
		Assert.AreEqual(16, next.Invoke(null, new object[] { 0 }));
		Assert.AreEqual(1 << 30, next.Invoke(null, new object[] { 1 << 29 }));
		TargetInvocationException error = Assert.ThrowsExactly<TargetInvocationException>(() => next.Invoke(null, new object[] { 1 << 30 }));
		Assert.IsInstanceOfType<InvalidOperationException>(error.InnerException);
	}

	// Inspect temporary capacity without exposing the replay table outside the store.
	private sealed class ReplayProbe : IDisposable
	{
		private readonly IDisposable _builder = (IDisposable)Activator.CreateInstance(
			typeof(PartitionReplayBuffer), new object[] { 4 })!;
		private object Table => _builder.GetType().GetField("_resolved", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(_builder)!;
		public int Capacity => (int)Table.GetType().GetProperty("Capacity")!.GetValue(Table)!;
		public int Occupied => (int)Table.GetType().GetField("_used", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(Table)!;
		public void Add(DataStorePartitionKey key, DataStorePartitionValue value)
			=> _builder.GetType().GetMethod("Add")!.MakeGenericMethod(typeof(ReplayTestRecord)).Invoke(_builder, new object[] { key, value });
		public void Dispose() => _builder.Dispose();
	}

	private static async Task CheckAsync(List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> log, bool direct)
	{
		Dictionary<DataStorePartitionKey, DataStorePartitionValue> reference = new();
		foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in log)
		{
			if (value.IsDeleted())
			{
				reference.Remove(key);
			}
			else
			{
				reference[key] = value;
			}
		}
		CompactPartitionStore store = new(Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == new DataStoreSettings()), 4);
		int replays = 0;
		long bytes;
		if (direct)
		{
			bytes = await store.BulkLoadPayloadsAsync<ReplayTestRecord>(append =>
			{
				replays++;
				foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in log)
				{
					append(key, value.GetFirstRow(), value.LastLogWriteTimeUtc.Ticks, value.IsFinalized);
				}
				return Task.CompletedTask;
			});
		}
		else
		{
			async IAsyncEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Entries()
			{
				replays++;
				foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in log)
				{
					yield return (key, value);
				}
				await Task.CompletedTask;
			}
			bytes = await store.BulkLoadAsync<ReplayTestRecord>(Entries());
		}
		Assert.AreEqual(1, replays);
		Assert.AreEqual(reference.Count, store.Count);
		Assert.AreEqual(reference.Values.Sum(x => (long)x.GetFirstRow().Length), bytes);
		Assert.AreEqual(reference.Count == 0 ? 0L : 1L, store.MergeCount);
		DataStorePartitionKey? previous = null;
		int enumerated = 0;
		foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in store.Enumerate())
		{
			Assert.IsTrue(previous == null || previous.Value.CompareTo(key) < 0);
			Assert.IsTrue(reference.TryGetValue(key, out DataStorePartitionValue expected));
			AssertValue(expected, value);
			Assert.IsTrue(store.TryGetValue(key, out DataStorePartitionValue lookedUp));
			AssertValue(expected, lookedUp);
			previous = key;
			enumerated++;
		}
		Assert.AreEqual(reference.Count, enumerated);
	}

	private static void AssertValue(DataStorePartitionValue expected, DataStorePartitionValue actual)
	{
		CollectionAssert.AreEqual(expected.GetFirstRow(), actual.GetFirstRow());
		Assert.AreEqual(expected.LastLogWriteTimeUtc, actual.LastLogWriteTimeUtc);
		Assert.AreEqual(expected.IsFinalized, actual.IsFinalized);
	}

	private static DataStorePartitionKey Key(int id, uint hash)
	{
		Span<byte> bytes = stackalloc byte[20];
		ulong prefix = unchecked((ulong)id * 11400714819323198485ul);
		ulong suffix = unchecked((ulong)id * 2654435761u);
		BinaryPrimitives.WriteUInt64BigEndian(bytes, prefix);
		BinaryPrimitives.WriteUInt64BigEndian(bytes[8..], suffix);
		BinaryPrimitives.WriteUInt32BigEndian(bytes[16..], (uint)(prefix ^ (prefix >> 32) ^ suffix ^ (suffix >> 32)) ^ hash);
		return new DataStorePartitionKey(bytes);
	}

	private static DataStorePartitionValue Value(int version)
	{
		byte[] payload = new byte[1 + version % 193];
		for (int i = 0; i < payload.Length; i++)
		{
			payload[i] = (byte)(version + i);
		}
		return new(payload, version % 3 == 0, new DateTime(638900000000000000 - version, DateTimeKind.Utc));
	}

	private static DataStorePartitionValue Deleted() => new(Array.Empty<byte>(), false);
}
