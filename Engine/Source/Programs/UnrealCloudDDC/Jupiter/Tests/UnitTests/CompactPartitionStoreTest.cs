// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit
{
	/// <summary>
	/// Verifies the compact (columnar, pointer-free) partition store across both fixed-stride records (Blob, Cid)
	/// and variable-length records (Ref). The headline test is a differential fuzz against the legacy
	/// <see cref="DictionaryRecordStore"/>: a long randomized sequence of upserts, deletes and reads - with
	/// variable-length (and occasionally empty) payloads - is replayed against both stores and every observable
	/// result must match. This is the primary safety net since the compact store went straight to the columnar
	/// layout.
	/// </summary>
	[TestClass]
	public class CompactPartitionStoreTest
	{
		[TestMethod]
		public void CompactStoreRoundTripsFixedStrideBlobRecords()
		{
			// a tiny merge threshold forces the snapshot to be rebuilt many times during the inserts
			CompactPartitionStore store = new CompactPartitionStore(minMergeThreshold: 8);

			List<DataStorePartitionKey> keys = new List<DataStorePartitionKey>();
			Dictionary<int, DataStoreBlobRecord> expected = new Dictionary<int, DataStoreBlobRecord>();

			for (int i = 0; i < 100; i++)
			{
				DataStorePartitionKey key = MakeKey(i);
				byte[] hashBytes = new byte[20];
				new Random(1000 + i).NextBytes(hashBytes);
				DataStoreBlobRecord record = new DataStoreBlobRecord(new IoHash(hashBytes), (ulong)(i * 7 + 1), (ulong)(i * 3 + 2));

				store.Upsert(key, new DataStorePartitionValue(DataStoreBlobRecord.Serialize(record), isFinalized: (i % 2) == 0));
				keys.Add(key);
				expected[i] = record;
			}

			Assert.AreEqual(100, store.Count);

			for (int i = 0; i < 100; i++)
			{
				bool found = store.TryGetValue(keys[i], out DataStorePartitionValue value);
				Assert.IsTrue(found, $"record {i} was not found");
				Assert.AreEqual((i % 2) == 0, value.IsFinalized, $"finalized flag wrong for record {i}");

				value.AsObject(out DataStoreBlobRecord record);
				Assert.AreEqual(expected[i].ContentId, record.ContentId, $"content id wrong for record {i}");
				Assert.AreEqual(expected[i].UncompressedSize, record.UncompressedSize, $"uncompressed size wrong for record {i}");
				Assert.AreEqual(expected[i].CompressedSize, record.CompressedSize, $"compressed size wrong for record {i}");
			}
		}

		[TestMethod]
		public void CompactStoreRoundTripsVariableLengthRefRecords()
		{
			// Ref records carry a variable-length inline payload, so this exercises the ragged (offset-indexed)
			// payload buffer - the whole point of supporting the Ref table in the compact store.
			CompactPartitionStore store = new CompactPartitionStore(minMergeThreshold: 8);

			List<DataStorePartitionKey> keys = new List<DataStorePartitionKey>();
			Dictionary<int, DataStoreRefRecord> expected = new Dictionary<int, DataStoreRefRecord>();

			for (int i = 0; i < 100; i++)
			{
				DataStorePartitionKey key = MakeKey(i);
				byte[] inline = new byte[i * 3]; // 0..297 bytes -> records of differing serialized length
				new Random(5000 + i).NextBytes(inline);
				// build the blob hash from raw bytes rather than BlobId.FromBlob so the test does not depend on
				// the native blake3 hashing library (which is what the record stores and round-trips anyway)
				byte[] blobHashBytes = new byte[20];
				new Random(6000 + i).NextBytes(blobHashBytes);
				DataStoreRefRecord record = new DataStoreRefRecord(new BlobId(blobHashBytes), inline);

				store.Upsert(key, new DataStorePartitionValue(DataStoreRefRecord.Serialize(record), isFinalized: (i % 3) == 0));
				keys.Add(key);
				expected[i] = record;
			}

			Assert.AreEqual(100, store.Count);

			for (int i = 0; i < 100; i++)
			{
				bool found = store.TryGetValue(keys[i], out DataStorePartitionValue value);
				Assert.IsTrue(found, $"ref {i} was not found");
				Assert.AreEqual((i % 3) == 0, value.IsFinalized, $"finalized flag wrong for ref {i}");

				value.AsObject(out DataStoreRefRecord record);
				Assert.AreEqual(expected[i].BlobHash, record.BlobHash, $"blob hash wrong for ref {i}");
				CollectionAssert.AreEqual(expected[i].Blob, record.Blob, $"inline payload wrong for ref {i}");
			}
		}

		[TestMethod]
		public void CompactStoreRoundTripsPayloadsLargerThanAChunk()
		{
			// 16 byte chunks against payloads of 200..1500 bytes: a single record spans ~100 chunks, and each merge
			// re-packs surviving payloads into a new buffer whose boundaries do not line up with the old one's.
			CompactPartitionStore store = new CompactPartitionStore(minMergeThreshold: 4, payloadChunkShift: 4);

			Dictionary<int, byte[]> expected = new Dictionary<int, byte[]>();
			for (int i = 0; i < 40; i++)
			{
				byte[] payload = MakeLargePayload(i);
				store.Upsert(MakeKey(i), new DataStorePartitionValue(payload, isFinalized: (i % 2) == 0));
				expected[i] = payload;
			}

			// overwrite and delete slices, forcing merges that shift every surviving payload to a new offset
			for (int i = 0; i < 40; i += 3)
			{
				byte[] payload = MakeLargePayload(i + 500);
				store.Upsert(MakeKey(i), new DataStorePartitionValue(payload, isFinalized: false));
				expected[i] = payload;
			}
			for (int i = 1; i < 40; i += 7)
			{
				store.Remove(MakeKey(i));
				expected.Remove(i);
			}

			Assert.AreEqual(expected.Count, store.Count, "counts diverged");
			foreach (KeyValuePair<int, byte[]> pair in expected)
			{
				Assert.IsTrue(store.TryGetValue(MakeKey(pair.Key), out DataStorePartitionValue value), $"record {pair.Key} missing");
				CollectionAssert.AreEqual(pair.Value, value.GetFirstRow(), $"payload {pair.Key} did not survive chunk stitching");
			}
		}

		[TestMethod]
		public void CompactStoreMatchesDictionaryStoreUnderRandomOps()
		{
			RunDifferentialFuzz(payloadChunkShift: 24);
		}

		[TestMethod]
		public void CompactStoreMatchesDictionaryStoreUnderRandomOpsWithChunkedPayloads()
		{
			// A 64 byte payload chunk against payloads of 0..199 bytes: nearly every record straddles at least one
			// chunk boundary and many span several, so this replays the whole differential fuzz over the chunked
			// payload buffer's stitching paths. At the production 16 MB chunk size no test would ever reach them.
			RunDifferentialFuzz(payloadChunkShift: 6);
		}

		private static void RunDifferentialFuzz(int payloadChunkShift)
		{
			const int Operations = 5000;
			const int KeySpace = 200; // small key space => frequent overwrites, deletes and re-inserts

			CompactPartitionStore compact = new CompactPartitionStore(minMergeThreshold: 16, payloadChunkShift: payloadChunkShift);
			DictionaryRecordStore reference = new DictionaryRecordStore();

			DataStorePartitionKey[] keys = new DataStorePartitionKey[KeySpace];
			for (int i = 0; i < KeySpace; i++)
			{
				keys[i] = MakeKey(i);
			}

			Random rng = new Random(982451653);
			long compactBytes = 0;
			long referenceBytes = 0;

			for (int op = 0; op < Operations; op++)
			{
				DataStorePartitionKey key = keys[rng.Next(KeySpace)];

				if (rng.Next(4) == 0)
				{
					long c = compact.Remove(key);
					long r = reference.Remove(key);
					Assert.AreEqual(r, c, $"remove byte delta diverged at op {op}");
					compactBytes += c;
					referenceBytes += r;
				}
				else
				{
					// build the value once and hand the SAME instance to both stores so creation time matches.
					// payloads are variable length (and sometimes empty) to exercise the ragged payload buffer.
					DataStorePartitionValue value = new DataStorePartitionValue(MakePayload(op), isFinalized: (op & 1) == 0);
					long c = compact.Upsert(key, value);
					long r = reference.Upsert(key, value);
					Assert.AreEqual(r, c, $"upsert byte delta diverged at op {op}");
					compactBytes += c;
					referenceBytes += r;
				}

				// probe a (possibly different) key and assert full parity
				DataStorePartitionKey probe = keys[rng.Next(KeySpace)];
				bool cf = compact.TryGetValue(probe, out DataStorePartitionValue cv);
				bool rf = reference.TryGetValue(probe, out DataStorePartitionValue rv);
				Assert.AreEqual(rf, cf, $"presence diverged at op {op}");
				if (rf && cf)
				{
					CollectionAssert.AreEqual(rv.GetFirstRow(), cv.GetFirstRow(), $"payload diverged at op {op}");
					Assert.AreEqual(rv.IsFinalized, cv.IsFinalized, $"finalized diverged at op {op}");
					Assert.AreEqual(rv.CreationTime.Ticks, cv.CreationTime.Ticks, $"creation time diverged at op {op}");
				}
			}

			Assert.AreEqual(referenceBytes, compactBytes, "tracked byte totals diverged");
			Assert.AreEqual(reference.Count, compact.Count, "counts diverged");
			Assert.AreEqual(reference.IsEmpty, compact.IsEmpty, "emptiness diverged");

			// the full enumeration must yield exactly the same set of (key -> payload/finalized/ticks)
			Dictionary<string, Tuple<byte[], bool, long>> referenceSet = Materialize(reference);
			Dictionary<string, Tuple<byte[], bool, long>> compactSet = Materialize(compact);
			Assert.AreEqual(referenceSet.Count, compactSet.Count, "enumerate produced a different number of records");
			foreach (KeyValuePair<string, Tuple<byte[], bool, long>> pair in referenceSet)
			{
				Assert.IsTrue(compactSet.TryGetValue(pair.Key, out Tuple<byte[], bool, long>? cv), $"compact enumerate missing key {pair.Key}");
				CollectionAssert.AreEqual(pair.Value.Item1, cv!.Item1, "enumerate payload mismatch");
				Assert.AreEqual(pair.Value.Item2, cv.Item2, "enumerate finalized mismatch");
				Assert.AreEqual(pair.Value.Item3, cv.Item3, "enumerate creation time mismatch");
			}
		}

		[TestMethod]
		public void CompactStoreStaysCorrectAcrossManyMerges()
		{
			// threshold of 4 forces a merge roughly every few writes, exercising the snapshot rebuild + binary search
			CompactPartitionStore store = new CompactPartitionStore(minMergeThreshold: 4);

			for (int i = 0; i < 50; i++)
			{
				store.Upsert(MakeKey(i), new DataStorePartitionValue(MakePayload(i), isFinalized: true));
			}
			Assert.AreEqual(50, store.Count);

			for (int i = 0; i < 50; i += 2)
			{
				store.Remove(MakeKey(i));
			}
			Assert.AreEqual(25, store.Count);

			for (int i = 0; i < 50; i++)
			{
				bool found = store.TryGetValue(MakeKey(i), out DataStorePartitionValue value);
				if ((i % 2) == 0)
				{
					Assert.IsFalse(found, $"deleted key {i} is still present");
				}
				else
				{
					Assert.IsTrue(found, $"key {i} went missing");
					CollectionAssert.AreEqual(MakePayload(i), value.GetFirstRow());
				}
			}

			// re-insert the deleted keys with new payloads and a different finalized flag
			for (int i = 0; i < 50; i += 2)
			{
				store.Upsert(MakeKey(i), new DataStorePartitionValue(MakePayload(i + 1000), isFinalized: false));
			}
			Assert.AreEqual(50, store.Count);

			Assert.IsTrue(store.TryGetValue(MakeKey(0), out DataStorePartitionValue v0));
			CollectionAssert.AreEqual(MakePayload(1000), v0.GetFirstRow());
			Assert.IsFalse(v0.IsFinalized);
		}

		[TestMethod]
		public async Task CompactStoreHandlesConcurrentReadersAndWritersAsync()
		{
			CompactPartitionStore store = new CompactPartitionStore(minMergeThreshold: 8);
			const int Writers = 4;
			const int PerWriter = 500;
			const int Total = Writers * PerWriter;

			List<Task> writers = new List<Task>();
			for (int w = 0; w < Writers; w++)
			{
				int writerIndex = w;
				writers.Add(Task.Run(() =>
				{
					for (int i = 0; i < PerWriter; i++)
					{
						int globalIndex = (writerIndex * PerWriter) + i;
						store.Upsert(MakeKey(globalIndex), new DataStorePartitionValue(MakePayload(globalIndex), isFinalized: true));
					}
				}));
			}

			// readers churn concurrently with the writers; they must never throw, deadlock or observe corruption
			using CancellationTokenSource cts = new CancellationTokenSource();
			List<Task> readers = new List<Task>();
			for (int r = 0; r < 4; r++)
			{
				int readerSeed = r;
				readers.Add(Task.Run(() =>
				{
					Random rng = new Random(readerSeed);
					while (!cts.IsCancellationRequested)
					{
						store.TryGetValue(MakeKey(rng.Next(Total)), out _);
						int seen = store.Enumerate().Count();
						if (seen < 0 || seen > Total)
						{
							throw new InvalidOperationException($"compact store enumerate returned an impossible count {seen}");
						}
					}
				}));
			}

			await Task.WhenAll(writers);
			await cts.CancelAsync();
			await Task.WhenAll(readers);

			Assert.AreEqual(Total, store.Count);
			for (int globalIndex = 0; globalIndex < Total; globalIndex++)
			{
				bool found = store.TryGetValue(MakeKey(globalIndex), out DataStorePartitionValue value);
				Assert.IsTrue(found, $"key {globalIndex} missing after concurrent writes");
				CollectionAssert.AreEqual(MakePayload(globalIndex), value.GetFirstRow(), $"payload wrong for key {globalIndex}");
			}
		}

		[TestMethod]
		public async Task CompactStoreStaysConsistentUnderContendedConcurrentWritesAsync()
		{
			// Many threads hammer a small, shared key space with a low merge floor, so merges run constantly and
			// concurrently with overlapping upserts and deletes. Every value carries a self-describing payload
			// At quiescence, Count must also agree with Enumerate.
			CompactPartitionStore store = new CompactPartitionStore(minMergeThreshold: 8);
			const int Threads = 8;
			const int KeyCount = 24;
			const int IterationsPerThread = 3000;

			DataStorePartitionKey[] keys = new DataStorePartitionKey[KeyCount];
			for (int i = 0; i < KeyCount; i++)
			{
				keys[i] = MakeKey(i);
			}

			using CancellationTokenSource cts = new CancellationTokenSource();

			List<Task> workers = new List<Task>();
			for (int t = 0; t < Threads; t++)
			{
				int threadId = t;
				workers.Add(Task.Run(() =>
				{
					Random rng = new Random(threadId + 1);
					for (int it = 0; it < IterationsPerThread; it++)
					{
						DataStorePartitionKey key = keys[rng.Next(KeyCount)];
						if (rng.Next(5) == 0)
						{
							store.Remove(key);
						}
						else
						{
							store.Upsert(key, new DataStorePartitionValue(EncodePayload(threadId, it), isFinalized: true));
						}
					}
				}));
			}

			// readers run concurrently; any value they observe must be a well-formed payload (no torn/mixed buffers)
			List<Task> readers = new List<Task>();
			for (int r = 0; r < 4; r++)
			{
				readers.Add(Task.Run(() =>
				{
					while (!cts.IsCancellationRequested)
					{
						foreach (DataStorePartitionKey key in keys)
						{
							if (store.TryGetValue(key, out DataStorePartitionValue value))
							{
								AssertWellFormedPayload(value.GetFirstRow(), Threads, IterationsPerThread);
							}
						}
					}
				}));
			}

			await Task.WhenAll(workers);
			await cts.CancelAsync();
			await Task.WhenAll(readers);

			// at quiescence every surviving value must still be well formed and Count must match Enumerate
			int enumerated = 0;
			foreach ((DataStorePartitionKey _, DataStorePartitionValue value) in store.Enumerate())
			{
				AssertWellFormedPayload(value.GetFirstRow(), Threads, IterationsPerThread);
				enumerated++;
			}
			Assert.AreEqual(enumerated, store.Count, "Count disagreed with Enumerate at quiescence");
		}

		[TestMethod]
		public void CompactStoreClearResetsState()
		{
			CompactPartitionStore store = new CompactPartitionStore(minMergeThreshold: 4);
			for (int i = 0; i < 20; i++)
			{
				store.Upsert(MakeKey(i), new DataStorePartitionValue(MakePayload(i), isFinalized: true));
			}
			Assert.IsFalse(store.IsEmpty);

			store.Clear();

			Assert.IsTrue(store.IsEmpty);
			Assert.AreEqual(0, store.Count);
			Assert.IsFalse(store.TryGetValue(MakeKey(0), out _));
		}

		[TestMethod]
		public void CompactStoreHandlesKeysSharingASortPrefix()
		{
			// The merge sorts the delta on the leading 8 key bytes with a primitive, delegate-free sort, and only
			// falls back to a full key comparison for entries that share that prefix. Hash-derived keys effectively
			// never collide there, so this drives the tie-break path deliberately: inside a group every key shares
			// its first 16 bytes and differs only in the last 4.
			const int Groups = 4;
			const int PerGroup = 60;

			CompactPartitionStore compact = new CompactPartitionStore(minMergeThreshold: 8);
			DictionaryRecordStore reference = new DictionaryRecordStore();

			List<DataStorePartitionKey> keys = new List<DataStorePartitionKey>();
			for (int group = 0; group < Groups; group++)
			{
				for (int i = 0; i < PerGroup; i++)
				{
					keys.Add(MakePrefixSharingKey(group, i));
				}
			}

			// insert in a shuffled order so sorted order never matches insertion order
			Random rng = new Random(4242);
			List<DataStorePartitionKey> shuffled = keys.OrderBy(_ => rng.Next()).ToList();
			for (int i = 0; i < shuffled.Count; i++)
			{
				DataStorePartitionValue value = new DataStorePartitionValue(MakePayload(i), isFinalized: (i % 2) == 0);
				compact.Upsert(shuffled[i], value);
				reference.Upsert(shuffled[i], value);
			}

			// delete a slice of each group so tombstones also have to resolve against prefix-colliding neighbours
			for (int i = 0; i < keys.Count; i += 3)
			{
				compact.Remove(keys[i]);
				reference.Remove(keys[i]);
			}

			Assert.AreEqual(reference.Count, compact.Count, "counts diverged");

			// a mis-sorted snapshot still enumerates correctly - it is the binary search that breaks - so probe every key
			foreach (DataStorePartitionKey key in keys)
			{
				bool rf = reference.TryGetValue(key, out DataStorePartitionValue rv);
				bool cf = compact.TryGetValue(key, out DataStorePartitionValue cv);
				Assert.AreEqual(rf, cf, $"presence diverged for {Convert.ToHexString(key.Bytes)}");
				if (rf && cf)
				{
					CollectionAssert.AreEqual(rv.GetFirstRow(), cv.GetFirstRow(), "payload diverged");
					Assert.AreEqual(rv.IsFinalized, cv.IsFinalized, "finalized diverged");
					Assert.AreEqual(rv.CreationTime.Ticks, cv.CreationTime.Ticks, "creation time diverged");
				}
			}

			Assert.AreEqual(Materialize(reference).Count, Materialize(compact).Count, "enumerate produced a different number of records");
		}

		private static Dictionary<string, Tuple<byte[], bool, long>> Materialize(IPartitionRecordStore store)
		{
			Dictionary<string, Tuple<byte[], bool, long>> set = new Dictionary<string, Tuple<byte[], bool, long>>();
			foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in store.Enumerate())
			{
				set[Convert.ToHexString(key.Bytes)] = Tuple.Create(value.GetFirstRow(), value.IsFinalized, value.CreationTime.Ticks);
			}
			return set;
		}

		// A self-describing, variable-length payload encoding (threadId, iteration) plus a derived body, so any
		// corruption (torn slice, wrong length, mixed buffer) is detectable from the bytes alone.
		private static byte[] EncodePayload(int threadId, int iteration)
		{
			int length = 8 + (iteration % 33); // 8..40 bytes, variable to exercise the ragged payload buffer
			byte[] payload = new byte[length];
			BinaryPrimitives.WriteInt32LittleEndian(payload, threadId);
			BinaryPrimitives.WriteInt32LittleEndian(payload.AsSpan(4), iteration);
			for (int i = 8; i < length; i++)
			{
				payload[i] = (byte)(((threadId * 31) + iteration + i) & 0xFF);
			}
			return payload;
		}

		private static void AssertWellFormedPayload(byte[] payload, int threads, int iterations)
		{
			Assert.IsTrue(payload.Length >= 8, "payload truncated below its header");
			int threadId = BinaryPrimitives.ReadInt32LittleEndian(payload);
			int iteration = BinaryPrimitives.ReadInt32LittleEndian(payload.AsSpan(4));
			Assert.IsTrue(threadId >= 0 && threadId < threads, $"corrupt threadId {threadId}");
			Assert.IsTrue(iteration >= 0 && iteration < iterations, $"corrupt iteration {iteration}");
			Assert.AreEqual(8 + (iteration % 33), payload.Length, "payload length inconsistent with its encoded iteration");
			for (int i = 8; i < payload.Length; i++)
			{
				Assert.AreEqual((byte)(((threadId * 31) + iteration + i) & 0xFF), payload[i], $"payload body corrupt at {i}");
			}
		}

		private static DataStorePartitionKey MakeKey(int index)
		{
			byte[] bytes = new byte[20];
			new Random((index * 2) + 1).NextBytes(bytes);
			// embed the index in the trailing bytes so keys are guaranteed unique regardless of RNG collisions,
			// while the leading (sort-significant) bytes stay random so insertion order differs from sorted order
			bytes[16] = (byte)(index >> 24);
			bytes[17] = (byte)(index >> 16);
			bytes[18] = (byte)(index >> 8);
			bytes[19] = (byte)index;
			return new DataStorePartitionKey(bytes);
		}

		private static byte[] MakeLargePayload(int index)
		{
			// deterministic and far larger than the tiny chunk sizes the straddling tests use
			Random rng = new Random((index * 7) + 3);
			byte[] payload = new byte[rng.Next(200, 1500)];
			rng.NextBytes(payload);
			return payload;
		}

		private static DataStorePartitionKey MakePrefixSharingKey(int group, int index)
		{
			byte[] bytes = new byte[20];
			// identical leading 16 bytes within a group, so every member collides on the 64-bit sort prefix
			for (int i = 0; i < 16; i++)
			{
				bytes[i] = (byte)(0xA0 + group);
			}
			bytes[16] = (byte)(index >> 24);
			bytes[17] = (byte)(index >> 16);
			bytes[18] = (byte)(index >> 8);
			bytes[19] = (byte)index;
			return new DataStorePartitionKey(bytes);
		}

		private static byte[] MakePayload(int index)
		{
			// deterministic, variable length (0..199) so re-deriving the payload for a key reproduces it exactly
			Random rng = new Random((index * 2) + 2);
			byte[] payload = new byte[rng.Next(0, 200)];
			rng.NextBytes(payload);
			return payload;
		}
	}
}
