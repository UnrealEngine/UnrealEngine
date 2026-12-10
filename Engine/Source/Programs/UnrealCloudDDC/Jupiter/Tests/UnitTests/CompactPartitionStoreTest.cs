// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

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
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 8));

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
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 8));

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
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 4), payloadChunkShift: 4);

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

			CompactPartitionStore compact = new CompactPartitionStore(StoreSettings(minEntries: 16), payloadChunkShift: payloadChunkShift);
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
					Assert.AreEqual(rv.LastLogWriteTimeUtc.Ticks, cv.LastLogWriteTimeUtc.Ticks, $"creation time diverged at op {op}");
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
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 4));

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
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 8));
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
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 8));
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
		[DoNotParallelize]
		public async Task TempCleanupPreservesActiveSpoolsAndDeletesAbandonedFilesAsync()
		{
			using SpoolDirectory directory = new();
			using PartitionReplaySpool active = new(directory.Settings, directory.Root, NullLogger.Instance);
			await active.AppendAsync(new byte[] { 1, 2, 3, 4 }, default);
			await active.FinishWritesAsync(default);
			string abandoned = Path.Combine(PartitionReplaySpool.GetDirectory(directory.Root), "replay-abandoned.spool");
			string payload = Path.Combine(directory.Root, "old-payload");
			await File.WriteAllBytesAsync(abandoned, new byte[4]);
			await File.WriteAllBytesAsync(payload, new byte[4]);
			GCSettings gc = new() { CleanTempFiles = true, TempCleanupMaximumAge = TimeSpan.Zero };
			BufferedPayloadOptions buffering = new() { FilesystemTempPayloadRoot = directory.Root };
			await using TempCleanupService cleaner = new(
				Mock.Of<IOptionsMonitor<GCSettings>>(o => o.CurrentValue == gc),
				Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(o => o.CurrentValue == buffering),
				NullLogger<TempCleanupService>.Instance);
			Assert.IsTrue(await cleaner.OnPollAsync(new object(), default));
			Assert.IsFalse(File.Exists(abandoned));
			Assert.IsFalse(File.Exists(payload));
			byte[] actual = new byte[4];
			await active.ReadExactlyAsync(0, actual, default);
			CollectionAssert.AreEqual(new byte[] { 1, 2, 3, 4 }, actual, "cleanup must not delete an active spool");
			Assert.AreEqual(1, Directory.GetFiles(PartitionReplaySpool.GetDirectory(directory.Root)).Length);
			active.Dispose();
			directory.AssertEmpty();
		}

		[TestMethod]
		public async Task TempCleanupContinuesPastInaccessibleSpoolAsync()
		{
			using SpoolDirectory directory = new();
			string spoolDirectory = PartitionReplaySpool.GetDirectory(directory.Root);
			Directory.CreateDirectory(spoolDirectory);
			string inaccessible = Path.Combine(spoolDirectory, "inaccessible.spool");
			string abandoned = Path.Combine(spoolDirectory, "abandoned.spool");
			await File.WriteAllBytesAsync(inaccessible, new byte[4]);
			await File.WriteAllBytesAsync(abandoned, new byte[4]);
			File.SetAttributes(inaccessible, FileAttributes.ReadOnly);
			try
			{
				bool accessDenied = false;
				try
				{
					using FileStream probe = new(inaccessible, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
				}
				catch (UnauthorizedAccessException)
				{
					accessDenied = true;
				}
				if (!accessDenied)
				{
					Assert.Inconclusive("This process can write read-only files; the permission-denied cleanup case cannot be exercised.");
				}
				GCSettings gc = new() { CleanTempFiles = true, TempCleanupMaximumAge = TimeSpan.Zero };
				BufferedPayloadOptions buffering = new() { FilesystemTempPayloadRoot = directory.Root };
				await using TempCleanupService cleaner = new(
					Mock.Of<IOptionsMonitor<GCSettings>>(o => o.CurrentValue == gc),
					Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(o => o.CurrentValue == buffering),
					NullLogger<TempCleanupService>.Instance);
				Assert.IsTrue(await cleaner.OnPollAsync(new object(), default));
				Assert.IsTrue(File.Exists(inaccessible));
				Assert.IsFalse(File.Exists(abandoned));
				await File.WriteAllBytesAsync(abandoned, new byte[4]);
				Assert.IsTrue(await cleaner.OnPollAsync(new object(), default), "later passes must also succeed");
				Assert.IsFalse(File.Exists(abandoned));
			}
			finally
			{
				File.SetAttributes(inaccessible, FileAttributes.Normal);
			}
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Performance", "CA1849", Justification = "Exercises both synchronous and asynchronous Stream operations.")]
		public async Task SpoolStreamSupportsSeekingAndMixedSyncAsyncOperationsAsync(bool readAsynchronously)
		{
			using SpoolDirectory directory = new();
			Stream? adapter = null;
			using PartitionReplaySpool spool = new(directory.Settings, directory.Root, NullLogger.Instance, stream => adapter = stream);
			Assert.IsNotNull(adapter);
			Assert.IsTrue(adapter.CanRead && adapter.CanWrite && adapter.CanSeek);
			await spool.AppendAsync(new byte[] { 1, 2 }, default);
			await spool.AppendAsync(new byte[] { 3, 4 }, default);
			Assert.AreEqual(4L, adapter.Position);
			Assert.AreEqual(4L, adapter.Length, "length must include buffered writes");
			Assert.AreEqual(1L, adapter.Seek(1, SeekOrigin.Begin));
			adapter.Write(new byte[] { 9 }, 0, 1);
			Assert.AreEqual(2L, adapter.Position);
			Assert.AreEqual(4L, adapter.Seek(0, SeekOrigin.End));
			await adapter.WriteAsync(new byte[] { 5 }, 0, 1);
			// Reads and end-relative seeks must observe buffered writes without an explicit flush.
			Assert.AreEqual(5L, adapter.Length);
			Assert.AreEqual(0L, adapter.Seek(-5, SeekOrigin.End));
			byte[] actual = new byte[5];
			int read = readAsynchronously ? await adapter.ReadAsync(actual.AsMemory(0, 2)) : adapter.Read(actual, 0, 2);
			Assert.AreEqual(2, read);
			await adapter.ReadExactlyAsync(actual.AsMemory(2));
			CollectionAssert.AreEqual(new byte[] { 1, 9, 3, 4, 5 }, actual);
			Assert.AreEqual(5L, adapter.Position);
			Assert.AreEqual(0, adapter.Read(actual, 0, 1));
			Assert.ThrowsExactly<IOException>(() => adapter.Seek(-6, SeekOrigin.Current));
			Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => adapter.Position = -1);
			adapter.SetLength(3);
			Assert.AreEqual(3L, adapter.Position);
			adapter.Position = 0;
			using MemoryStream copy = new();
			await adapter.CopyToAsync(copy);
			CollectionAssert.AreEqual(new byte[] { 1, 9, 3 }, copy.ToArray());
		}

		[TestMethod]
		public async Task SpoolBatchesSmallWritesAndFlushesTheFinalPartialBufferAsync()
		{
			using SpoolDirectory directory = new();
			using PartitionReplaySpool spool = new(directory.Settings, directory.Root, NullLogger.Instance);
			string path = Directory.GetFiles(PartitionReplaySpool.GetDirectory(directory.Root)).Single();
			const int RecordSize = 1023; // Cross the 1 MiB boundary within a record.
			const int RecordCount = 2051;
			byte[] payload = new byte[RecordSize];
			byte[] expected = new byte[RecordSize * RecordCount];
			Random random = new(73);
			for (int i = 0; i < RecordCount; i++)
			{
				random.NextBytes(payload);
				payload.CopyTo(expected, i * RecordSize);
				Assert.AreEqual((long)i * RecordSize, await spool.AppendAsync(payload, default));
				Assert.AreEqual(((long)(i + 1) * RecordSize / (1024 * 1024)) * (1024 * 1024), new FileInfo(path).Length);
			}
			Array.Clear(payload); // Appends must copy borrowed payloads before returning.
			Assert.AreEqual((long)expected.Length, spool.BytesWritten);
			await spool.FinishWritesAsync(default);
			Assert.AreEqual((long)expected.Length, new FileInfo(path).Length);
			// Read in reverse order, including the record split across the write-buffer boundary.
			for (int i = RecordCount - 1; i >= 0; i--)
			{
				await spool.ReadExactlyAsync((long)i * RecordSize, payload, default);
				Assert.IsTrue(payload.AsSpan().SequenceEqual(expected.AsSpan(i * RecordSize, RecordSize)));
			}
		}

		[TestMethod]
		[DataRow(65535)]
		[DataRow(65536)]
		[DataRow(65537)]
		[DataRow(1048577)]
		public async Task SpoolPreservesOrderingAcrossBufferedAndDirectWritesAsync(int payloadSize)
		{
			using SpoolDirectory directory = new();
			using PartitionReplaySpool spool = new(directory.Settings, directory.Root, NullLogger.Instance);
			string path = Directory.GetFiles(PartitionReplaySpool.GetDirectory(directory.Root)).Single();
			byte[] expected = new byte[payloadSize + 6];
			new Random(53).NextBytes(expected);
			Assert.AreEqual(0L, await spool.AppendAsync(expected.AsMemory(0, 3), default));
			Assert.AreEqual(3L, await spool.AppendAsync(ReadOnlyMemory<byte>.Empty, default));
			Assert.AreEqual(0L, new FileInfo(path).Length);
			Assert.AreEqual(3L, await spool.AppendAsync(expected.AsMemory(3, payloadSize), default));
			Assert.AreEqual(payloadSize >= 65536 ? payloadSize + 3L : 0L, new FileInfo(path).Length);
			Assert.AreEqual(payloadSize + 3L, await spool.AppendAsync(expected.AsMemory(payloadSize + 3), default));
			await spool.FinishWritesAsync(default);
			byte[] actual = new byte[expected.Length];
			await spool.ReadExactlyAsync(0, actual, default);
			CollectionAssert.AreEqual(expected, actual);
			await spool.FinishWritesAsync(default); // Repeated finish/disposal must not return a pooled array twice.
		}

		[TestMethod]
		public void SpoolDecoratorFailureClosesTheBufferedAdapter()
		{
			using SpoolDirectory directory = new();
			Stream? adapter = null;
			Assert.ThrowsExactly<IOException>(() =>
			{
				using PartitionReplaySpool spool = new(directory.Settings, directory.Root, NullLogger.Instance, stream =>
				{
					adapter = stream;
					stream.Write(new byte[] { 1 }, 0, 1);
					throw new IOException("decorator failed");
				});
			});
			Assert.IsNotNull(adapter);
			Assert.IsFalse(adapter.CanWrite);
			Assert.ThrowsExactly<ObjectDisposedException>(() => adapter.Write(new byte[] { 2 }, 0, 1));
			directory.AssertEmpty();
		}

		[TestMethod]
		[DoNotParallelize]
		[DataRow(false)]
		[DataRow(true)]
		public async Task FailedSpoolFinishKeepsBufferedBytesChargedUntilDisposalAsync(bool cancel)
		{
			using SpoolDirectory directory = new();
			directory.Settings.MaxSpoolBytes = 8;
			directory.Settings.MaxConcurrentSpoolBytes = 8;
			using CancellationTokenSource cancellation = new();
			using (PartitionReplaySpool spool = new(directory.Settings, directory.Root, NullLogger.Instance,
				stream => new ReplayTestStream(stream) { Failure = cancel ? "" : "flush" }))
			{
				await spool.AppendAsync(new byte[8], default);
				string path = Directory.GetFiles(PartitionReplaySpool.GetDirectory(directory.Root)).Single();
				Assert.AreEqual(0L, new FileInfo(path).Length, "the charged payload is still buffered");
				if (cancel)
				{
					await cancellation.CancelAsync();
					await Assert.ThrowsAsync<OperationCanceledException>(() => spool.FinishWritesAsync(cancellation.Token));
				}
				else
				{
					await Assert.ThrowsExactlyAsync<IOException>(() => spool.FinishWritesAsync(default));
				}
				using PartitionReplaySpool blocked = new(directory.Settings, directory.Root, NullLogger.Instance);
				await Assert.ThrowsExactlyAsync<IOException>(async () => await blocked.AppendAsync(new byte[1], default));
			}
			directory.AssertEmpty();
			using PartitionReplaySpool recovered = new(directory.Settings, directory.Root, NullLogger.Instance);
			await recovered.AppendAsync(new byte[8], default);
			await recovered.FinishWritesAsync(default);
		}

		private static IPartitionRecordStore CreateDiskStore(bool block, int shift = 24, int minEntries = 16) => block
			? new BlockPartitionStore(StoreSettings(minEntries: minEntries), new() { TargetBlockBytes = 1 << shift, MaxBlockRecords = 128 }, new BlockMaintenanceBudget())
			: new CompactPartitionStore(StoreSettings(minEntries: minEntries), shift);

		[TestMethod]
		[DataRow(6, false)]
		[DataRow(6, true)]
		[DataRow(24, false)]
		[DataRow(24, true)]
		public async Task DiskReplayMatchesMemoryAndSubsequentMergesAsync(int shift, bool block)
		{
			using SpoolDirectory directory = new();
			List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> log = BuildSyntheticLog(4000, 250);
			// Include prefix collisions and a payload exceeding a production chunk.
			for (int i = 0; i < 5; i++)
			{
				log.Add((MakePrefixSharingKey(0, i), new DataStorePartitionValue(MakeLargePayload(i), i % 2 == 0)));
			}
			byte[] large = new byte[(1 << shift) + 123];
			new Random(73).NextBytes(large);
			log.Add((MakeKey(999), new DataStorePartitionValue(large, false)));
			IPartitionRecordStore disk = CreateDiskStore(block, shift, 16);
			DictionaryRecordStore reference = new();
			long expected = await reference.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(log));
			long lastReadEnd = 0;
			long readBytes = 0;
			Assert.AreEqual(expected, await ((IPartitionDiskBuildStore)disk).BulkLoadFromDiskAsync<ReplayTestRecord>(EnumerateAsync(log), directory.Settings, directory.Root, NullLogger.Instance, token: default,
				decorate: stream => new ReplayTestStream(stream)
				{
					OnRead = (offset, length) =>
					{
						Assert.IsTrue(offset >= lastReadEnd, "packing must not seek backwards or reread superseded payloads");
						lastReadEnd = offset + length;
						readBytes += length;
					},
				}));
			Assert.AreEqual(expected, readBytes, "only surviving payloads should be read");
			directory.AssertEmpty();
			AssertSameContents(reference, disk, "disk replay");
			long initialMerges = disk.MergeCount;
			if (block)
			{
				Assert.IsTrue(initialMerges >= 1);
			}
			else
			{
				Assert.AreEqual(1L, initialMerges);
			}
			for (int i = 0; i < 300; i++)
			{
				DataStorePartitionValue value = new(MakeNonEmptyPayload(i), i % 2 == 0);
				Assert.AreEqual(reference.Upsert(MakeKey(i), value), disk.Upsert(MakeKey(i), value));
				if (i % 3 == 0)
				{
					Assert.AreEqual(reference.Remove(MakeKey(i)), disk.Remove(MakeKey(i)));
				}
			}
			AssertSameContents(reference, disk, "writes after disk replay");
			Assert.IsTrue(disk.MergeCount > initialMerges);
		}

		[TestMethod]
		[DoNotParallelize] // Spool quotas are process-wide.
		[DataRow(false)]
		[DataRow(true)]
		public async Task SpoolMetadataOverwritePreservesExtentAndAppendPositionAsync(bool flushed)
		{
			using SpoolDirectory directory = new();
			directory.Settings.MaxSpoolBytes = 8;
			directory.Settings.MaxConcurrentSpoolBytes = 8;
			using (PartitionReplaySpool spool = new(directory.Settings, directory.Root, NullLogger.Instance))
			{
				Assert.AreEqual(0L, await spool.AppendAsync(new byte[] { 1, 2, 3, 4 }, default));
				if (flushed)
				{
					await spool.FinishWritesAsync(default);
				}
				await spool.OverwriteAsync(1, new byte[] { 8, 9 }, default);
				Assert.AreEqual(4L, spool.BytesWritten);
				await Assert.ThrowsExactlyAsync<ArgumentOutOfRangeException>(() => spool.OverwriteAsync(3, new byte[] { 0, 0 }, default).AsTask());
				Assert.AreEqual(4L, await spool.AppendAsync(new byte[] { 5, 6, 7, 8 }, default));
				await spool.FinishWritesAsync(default);
				byte[] actual = new byte[8];
				await spool.ReadExactlyAsync(0, actual, default);
				CollectionAssert.AreEqual(new byte[] { 1, 8, 9, 4, 5, 6, 7, 8 }, actual);
			}
			directory.AssertEmpty();
		}

		[TestMethod]
		[DoNotParallelize] // Spool quotas are process-wide.
		[DataRow(false, false)]
		[DataRow(false, true)]
		[DataRow(true, false)]
		[DataRow(true, true)]
		public async Task DiskReplayUpdatesResidentMetadataWithoutRestagingItsBodyAsync(bool block, bool failOverwrite)
		{
			using SpoolDirectory directory = new();
			byte[] body = new byte[32768];
			new Random(73).NextBytes(body);
			DataStoreRefRecord resident = new(BlobId.FromBlob(body), body)
			{
				Metadata = DataStoreMergeMetadata.CreateMutation(new DateTime(2026, 1, 1, 0, 0, 0, DateTimeKind.Utc)),
			};
			DataStoreRefRecord finalized = resident with { Metadata = resident.Metadata with { FreshnessUtcTicks = resident.Metadata.FreshnessUtcTicks - 1, IsFinalized = true } };
			DataStoreRefRecord tail = new(BlobId.FromBlob(new byte[] { 3 }), new byte[] { 3 }) { Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow) };
			DataStoreRefRecord expected = resident with { Metadata = resident.Metadata with { IsFinalized = true } };
			byte[] firstPayload = DataStoreRefRecord.Serialize(resident);
			byte[] tailPayload = DataStoreRefRecord.Serialize(tail);
			directory.Settings.MaxSpoolBytes = firstPayload.Length + tailPayload.Length;
			directory.Settings.MaxConcurrentSpoolBytes = directory.Settings.MaxSpoolBytes;
			List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> log = new()
			{
				(MakeKey(0), new(firstPayload, false, new DateTime(100, DateTimeKind.Utc))),
				(MakeKey(0), new(DataStoreRefRecord.Serialize(finalized), true, new DateTime(200, DateTimeKind.Utc))),
				(MakeKey(1), new(tailPayload, false, new DateTime(300, DateTimeKind.Utc))),
			};
			IPartitionRecordStore store = CreateDiskStore(block);
			long readBytes = 0;
			long writtenBytes = 0;
			try
			{
				Task<long> load = ((IPartitionDiskBuildStore)store).BulkLoadFromDiskAsync<DataStoreRefRecord>(EnumerateAsync(log), directory.Settings, directory.Root, NullLogger.Instance,
					decorate: stream => new ReplayTestStream(stream)
					{
						Failure = failOverwrite ? "overwrite" : "",
						OnRead = (_, length) => readBytes += length,
						OnWrite = (_, length) => writtenBytes += length,
					}, token: default);
				if (failOverwrite)
				{
					await Assert.ThrowsExactlyAsync<IOException>(() => load);
					Assert.IsTrue(store.IsEmpty, "A partial metadata overwrite must not publish the private build.");
					directory.AssertEmpty();
					await ((IPartitionDiskBuildStore)store).BulkLoadFromDiskAsync<DataStoreRefRecord>(EnumerateAsync(log), directory.Settings, directory.Root, NullLogger.Instance, token: default);
				}
				else
				{
					Assert.AreEqual((long)firstPayload.Length + tailPayload.Length, await load);
					Assert.AreEqual((long)firstPayload.Length + tailPayload.Length, readBytes, "Only packing should read the bodies.");
					Assert.AreEqual(readBytes + 46, writtenBytes, "Synthesis writes only the Ref merge header.");
				}
				Assert.IsTrue(store.TryGetValue(MakeKey(0), out DataStorePartitionValue value));
				CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(expected), value.GetFirstRow());
				Assert.AreEqual(100L, value.LastLogWriteTimeUtc.Ticks);
				Assert.IsTrue(value.IsFinalized);
				Assert.IsTrue(store.TryGetValue(MakeKey(1), out DataStorePartitionValue appended));
				CollectionAssert.AreEqual(tailPayload, appended.GetFirstRow());
				directory.AssertEmpty();
			}
			finally
			{
				store.Clear();
			}
		}

		[TestMethod]
		[DataRow(false, false)]
		[DataRow(false, true)]
		[DataRow(true, false)]
		[DataRow(true, true)]
		public async Task EmptyDiskReplayBuildsNothingAsync(bool deleted, bool block)
		{
			using SpoolDirectory directory = new();
			List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> log = new();
			if (deleted)
			{
				log.Add((MakeKey(1), new DataStorePartitionValue(new byte[10], true)));
				log.Add((MakeKey(1), new DataStorePartitionValue(Array.Empty<byte>(), true)));
			}
			IPartitionRecordStore store = CreateDiskStore(block);
			Assert.AreEqual(0L, await ((IPartitionDiskBuildStore)store).BulkLoadFromDiskAsync<ReplayTestRecord>(EnumerateAsync(log), directory.Settings, directory.Root, NullLogger.Instance, token: default));
			Assert.IsTrue(store.IsEmpty);
			Assert.AreEqual(0L, store.MergeCount);
			directory.AssertEmpty();
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task DiskReplayHandlesShortReadsAsync(bool block)
		{
			using SpoolDirectory directory = new();
			List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> log = BuildSyntheticLog(500, 60);
			IPartitionRecordStore store = CreateDiskStore(block, 6);
			await ((IPartitionDiskBuildStore)store).BulkLoadFromDiskAsync<ReplayTestRecord>(EnumerateAsync(log), directory.Settings, directory.Root, NullLogger.Instance, token: default,
				decorate: stream => new ReplayTestStream(stream) { MaxRead = 3 });
			DictionaryRecordStore reference = new();
			await reference.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(log));
			AssertSameContents(reference, store, "partial reads");
			directory.AssertEmpty();
		}

		[TestMethod]
		[DataRow("write", false)]
		[DataRow("write", true)]
		[DataRow("read", false)]
		[DataRow("read", true)]
		[DataRow("read-cleanup", false)]
		[DataRow("read-cleanup", true)]
		[DataRow("truncate", false)]
		[DataRow("truncate", true)]
		[DataRow("flush", false)]
		[DataRow("flush", true)]
		[DataRow("replay", false)]
		[DataRow("replay", true)]
		[DataRow("cancel-replay", false)]
		[DataRow("cancel-replay", true)]
		[DataRow("cancel-pack", false)]
		[DataRow("cancel-pack", true)]
		[DataRow("unexpected-cancel", false)]
		[DataRow("unexpected-cancel", true)]
		public async Task FailedDiskReplayIsEmptyCleanAndRetryableAsync(string failure, bool block)
		{
			using SpoolDirectory directory = new();
			using CancellationTokenSource cancellation = new();
			List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> log = BuildSyntheticLog(500, 60);
			IPartitionRecordStore store = CreateDiskStore(block, 6);
			IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> entries = failure == "replay" ? FaultAfterAsync(log, 200) : EnumerateAsync(log);
			Mock<ILogger> logger = new();
			Exception? caught = null;
			try
			{
				await ((IPartitionDiskBuildStore)store).BulkLoadFromDiskAsync<ReplayTestRecord>(entries, directory.Settings, directory.Root, logger.Object, token: cancellation.Token,
					decorate: stream => new ReplayTestStream(stream) { Failure = failure, Cancellation = cancellation });
			}
			catch (Exception ex)
			{
				caught = ex;
			}
			Assert.IsNotNull(caught, "fault injection must fail the attempt");
			if (failure.StartsWith("cancel", StringComparison.Ordinal))
			{
				Assert.IsInstanceOfType<OperationCanceledException>(caught);
			}
			else if (failure == "unexpected-cancel")
			{
				Assert.IsInstanceOfType<OperationCanceledException>(caught);
				Assert.IsFalse(cancellation.IsCancellationRequested);
			}
			else if (failure == "truncate")
			{
				Assert.IsInstanceOfType<EndOfStreamException>(caught);
			}
			else if (failure == "read-cleanup")
			{
				Assert.AreEqual("read failed", caught.Message, "cleanup must not mask the read failure");
			}
			logger.Verify(l => l.Log(
				It.Is<LogLevel>(level => level >= LogLevel.Warning), It.IsAny<EventId>(), It.IsAny<It.IsAnyType>(),
				It.IsAny<Exception?>(), It.IsAny<Func<It.IsAnyType, Exception?, string>>()),
				cancellation.IsCancellationRequested ? Times.Never() : Times.AtLeastOnce());
			Assert.IsTrue(store.IsEmpty);
			Assert.AreEqual(0L, store.MergeCount);
			directory.AssertEmpty();
			Assert.IsTrue(await ((IPartitionDiskBuildStore)store).BulkLoadFromDiskAsync<ReplayTestRecord>(EnumerateAsync(log), directory.Settings, directory.Root, NullLogger.Instance, token: default) > 0);
			directory.AssertEmpty();
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		[DoNotParallelize]
		public async Task SpoolBudgetsIncludeOverwritesAndAreReleasedAsync(bool block)
		{
			using SpoolDirectory directory = new();
			directory.Settings.MaxSpoolBytes = 20;
			directory.Settings.MaxConcurrentSpoolBytes = 30;
			using (PartitionReplaySpool first = new(directory.Settings, directory.Root, NullLogger.Instance))
			using (PartitionReplaySpool second = new(directory.Settings, directory.Root, NullLogger.Instance))
			{
				await first.AppendAsync(new byte[20], default);
				await second.AppendAsync(new byte[10], default);
				await Assert.ThrowsExactlyAsync<IOException>(async () => await second.AppendAsync(new byte[1], default));
			}
			directory.AssertEmpty();
			IPartitionRecordStore store = CreateDiskStore(block);
			List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> log = new()
			{
				(MakeKey(1), new DataStorePartitionValue(new byte[11], true)),
				(MakeKey(1), new DataStorePartitionValue(Array.Empty<byte>(), true)),
				(MakeKey(1), new DataStorePartitionValue(new byte[11], true)),
			};
			await Assert.ThrowsExactlyAsync<IOException>(() => ((IPartitionDiskBuildStore)store).BulkLoadFromDiskAsync<ReplayTestRecord>(EnumerateAsync(log), directory.Settings, directory.Root, NullLogger.Instance, token: default));
			Assert.IsTrue(store.IsEmpty);
			directory.AssertEmpty();
			log.RemoveRange(1, 2);
			Assert.AreEqual(11L, await ((IPartitionDiskBuildStore)store).BulkLoadFromDiskAsync<ReplayTestRecord>(EnumerateAsync(log), directory.Settings, directory.Root, NullLogger.Instance, token: default));
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => ((IPartitionDiskBuildStore)store).BulkLoadFromDiskAsync<ReplayTestRecord>(EnumerateAsync(log), directory.Settings, directory.Root, NullLogger.Instance, token: default));
			directory.AssertEmpty();
		}

		[TestMethod]
		[DoNotParallelize]
		public async Task AppendAfterDisposalDoesNotConsumeSpoolBudgetAsync()
		{
			using SpoolDirectory directory = new();
			directory.Settings.MaxSpoolBytes = 8;
			directory.Settings.MaxConcurrentSpoolBytes = 8;
			using PartitionReplaySpool disposed = new(directory.Settings, directory.Root, NullLogger.Instance);
			await disposed.AppendAsync(new byte[8], default);
			disposed.Dispose();
			await Assert.ThrowsExactlyAsync<ObjectDisposedException>(async () => await disposed.AppendAsync(new byte[1], default));
			disposed.Dispose();
			using PartitionReplaySpool next = new(directory.Settings, directory.Root, NullLogger.Instance);
			await next.AppendAsync(new byte[8], default);
			next.Dispose();
			directory.AssertEmpty();
		}

		[TestMethod]
		[DoNotParallelize]
		[DataRow(false)]
		[DataRow(true)]
		public async Task FailedSpoolCleanupRetainsBudgetUntilReclaimedAsync(bool removedByTempCleanup)
		{
			using SpoolDirectory directory = new();
			directory.Settings.MaxSpoolBytes = 8;
			directory.Settings.MaxConcurrentSpoolBytes = 8;
			string? path = null;
			using (PartitionReplaySpool failed = new(directory.Settings, directory.Root, NullLogger.Instance,
				stream => new ReplayTestStream(stream) { AfterDispose = () => Directory.CreateDirectory(path!) }))
			{
				path = Directory.GetFiles(PartitionReplaySpool.GetDirectory(directory.Root)).Single();
				await failed.AppendAsync(new byte[8], default);
			}
			try
			{
				// A directory at the file path forces File.Delete to fail even for a privileged test runner.
				Assert.IsTrue(Directory.Exists(path));
				using (PartitionReplaySpool blocked = new(directory.Settings, directory.Root, NullLogger.Instance))
				{
					await Assert.ThrowsExactlyAsync<IOException>(async () => await blocked.AppendAsync(new byte[1], default));
				}
				Directory.Delete(path);
				await File.WriteAllBytesAsync(path, new byte[8]);
				if (removedByTempCleanup)
				{
					GCSettings gc = new() { CleanTempFiles = true, TempCleanupMaximumAge = TimeSpan.Zero };
					BufferedPayloadOptions buffering = new() { FilesystemTempPayloadRoot = directory.Root };
					await using TempCleanupService cleaner = new(
						Mock.Of<IOptionsMonitor<GCSettings>>(o => o.CurrentValue == gc),
						Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(o => o.CurrentValue == buffering),
						NullLogger<TempCleanupService>.Instance);
					Assert.IsTrue(await cleaner.OnPollAsync(new object(), default));
					Assert.IsFalse(File.Exists(path));
				}
				using (PartitionReplaySpool recovered = new(directory.Settings, directory.Root, NullLogger.Instance))
				{
					Assert.IsFalse(File.Exists(path), "reclaimed bytes must no longer occupy disk space");
					await recovered.AppendAsync(new byte[8], default);
					using PartitionReplaySpool other = new(directory.Settings, directory.Root, NullLogger.Instance);
					await Assert.ThrowsExactlyAsync<IOException>(async () => await other.AppendAsync(new byte[1], default));
				}
				directory.AssertEmpty();
			}
			finally
			{
				if (Directory.Exists(path))
				{
					Directory.Delete(path);
				}
				File.Delete(path);
				using PartitionReplaySpool drain = new(directory.Settings, directory.Root, NullLogger.Instance);
			}
		}

		private sealed class SpoolDirectory : IDisposable
		{
			public string Root { get; } = Path.Combine(Path.GetTempPath(), "jupiter-spool-test-" + Guid.NewGuid().ToString("N"));
			public DiskBackedRebuildSettings Settings { get; } = new()
			{
				MaxSpoolBytes = 128L * 1024 * 1024,
				MaxConcurrentSpoolBytes = 256L * 1024 * 1024,
			};

			public void AssertEmpty() => Assert.AreEqual(0, Directory.GetFiles(PartitionReplaySpool.GetDirectory(Root)).Length, "spool leaked");
			public void Dispose()
			{
				if (Directory.Exists(Root))
				{
					Directory.Delete(Root, recursive: true);
				}
			}
		}

		private sealed class ReplayTestStream(Stream inner) : Stream
		{
			private readonly Stream _inner = inner;
			public int MaxRead { get; init; } = int.MaxValue;
			public Action<long, int>? OnRead { get; init; }
			public Action<long, int>? OnWrite { get; init; }
			public Action? AfterDispose { get; init; }
			public string Failure { get; init; } = "";
			public CancellationTokenSource? Cancellation { get; init; }
			public override bool CanRead => true;
			public override bool CanSeek => true;
			public override bool CanWrite => true;
			public override long Length => _inner.Length;
			public override long Position { get => _inner.Position; set => _inner.Position = value; }
			public override void Flush() => _inner.Flush();
			public override async Task FlushAsync(CancellationToken cancellationToken)
			{
				if (Failure == "flush")
				{
					throw new IOException("flush failed");
				}
				await _inner.FlushAsync(cancellationToken);
				if (Failure == "truncate")
				{
					_inner.SetLength(0);
				}
			}
			public override long Seek(long offset, SeekOrigin origin) => _inner.Seek(offset, origin);
			public override void SetLength(long value) => _inner.SetLength(value);
			public override int Read(byte[] buffer, int offset, int count) => ReadAsync(buffer.AsMemory(offset, count)).AsTask().GetAwaiter().GetResult();
			public override void Write(byte[] buffer, int offset, int count) => WriteAsync(buffer.AsMemory(offset, count)).AsTask().GetAwaiter().GetResult();
			public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
			{
				if (Failure is "read" or "read-cleanup")
				{
					throw new IOException("read failed");
				}
				if (Failure == "unexpected-cancel")
				{
					throw new OperationCanceledException("unexpected cancellation");
				}
				if (Failure == "cancel-pack")
				{
					await Cancellation!.CancelAsync();
				}
				long offset = Position;
				int read = await _inner.ReadAsync(buffer[..Math.Min(MaxRead, buffer.Length)], cancellationToken);
				OnRead?.Invoke(offset, read);
				return read;
			}
			public override async ValueTask WriteAsync(ReadOnlyMemory<byte> buffer, CancellationToken cancellationToken = default)
			{
				if (Failure == "write")
				{
					throw new IOException("write failed");
				}
				if (Failure == "overwrite" && Position < Length)
				{
					await _inner.WriteAsync(buffer[..1], cancellationToken);
					throw new IOException("metadata overwrite failed after a partial write");
				}
				OnWrite?.Invoke(Position, buffer.Length);
				if (Failure == "cancel-replay")
				{
					await Cancellation!.CancelAsync();
				}
				await _inner.WriteAsync(buffer, cancellationToken);
			}
			protected override void Dispose(bool disposing)
			{
				if (disposing && Failure == "read-cleanup")
				{
					throw new IOException("cleanup failed");
				}
				if (disposing)
				{
					_inner.Dispose();
					AfterDispose?.Invoke();
				}
				base.Dispose(disposing);
			}
		}

		[TestMethod]
		public async Task BulkLoadMatchesPerEntryLoadAsync()
		{
			await AssertBulkLoadMatchesPerEntryLoadAsync(payloadChunkShift: 24);
		}

		[TestMethod]
		public async Task BulkLoadMatchesPerEntryLoadWithChunkedPayloadsAsync()
		{
			// a 64 byte payload chunk against payloads of 0..199 bytes, so the single snapshot build the bulk load does
			// has to straddle chunk boundaries constantly - the per-entry path reaches those boundaries across many
			// merges instead, which is a different path through the same stitching code
			await AssertBulkLoadMatchesPerEntryLoadAsync(payloadChunkShift: 6);
		}

		/// <summary>
		/// A cold load replayed from the log has to produce exactly the same partition whether it is applied one entry
		/// at a time or bulk loaded in a single pass. The synthetic log deliberately writes each key several times and
		/// deletes some of them, since duplicate keys and tombstones are where the two paths could disagree: the
		/// per-entry path resolves them by overwriting the store repeatedly, the bulk path by resolving them up front.
		/// </summary>
		private static async Task AssertBulkLoadMatchesPerEntryLoadAsync(int payloadChunkShift)
		{
			List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> log = BuildSyntheticLog(entryCount: 4000, keySpace: 250);

			// the same values go through both paths, so creation times match and any difference is the loader's doing
			CompactPartitionStore perEntry = new CompactPartitionStore(StoreSettings(minEntries: 16), payloadChunkShift: payloadChunkShift);
			long perEntryBytes = 0;
			foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in log)
			{
				perEntryBytes += value.IsDeleted() ? perEntry.Remove(key) : perEntry.Upsert(key, value);
			}

			CompactPartitionStore bulk = new CompactPartitionStore(StoreSettings(minEntries: 16), payloadChunkShift: payloadChunkShift);
			long bulkBytes = await bulk.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(log));

			// the legacy store is the reference for what the replay means, loaded both ways as well
			DictionaryRecordStore referencePerEntry = new DictionaryRecordStore();
			long referencePerEntryBytes = 0;
			foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in log)
			{
				referencePerEntryBytes += value.IsDeleted() ? referencePerEntry.Remove(key) : referencePerEntry.Upsert(key, value);
			}
			DictionaryRecordStore referenceBulk = new DictionaryRecordStore();
			long referenceBulkBytes = await referenceBulk.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(log));

			// each store against ITS OWN per-entry total first, so a byte-accounting regression names the loader that
			// caused it, then the two implementations against each other
			Assert.AreEqual(perEntryBytes, bulkBytes, "compact store tracked byte totals diverged between its two loaders");
			Assert.AreEqual(referencePerEntryBytes, referenceBulkBytes, "dictionary store tracked byte totals diverged between its two loaders");
			Assert.AreEqual(referencePerEntryBytes, perEntryBytes, "compact and dictionary stores disagreed on the tracked byte total");

			AssertSameContents(referencePerEntry, perEntry, "compact per-entry load did not match the reference");
			AssertSameContents(referencePerEntry, referenceBulk, "dictionary bulk load did not match the per-entry load");
			AssertSameContents(referencePerEntry, bulk, "compact bulk load did not match the per-entry load");

			// and the reason the bulk path exists: the snapshot is built once rather than once per merge cadence
			Assert.IsTrue(perEntry.MergeCount > 1, $"expected the per-entry load to merge repeatedly, it merged {perEntry.MergeCount} times");
			Assert.AreEqual(1, bulk.MergeCount, "a bulk load should build exactly one snapshot");
		}

		[TestMethod]
		public async Task BulkLoadRefusesAStoreThatAlreadyHoldsRecordsAsync()
		{
			// Loading over existing records would silently drop them - the compact store builds its snapshot from
			// empty - so both stores refuse rather than letting a caller lose data.
			CompactPartitionStore compact = new CompactPartitionStore(StoreSettings(minEntries: 8));
			compact.Upsert(MakeKey(0), new DataStorePartitionValue(MakePayload(0), isFinalized: true));
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => compact.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(new List<(DataStorePartitionKey, DataStorePartitionValue)>())));

			DictionaryRecordStore reference = new DictionaryRecordStore();
			reference.Upsert(MakeKey(0), new DataStorePartitionValue(MakePayload(0), isFinalized: true));
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => reference.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(new List<(DataStorePartitionKey, DataStorePartitionValue)>())));
		}

		[TestMethod]
		public async Task BulkLoadThatFaultsLeavesTheStoreLoadableAsync()
		{
			// A cold hydration reads the log straight off disk, so the replay can fail part way through. If a failed
			// load left records behind, the store would no longer be empty, the caller's byte accounting would never be
			// applied, and the retry would hit the not-empty guard instead - wedging the partition permanently. So a
			// failed load has to leave the store exactly as it was.
			List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> log = BuildSyntheticLog(entryCount: 500, keySpace: 60);

			foreach (IPartitionRecordStore store in new IPartitionRecordStore[] { new CompactPartitionStore(StoreSettings(minEntries: 16)), new DictionaryRecordStore() })
			{
				await Assert.ThrowsExactlyAsync<InvalidStreamException>(() => store.BulkLoadAsync<ReplayTestRecord>(FaultAfterAsync(log, 200)));

				Assert.IsTrue(store.IsEmpty, $"{store.GetType().Name} kept records from a failed load");
				Assert.AreEqual(0, store.Count, $"{store.GetType().Name} kept records from a failed load");

				// and the retry, which is what actually happens when the next request re-triggers hydration, works
				long trackedBytes = await store.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(log));
				Assert.IsTrue(trackedBytes > 0, $"{store.GetType().Name} loaded nothing on the retry");
				Assert.IsFalse(store.IsEmpty, $"{store.GetType().Name} was still empty after the retry");
			}
		}

		/// <summary>Yields entries until the given count, then fails the way a corrupt or unreadable segment would.</summary>
		private static async IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> FaultAfterAsync(IEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> entries, int yieldCount)
		{
			int yielded = 0;
			foreach ((DataStorePartitionKey Key, DataStorePartitionValue Value) entry in entries)
			{
				if (yielded++ == yieldCount)
				{
					// the type a corrupt segment actually surfaces as, which is what hydration is written to survive
					throw new InvalidStreamException("simulated failure part way through a log replay");
				}

				yield return entry;
			}

			await Task.CompletedTask;
		}

		[TestMethod]
		public async Task BulkLoadOfAnEmptyLogLeavesAnEmptyStoreAsync()
		{
			CompactPartitionStore compact = new CompactPartitionStore(StoreSettings(minEntries: 8));
			long bytes = await compact.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(new List<(DataStorePartitionKey, DataStorePartitionValue)>()));

			Assert.AreEqual(0, bytes);
			Assert.AreEqual(0, compact.Count);
			Assert.IsTrue(compact.IsEmpty);
			// nothing was built, so nothing should be reported as built
			Assert.AreEqual(0, compact.MergeCount);

			// a store loaded from an empty log still has to behave normally afterwards
			compact.Upsert(MakeKey(0), new DataStorePartitionValue(MakePayload(0), isFinalized: true));
			Assert.IsTrue(compact.TryGetValue(MakeKey(0), out DataStorePartitionValue value));
			CollectionAssert.AreEqual(MakePayload(0), value.GetFirstRow());
		}

		[TestMethod]
		public async Task BulkLoadedStoreKeepsWorkingForWritesAndMergesAsync()
		{
			// The bulk load leaves the store holding a snapshot and an empty delta, which is the same shape a merge
			// produces - so ordinary traffic on top of it, including further merges, has to behave exactly as usual.
			List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> log = BuildSyntheticLog(entryCount: 1500, keySpace: 120);

			CompactPartitionStore compact = new CompactPartitionStore(StoreSettings(minEntries: 16));
			await compact.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(log));

			DictionaryRecordStore reference = new DictionaryRecordStore();
			await reference.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(log));

			Random rng = new Random(75319);
			for (int op = 0; op < 2000; op++)
			{
				DataStorePartitionKey key = MakeKey(rng.Next(200));
				if (rng.Next(4) == 0)
				{
					Assert.AreEqual(reference.Remove(key), compact.Remove(key), $"remove byte delta diverged at op {op}");
				}
				else
				{
					DataStorePartitionValue value = new DataStorePartitionValue(MakePayload(op + 10000), isFinalized: (op & 1) == 0);
					Assert.AreEqual(reference.Upsert(key, value), compact.Upsert(key, value), $"upsert byte delta diverged at op {op}");
				}
			}

			AssertSameContents(reference, compact, "the store diverged from the reference after writing on top of a bulk load");
			Assert.IsTrue(compact.MergeCount > 1, "the post-load writes should still have triggered merges");
		}

		[TestMethod]
		[DataRow(4)]
		[DataRow(24)]
		public async Task BulkReplayHandlesSharedUnsignedPrefixesAndSlotReuseAsync(int chunkShift)
		{
			CompactPartitionStore compact = new CompactPartitionStore(StoreSettings(minEntries: 16), chunkShift);
			DictionaryRecordStore reference = new DictionaryRecordStore();
			Random random = new Random(57121255);
			List<(DataStorePartitionKey, DataStorePartitionValue)> log = new();
			int[] sizes = { 24, 36, 65, 131, 1025 };
			for (int i = 0; i < 20000; i++)
			{
				int id = random.Next(1800);
				byte[] key = new byte[20];
				BinaryPrimitives.WriteUInt64BigEndian(key, id % 4 == 0 ? ulong.MaxValue : (ulong)(id % 11));
				BinaryPrimitives.WriteInt32BigEndian(key.AsSpan(16), id);
				byte[] payload = new byte[i % 7 == 0 ? 0 : sizes[random.Next(sizes.Length)]];
				random.NextBytes(payload);
				// Later writes deliberately have older timestamps.
				log.Add((new DataStorePartitionKey(key), new DataStorePartitionValue(payload, i % 3 == 0,
					new DateTime(638900000000000000 - i, DateTimeKind.Utc))));
			}

			int enumerations = 0;
			async IAsyncEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Once()
			{
				Assert.AreEqual(1, ++enumerations);
				foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in log)
				{
					yield return (key, value);
				}
				await Task.CompletedTask;
			}

			long expectedBytes = await reference.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(log));
			Assert.AreEqual(expectedBytes, await compact.BulkLoadAsync<ReplayTestRecord>(Once()));
			AssertSameContents(reference, compact, "packed replay");
			Assert.AreEqual(1, compact.MergeCount);
			DataStorePartitionKey[] sorted = compact.Enumerate().Select(pair => pair.Item1).ToArray();
			Assert.IsTrue(sorted.Zip(sorted.Skip(1), (a, b) => a.CompareTo(b) < 0).All(ordered => ordered));
			foreach ((DataStorePartitionKey key, DataStorePartitionValue expected) in reference.Enumerate())
			{
				Assert.IsTrue(compact.TryGetValue(key, out DataStorePartitionValue actual));
				CollectionAssert.AreEqual(expected.GetFirstRow(), actual.GetFirstRow());
				Assert.AreEqual(expected.LastLogWriteTimeUtc, actual.LastLogWriteTimeUtc);
				Assert.AreEqual(expected.IsFinalized, actual.IsFinalized);
			}
		}

		[TestMethod]
		public void PackedReplayReusesSlotsAndReleasesEmptyArena()
		{
			using PackedReplayProbe builder = new PackedReplayProbe();
			builder.Add(0, 17);
			builder.Add(1, 31);
			for (int i = 0; i < 1000; i++)
			{
				builder.Add(0, 17);
			}
			Assert.AreEqual(48L, builder.Used);
			builder.Add(0, 0);
			Assert.AreEqual(1, builder.FreeSlots);
			builder.Add(2, 17);
			Assert.AreEqual(48L, builder.Used);
			Assert.AreEqual(0, builder.FreeSizes, "empty free-list containers must be removed");
			builder.Add(2, 65);
			Assert.AreEqual(113L, builder.Used);
			builder.Add(3, 17);
			Assert.AreEqual(113L, builder.Used, "a resized value's old slot must be reusable");
			Assert.AreEqual(128L, builder.Reserved, "records may cross the 16-byte chunks");
			builder.Add(1, 0);
			builder.Add(2, 0);
			Assert.AreEqual(113L, builder.Used, "partial deletion must not repack the arena");
			builder.Add(3, 0);
			Assert.AreEqual(0L, builder.Used);
			Assert.AreEqual(0L, builder.Reserved);
			Assert.AreEqual(0, builder.MapCapacity);
			Assert.AreEqual(0, builder.FreeCapacity);
			builder.Add(4, 19);
			Assert.AreEqual(19L, builder.Used);
			Assert.AreEqual(32L, builder.Reserved);
		}

		[TestMethod]
		public void PackedReplayRetainsReusableSlotsAcrossSizeChurn()
		{
			using PackedReplayProbe builder = new PackedReplayProbe();
			builder.Add(0, 1);
			for (int length = 2; length <= 100; length++)
			{
				builder.Add(0, length);
			}
			Assert.AreEqual(5050L, builder.Used, "distinct sizes strand slots rather than triggering repacking");
			Assert.AreEqual(99, builder.FreeSlots);
			for (int length = 99; length > 0; length--)
			{
				builder.Add(0, length);
			}
			Assert.AreEqual(5050L, builder.Used, "all previous sizes remain available for reuse");
			Assert.AreEqual(99, builder.FreeSlots);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task BulkReplayFailureAfterSlotReuseCanRetryAsync(bool cancel)
		{
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 8), 4);
			List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> log = BuildSyntheticLog(20000, 30);
			async IAsyncEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Failing()
			{
				await foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in EnumerateAsync(log))
				{
					yield return (key, value);
				}
				if (cancel)
				{
					throw new OperationCanceledException();
				}
				throw new InvalidStreamException("failed after slot reuse");
			}
			if (cancel)
			{
				await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => store.BulkLoadAsync<ReplayTestRecord>(Failing()));
			}
			else
			{
				await Assert.ThrowsExactlyAsync<InvalidStreamException>(() => store.BulkLoadAsync<ReplayTestRecord>(Failing()));
			}
			Assert.IsTrue(store.IsEmpty);
			Assert.AreEqual(0, store.MergeCount);
			Assert.AreEqual(0L, PrivateField(store, "_reportedBytes"));
			DictionaryRecordStore reference = new DictionaryRecordStore();
			Assert.AreEqual(await reference.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(log)), await store.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(log)));
			AssertSameContents(reference, store, "retry after slot reuse");
			Assert.AreEqual(1, store.MergeCount);
		}

		[TestMethod]
		public async Task BulkReplayAllDeletedAndNormallyEndedInputAsync()
		{
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 8), 4);
			List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> log = BuildSyntheticLog(1000, 20);
			for (int i = 0; i < 20; i++)
			{
				log.Add((MakeKey(i), new DataStorePartitionValue(Array.Empty<byte>(), true)));
			}
			Assert.AreEqual(0L, await store.BulkLoadAsync<ReplayTestRecord>(EnumerateAsync(log)));
			Assert.AreEqual(0, store.MergeCount);
			Assert.IsTrue(store.IsEmpty);
			async IAsyncEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> EndingNormally()
			{
				yield return (MakeKey(0), new DataStorePartitionValue(new byte[19], true));
				await Task.CompletedTask;
				yield break;
			}
			Assert.AreEqual(19L, await store.BulkLoadAsync<ReplayTestRecord>(EndingNormally()));
			Assert.AreEqual(1, store.MergeCount, "normal iterator completion must publish, unlike a thrown cancellation");
		}

		[TestMethod]
		public void PackedReplayChecksAllocationArithmeticWithoutLargeAllocations()
		{
			MethodInfo chunkCount = typeof(CompactPartitionStore).GetMethod("PayloadChunkCount", BindingFlags.Static | BindingFlags.NonPublic)!;
			Assert.AreEqual(2049, chunkCount.Invoke(null, new object[] { (long)int.MaxValue + 2, 20 }));
			TargetInvocationException chunks = Assert.ThrowsExactly<TargetInvocationException>(() => chunkCount.Invoke(null, new object[] { long.MaxValue, 20 }));
			Assert.IsInstanceOfType<InvalidOperationException>(chunks.InnerException);
			Type snapshot = typeof(CompactPartitionStore).GetNestedType("Snapshot", BindingFlags.NonPublic)!;
			MethodInfo keyLength = snapshot.GetMethod("PackedKeyBufferLength", BindingFlags.Static | BindingFlags.NonPublic)!;
			TargetInvocationException keys = Assert.ThrowsExactly<TargetInvocationException>(() => keyLength.Invoke(null, new object[] { Array.MaxLength / 20 + 1 }));
			Assert.IsInstanceOfType<InvalidOperationException>(keys.InnerException);
			using PackedReplayProbe builder = new PackedReplayProbe();
			builder.Buffer.GetType().GetField("_end", BindingFlags.Instance | BindingFlags.NonPublic)!.SetValue(builder.Buffer, long.MaxValue - 1);
			TargetInvocationException overflow = Assert.ThrowsExactly<TargetInvocationException>(() => builder.Add(0, 17));
			Assert.IsInstanceOfType<OverflowException>(overflow.InnerException);
		}

		private static object PrivateField(object instance, string name) => instance.GetType().GetField(name, BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(instance)!;

		// Bookkeeping probes deliberately avoid GC timing assertions or widening the production interface.
		private sealed class PackedReplayProbe : IDisposable
		{
			private readonly object _builder = Activator.CreateInstance(typeof(PartitionReplayBuffer), new object[] { 4 })!;
			public object Buffer => PrivateField(_builder, "_payloads");
			public long Used => (long)PrivateField(Buffer, "_end");
			public long Reserved => ((IList)PrivateField(Buffer, "_chunks")).Count * 16L;
			private IDictionary Free => (IDictionary)PrivateField(Buffer, "_free");
			public int FreeSizes => Free.Count;
			public int FreeSlots => Free.Values.Cast<Stack<long>>().Sum(slots => slots.Count);
			public int FreeCapacity => Capacity(Free);
			public int MapCapacity
			{
				get
				{
					object table = PrivateField(_builder, "_resolved");
					return (int)table.GetType().GetProperty("Capacity")!.GetValue(table)!;
				}
			}
			private static int Capacity(object dictionary) => (int)dictionary.GetType().GetMethod("EnsureCapacity")!.Invoke(dictionary, new object[] { 0 })!;
			public void Add(int key, int length) => _builder.GetType().GetMethod("Add")!.MakeGenericMethod(typeof(ReplayTestRecord)).Invoke(_builder, new object[] { MakeKey(key), new DataStorePartitionValue(new byte[length], true) });
			public void Dispose() => ((IDisposable)_builder).Dispose();
		}

		private static void AssertSameContents(IPartitionRecordStore expected, IPartitionRecordStore actual, string message)
		{
			Assert.AreEqual(expected.Count, actual.Count, $"{message} (counts)");
			Assert.AreEqual(expected.IsEmpty, actual.IsEmpty, $"{message} (emptiness)");

			Dictionary<string, Tuple<byte[], bool, long>> expectedSet = Materialize(expected);
			Dictionary<string, Tuple<byte[], bool, long>> actualSet = Materialize(actual);
			Assert.AreEqual(expectedSet.Count, actualSet.Count, $"{message} (record count)");
			foreach (KeyValuePair<string, Tuple<byte[], bool, long>> pair in expectedSet)
			{
				Assert.IsTrue(actualSet.TryGetValue(pair.Key, out Tuple<byte[], bool, long>? av), $"{message} (missing key {pair.Key})");
				Assert.IsNotNull(av!.Item1, $"{message} (payload for {pair.Key})");
				Assert.IsTrue(pair.Value.Item1.AsSpan().SequenceEqual(av.Item1), $"{message} (payload for {pair.Key})");
				Assert.AreEqual(pair.Value.Item2, av.Item2, $"{message} (finalized for {pair.Key})");
				Assert.AreEqual(pair.Value.Item3, av.Item3, $"{message} (creation time for {pair.Key})");
			}

			// probe by key as well, since a mis-sorted snapshot still enumerates correctly and only breaks the search
			foreach (string hexKey in expectedSet.Keys)
			{
				DataStorePartitionKey key = new DataStorePartitionKey(Convert.FromHexString(hexKey));
				Assert.IsTrue(actual.TryGetValue(key, out DataStorePartitionValue value), $"{message} (key {hexKey} not found by lookup)");
				byte[] payload = value.GetFirstRow();
				Assert.IsNotNull(payload, $"{message} (looked up payload for {hexKey})");
				Assert.IsTrue(expectedSet[hexKey].Item1.AsSpan().SequenceEqual(payload), $"{message} (looked up payload for {hexKey})");
			}
		}

		/// <summary>
		/// Builds a stand-in for a replayed log: a small key space so most keys are written several times, with roughly
		/// one entry in five a tombstone, including deletes of keys that were never written.
		/// </summary>
		private static List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> BuildSyntheticLog(int entryCount, int keySpace)
		{
			List<(DataStorePartitionKey Key, DataStorePartitionValue Value)> log = new List<(DataStorePartitionKey, DataStorePartitionValue)>(entryCount);
			Random rng = new Random(20260814);
			for (int i = 0; i < entryCount; i++)
			{
				DataStorePartitionKey key = MakeKey(rng.Next(keySpace));
				if (rng.Next(5) == 0)
				{
					// an empty payload is how the log encodes a delete
					log.Add((key, new DataStorePartitionValue(Array.Empty<byte>(), isFinalized: true)));
				}
				else
				{
					// MakePayload can return an empty array, which the loaders would read as a tombstone - so the write
					// branch has to guarantee a payload, or a slice of the intended writes silently become deletes
					log.Add((key, new DataStorePartitionValue(MakeNonEmptyPayload(i), isFinalized: (i % 3) == 0)));
				}
			}
			return log;
		}

		private static async IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> EnumerateAsync(IEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> entries)
		{
			foreach ((DataStorePartitionKey Key, DataStorePartitionValue Value) entry in entries)
			{
				yield return entry;
			}

			await Task.CompletedTask;
		}

		[TestMethod]
		public void CompactStoreClearResetsState()
		{
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 4));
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

			CompactPartitionStore compact = new CompactPartitionStore(StoreSettings(minEntries: 8));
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
				Assert.AreEqual(rf, cf, $"presence diverged for {Convert.ToHexString(key.ToByteArray())}");
				if (rf && cf)
				{
					CollectionAssert.AreEqual(rv.GetFirstRow(), cv.GetFirstRow(), "payload diverged");
					Assert.AreEqual(rv.IsFinalized, cv.IsFinalized, "finalized diverged");
					Assert.AreEqual(rv.LastLogWriteTimeUtc.Ticks, cv.LastLogWriteTimeUtc.Ticks, "creation time diverged");
				}
			}

			Assert.AreEqual(Materialize(reference).Count, Materialize(compact).Count, "enumerate produced a different number of records");
		}

		private static Dictionary<string, Tuple<byte[], bool, long>> Materialize(IPartitionRecordStore store)
		{
			Dictionary<string, Tuple<byte[], bool, long>> set = new Dictionary<string, Tuple<byte[], bool, long>>();
			foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in store.Enumerate())
			{
				set[Convert.ToHexString(key.ToByteArray())] = Tuple.Create(value.GetFirstRow(), value.IsFinalized, value.LastLogWriteTimeUtc.Ticks);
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

		[TestMethod]
		public void DeferredWritesDoNotFoldUntilMergeIfDue()
		{
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 8));

			for (int i = 0; i < 40; i++)
			{
				store.Upsert(MakeKey(i), new DataStorePartitionValue(MakeNonEmptyPayload(i), isFinalized: true), deferMerge: true);
			}

			Assert.AreEqual(0L, store.MergeCount, "a deferred write must not rebuild the snapshot");
			Assert.AreEqual(40, store.Count, "deferring the fold must not hide the writes");
			Assert.IsTrue(store.TryGetValue(MakeKey(7), out DataStorePartitionValue deferred));
			CollectionAssert.AreEqual(MakeNonEmptyPayload(7), deferred.GetFirstRow());

			store.MergeIfDue();

			Assert.AreEqual(1L, store.MergeCount, "MergeIfDue should pay the one fold the deferred writes owed");
			Assert.AreEqual(40, store.Count);
			for (int i = 0; i < 40; i++)
			{
				Assert.IsTrue(store.TryGetValue(MakeKey(i), out DataStorePartitionValue value), $"key {i} went missing across the deferred fold");
				CollectionAssert.AreEqual(MakeNonEmptyPayload(i), value.GetFirstRow(), $"payload wrong for key {i}");
			}
		}

		[TestMethod]
		public void MergeIfDueDoesNothingWhenNoFoldIsOwed()
		{
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 64));

			for (int i = 0; i < 4; i++)
			{
				store.Upsert(MakeKey(i), new DataStorePartitionValue(MakeNonEmptyPayload(i), isFinalized: true), deferMerge: true);
			}

			Assert.AreEqual(0L, store.MergeIfDue(), "nothing is due, so there is no accounting correction to report");
			Assert.AreEqual(0L, store.MergeCount);
			Assert.AreEqual(4, store.Count);
		}

		[TestMethod]
		public void DeferringSuppressesTheByteBudgetToo()
		{
			// Deferral is unconditional. Letting the byte budget fold inline would put a whole-partition rebuild back
			// under the caller's lock - the multi-second write stall the deferral exists to remove - and on a
			// large-record partition the budget binds BEFORE the entry cadence, so that would be the common path
			// rather than a corner. The pending set is bounded by the caller watching IsFoldDue instead.
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 1024, deltaBytesBudget: 4096));

			for (int i = 0; i < 40; i++)
			{
				store.Upsert(MakeKey(i), new DataStorePartitionValue(new byte[512], isFinalized: true), deferMerge: true);
			}

			Assert.AreEqual(0L, store.MergeCount, "a deferred write must not fold, not even when over the byte budget");
			Assert.IsTrue(store.IsFoldDue(), "the caller has to be able to see that it is time to fold");

			store.MergeIfDue();

			Assert.AreEqual(1L, store.MergeCount, "MergeIfDue folds on the byte budget alone");
			Assert.IsFalse(store.IsFoldDue(), "the fold should have brought the pending set back under its limits");
			Assert.AreEqual(40, store.Count);
		}

		[TestMethod]
		public void DisablingTheByteBudgetLeavesTheEntryCadenceInCharge()
		{
			// A deferring caller suppresses every fold trigger, so IsFoldDue is a replay's ONLY bound. If it tracked
			// bytes alone, turning the byte budget off would leave a replay accumulating without limit - which is
			// exactly the unbounded-memory case the budget was added to prevent.
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 16, maxEntries: 16, deltaBytesBudget: 0));

			for (int i = 0; i < 15; i++)
			{
				store.Upsert(MakeKey(i), new DataStorePartitionValue(MakeNonEmptyPayload(i), isFinalized: true), deferMerge: true);
			}
			Assert.IsFalse(store.IsFoldDue(), "still under the entry cadence");

			store.Upsert(MakeKey(15), new DataStorePartitionValue(MakeNonEmptyPayload(15), isFinalized: true), deferMerge: true);

			Assert.IsTrue(store.IsFoldDue(), "the entry cadence has to bound a deferred replay when the byte budget is off");
			Assert.AreEqual(0L, store.MergeCount, "and it still must not have folded inline");

			store.MergeIfDue();
			Assert.AreEqual(1L, store.MergeCount);
			Assert.AreEqual(16, store.Count);
		}

		[TestMethod]
		public void ByteBudgetFoldsLargeRecordsBeforeTheEntryCadence()
		{
			// A fold rewrites the whole payload buffer, so the entry cadence on its own folds a large-record partition
			// far more often per byte written than a small-record one. The budget is what bounds it by memory instead.
			CompactPartitionStore large = new CompactPartitionStore(StoreSettings(minEntries: 4096, maxEntries: 4096, deltaBytesBudget: 8192));
			for (int i = 0; i < 32; i++)
			{
				large.Upsert(MakeKey(i), new DataStorePartitionValue(new byte[1024], isFinalized: true));
			}
			Assert.IsTrue(large.MergeCount > 0, "32 KB of pending writes should have crossed an 8 KB budget");

			// the same number of writes of small records stays under the budget, so the entry cadence still rules
			CompactPartitionStore small = new CompactPartitionStore(StoreSettings(minEntries: 4096, maxEntries: 4096, deltaBytesBudget: 8192));
			for (int i = 0; i < 32; i++)
			{
				small.Upsert(MakeKey(i), new DataStorePartitionValue(new byte[8], isFinalized: true));
			}
			Assert.AreEqual(0L, small.MergeCount, "256 bytes of pending writes is nowhere near either limit");
		}

		[TestMethod]
		public void ByteBudgetCanBeDisabled()
		{
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 4096, maxEntries: 4096, deltaBytesBudget: 0));
			for (int i = 0; i < 64; i++)
			{
				store.Upsert(MakeKey(i), new DataStorePartitionValue(new byte[4096], isFinalized: true));
			}
			Assert.AreEqual(0L, store.MergeCount, "a budget of zero should leave the entry cadence in sole charge");
			Assert.IsFalse(store.IsFoldDue(), "64 writes is nowhere near the 4096 entry cadence");
		}

		[TestMethod]
		public void RepublishingAnIdenticalValueDoesNotCountAsAWrite()
		{
			// The keep-alive path republishes a record into the store on every touch even when it suppresses the
			// durable write. Counting those would let pure read traffic drive whole-partition rebuilds.
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 8));

			DateTime written = new DateTime(2026, 8, 31, 9, 50, 0, DateTimeKind.Utc);
			store.Upsert(MakeKey(1), new DataStorePartitionValue(MakeNonEmptyPayload(1), isFinalized: true, written));
			store.MergeIfDue();

			long mergesAfterFirstWrite = store.MergeCount;

			for (int i = 0; i < 200; i++)
			{
				// a fresh array every time, as the real caller has - the comparison has to be by content
				byte[] sameBytes = MakeNonEmptyPayload(1);
				Assert.AreEqual(0L, store.Upsert(MakeKey(1), new DataStorePartitionValue(sameBytes, isFinalized: true, written)), "republishing an identical value changes no bytes");
			}

			Assert.AreEqual(mergesAfterFirstWrite, store.MergeCount, "identical republishes must not push the fold cadence");
			Assert.AreEqual(1, store.Count);
			Assert.IsTrue(store.TryGetValue(MakeKey(1), out DataStorePartitionValue value));
			CollectionAssert.AreEqual(MakeNonEmptyPayload(1), value.GetFirstRow());
			Assert.IsTrue(value.IsFinalized);
			Assert.AreEqual(written, value.LastLogWriteTimeUtc);
		}

		[TestMethod]
		public void RepublishingWithADifferentFinalizedFlagStillApplies()
		{
			// The suppression is only ever about identical values. A put whose blobs have gone has to take an already
			// finalized record back to non-finalized, and that flag gates reads.
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 8));

			DateTime written = new DateTime(2026, 8, 31, 9, 50, 0, DateTimeKind.Utc);
			store.Upsert(MakeKey(2), new DataStorePartitionValue(MakeNonEmptyPayload(2), isFinalized: true, written));
			store.MergeIfDue();

			store.Upsert(MakeKey(2), new DataStorePartitionValue(MakeNonEmptyPayload(2), isFinalized: false, written));

			Assert.IsTrue(store.TryGetValue(MakeKey(2), out DataStorePartitionValue value));
			Assert.IsFalse(value.IsFinalized, "the caller's finalized flag has to win over an identical payload");

			// a differing durable write time is a real write too - it is the only keep-alive against the segment GC
			DateTime later = written.AddDays(8);
			store.Upsert(MakeKey(2), new DataStorePartitionValue(MakeNonEmptyPayload(2), isFinalized: false, later));
			Assert.IsTrue(store.TryGetValue(MakeKey(2), out DataStorePartitionValue refreshed));
			Assert.AreEqual(later, refreshed.LastLogWriteTimeUtc);
		}

		[TestMethod]
		public void IdenticalValueDetectionHandlesPayloadsStraddlingChunks()
		{
			// the in-place snapshot comparison walks the chunked payload buffer, so it has to stitch across boundaries
			CompactPartitionStore store = new CompactPartitionStore(StoreSettings(minEntries: 4), payloadChunkShift: 4);

			DateTime written = new DateTime(2026, 8, 31, 9, 50, 0, DateTimeKind.Utc);
			for (int i = 0; i < 16; i++)
			{
				store.Upsert(MakeKey(i), new DataStorePartitionValue(MakeLargePayload(i), isFinalized: true, written));
			}
			store.MergeIfDue();
			long mergesBefore = store.MergeCount;

			for (int i = 0; i < 16; i++)
			{
				Assert.AreEqual(0L, store.Upsert(MakeKey(i), new DataStorePartitionValue(MakeLargePayload(i), isFinalized: true, written)), $"identical republish of {i} was treated as a change");
			}
			Assert.AreEqual(mergesBefore, store.MergeCount);

			// a single differing byte anywhere must still register as a change
			byte[] altered = MakeLargePayload(3);
			altered[^1] ^= 0xFF;
			store.Upsert(MakeKey(3), new DataStorePartitionValue(altered, isFinalized: true, written));
			Assert.IsTrue(store.TryGetValue(MakeKey(3), out DataStorePartitionValue changed));
			CollectionAssert.AreEqual(altered, changed.GetFirstRow());
		}

		[TestMethod]
		public void DictionaryStoreAcceptsButIgnoresDeferMerge()
		{
			IPartitionRecordStore store = new DictionaryRecordStore();
			store.Upsert(MakeKey(1), new DataStorePartitionValue(MakeNonEmptyPayload(1), isFinalized: true), deferMerge: true);
			store.Remove(MakeKey(2), deferMerge: true);

			Assert.AreEqual(0L, store.MergeIfDue(), "a store with no snapshot never owes a fold");
			Assert.IsFalse(store.IsFoldDue(), "a store with no pending set has nothing to bound");
			Assert.AreEqual(0L, store.MergeCount);
			Assert.AreEqual(1, store.Count);
		}

		/// <summary>
		/// The store reads its fold limits live from configuration, so every construction needs a settings source.
		/// Defaults mirror <see cref="DataStoreSettings"/> so a test that does not care gets production behaviour.
		/// </summary>
		private static IOptionsMonitor<DataStoreSettings> StoreSettings(int minEntries = 4096, int maxEntries = 131072, long deltaBytesBudget = 512L * 1024 * 1024)
		{
			DataStoreSettings settings = new DataStoreSettings
			{
				PartitionMergeMinEntries = minEntries,
				PartitionMergeMaxEntries = maxEntries,
				PartitionMergeDeltaBytesBudget = deltaBytesBudget,
			};
			return Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == settings);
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

		private static byte[] MakeNonEmptyPayload(int index)
		{
			byte[] payload = MakePayload(index);
			return payload.Length != 0 ? payload : new byte[] { (byte)index };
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
