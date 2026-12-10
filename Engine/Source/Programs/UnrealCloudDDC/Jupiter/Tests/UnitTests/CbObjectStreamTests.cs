// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit
{
	[TestClass]
	public class CbObjectStreamTests
	{
		[TestMethod]
		public async Task ReadCBObjectStreamAsync()
		{
			string fileName = "CompactBinaryStreams/0000000009d835662da72197fe4de182.bulk";
			FileInfo fi = new FileInfo(fileName);
			await using FileStream fs = fi.OpenRead();
			await using DataStoreObjectStreamReader streamReader = new DataStoreObjectStreamReader(fs, 65536, new KeyspaceId("test"), TableType.Ref, "00", DataStoreSegmentId.Parse("0000000009d835662da72197fe4de182"));

			int countOfObjectsFound = 0;
			await foreach ((DataStorePartitionKey key, byte[] b) in streamReader.GetObjectBuffersAsync(CancellationToken.None))
			{
				Assert.AreNotEqual(IoHash.Zero, new IoHash(key.ToByteArray()));
				Assert.AreNotEqual(0, b.Length);

				countOfObjectsFound++;
			}

			Assert.AreEqual(7958, countOfObjectsFound);
		}

		[TestMethod]
		public async Task ReadCBObjectStream2Async()
		{
			string fileName = "CompactBinaryStreams/0000000009d835e72da725effe4de182.bulk";
			FileInfo fi = new FileInfo(fileName);
			await using FileStream fs = fi.OpenRead();
			await using DataStoreObjectStreamReader streamReader = new DataStoreObjectStreamReader(fs, 65536, new KeyspaceId("test"), TableType.Ref, "00", DataStoreSegmentId.Parse("0000000009d835e72da725effe4de182"));

			int countOfObjectsFound = 0;
			await foreach ((DataStorePartitionKey key, byte[] b) in streamReader.GetObjectBuffersAsync(CancellationToken.None))
			{
				Assert.AreNotEqual(IoHash.Zero, new IoHash(key.ToByteArray()));
				Assert.AreNotEqual(0, b.Length);

				countOfObjectsFound++;
			}

			Assert.AreEqual(48246, countOfObjectsFound);
		}

		[TestMethod]
		public async Task ReadCBObjectStream3Async()
		{
			string fileName = "CompactBinaryStreams/000000000a30937ce6483368488fd255.bulk";
			FileInfo fi = new FileInfo(fileName);
			await using FileStream fs = fi.OpenRead();
			await using DataStoreObjectStreamReader streamReader = new DataStoreObjectStreamReader(fs, 65536, new KeyspaceId("test"), TableType.Ref, "00", DataStoreSegmentId.Parse("000000000a30937ce6483368488fd255"));

			int countOfObjectsFound = 0;
			await foreach ((DataStorePartitionKey key, byte[] b) in streamReader.GetObjectBuffersAsync(CancellationToken.None))
			{
				Assert.AreNotEqual(IoHash.Zero, new IoHash(key.ToByteArray()));
				Assert.AreNotEqual(0, b.Length);

				countOfObjectsFound++;

				if (b.Length == 34)
				{
					DataStoreBlobRecord.Deserialize(b, out DataStoreBlobRecord record);
					Assert.AreNotEqual(IoHash.Zero, record.ContentId);
				}
				else if (b.Length == 24)
				{
					DataStoreCidRecord.Deserialize(b, out DataStoreCidRecord record);
					Assert.AreNotEqual(IoHash.Zero, record.Blob);
				}
				else
				{
					DataStoreRefRecord.Deserialize(b, out DataStoreRefRecord record);
					Assert.AreNotEqual(IoHash.Zero, record.BlobHash);
				}
			}

			Assert.AreEqual(87, countOfObjectsFound);
		}

		/// <summary>
		/// The batch size only changes how entries are grouped on the way from the parser to the consumer, so no batch
		/// size may change what comes out. 1 is the entry-at-a-time handover this replaced; the rest bracket the
		/// default, and include sizes that do and do not divide the entry count so both a full final batch and a
		/// partial one are covered. 64 does not divide 7958, so the default already leaves a partial batch. 4096 is
		/// above the in-flight ceiling the reader clamps to, so it covers the clamped path as well.
		/// </summary>
		[TestMethod]
		[DataRow(1)]
		[DataRow(2)]
		[DataRow(7)]
		[DataRow(64)]
		[DataRow(1024)]
		[DataRow(4096)]
		public async Task BatchSizeDoesNotChangeWhatIsReadAsync(int entryBatchSize)
		{
			const string FileName = "CompactBinaryStreams/0000000009d835662da72197fe4de182.bulk";
			DataStoreSegmentId segmentId = DataStoreSegmentId.Parse("0000000009d835662da72197fe4de182");

			List<(DataStorePartitionKey Key, byte[] Payload)> expected = await ReadAllAsync(FileName, segmentId, DataStoreObjectStreamReader.DefaultEntryBatchSize);
			List<(DataStorePartitionKey Key, byte[] Payload)> actual = await ReadAllAsync(FileName, segmentId, entryBatchSize);

			Assert.AreEqual(7958, expected.Count);
			Assert.AreEqual(expected.Count, actual.Count, $"batch size {entryBatchSize} changed how many entries were read");

			for (int i = 0; i < expected.Count; i++)
			{
				CollectionAssert.AreEqual(expected[i].Key.ToByteArray(), actual[i].Key.ToByteArray(), $"key {i} differs at batch size {entryBatchSize}");
				CollectionAssert.AreEqual(expected[i].Payload, actual[i].Payload, $"payload {i} differs at batch size {entryBatchSize}");
			}
		}

		/// <summary>
		/// A batch is only handed over once it is full, so a segment holding fewer entries than the batch size is read
		/// entirely out of the flush that happens when the segment ends. Nothing may be left behind in it.
		/// </summary>
		[TestMethod]
		public async Task SegmentSmallerThanOneBatchIsFullyReadAsync()
		{
			const string FileName = "CompactBinaryStreams/000000000a30937ce6483368488fd255.bulk";
			DataStoreSegmentId segmentId = DataStoreSegmentId.Parse("000000000a30937ce6483368488fd255");

			// 87 entries against a batch size an order of magnitude larger, so not one batch ever fills
			List<(DataStorePartitionKey Key, byte[] Payload)> entries = await ReadAllAsync(FileName, segmentId, entryBatchSize: 1024);

			Assert.AreEqual(87, entries.Count);
		}

		/// <summary>An empty log - header only, no entries - must complete without handing over an empty batch.</summary>
		[TestMethod]
		public async Task SegmentWithNoEntriesYieldsNothingAsync()
		{
			string path = Path.Combine(Path.GetTempPath(), $"jupiter-empty-segment-{Guid.NewGuid():N}.bulk");
			try
			{
				await using (FileStream write = new FileStream(path, FileMode.CreateNew, FileAccess.Write))
				{
					new CbObjectStreamHeader().WriteToStream(write);
				}

				List<(DataStorePartitionKey Key, byte[] Payload)> entries = await ReadAllAsync(path, DataStoreSegmentId.Zero, entryBatchSize: 64);

				Assert.AreEqual(0, entries.Count);
			}
			finally
			{
				File.Delete(path);
			}
		}

		/// <summary>
		/// Abandoning the enumeration part way through must not hang. The parser parks on a full channel once the
		/// consumer stops draining it, and is released by the cancellation the enumerator's dispose raises.
		///
		/// Bounded by a watchdog rather than by a token: the hang this guards against would be inside the reader's own
		/// `await parseTask`, which is what cancelling the linked source is supposed to release, so a cancellation
		/// token passed in from here would be waiting on the very mechanism that has failed. Without the watchdog a
		/// regression turns this test into an unbounded hang instead of a failure.
		/// </summary>
		[TestMethod]
		public async Task AbandoningTheReadPartWayThroughDoesNotHangAsync()
		{
			Task<int> abandonedRead = Task.Run(async () =>
			{
				FileInfo fi = new FileInfo("CompactBinaryStreams/0000000009d835e72da725effe4de182.bulk");
				await using FileStream fs = fi.OpenRead();
				await using DataStoreObjectStreamReader streamReader = new DataStoreObjectStreamReader(fs, 65536, new KeyspaceId("test"), TableType.Ref, "00", DataStoreSegmentId.Parse("0000000009d835e72da725effe4de182"), entryBatchSize: 64);

				int read = 0;
				await foreach ((DataStorePartitionKey _, byte[] _) in streamReader.GetObjectBuffersAsync(CancellationToken.None))
				{
					// far short of the 48246 entries this segment holds
					if (++read == 100)
					{
						break;
					}
				}

				return read;
			});

			Task finished = await Task.WhenAny(abandonedRead, Task.Delay(TimeSpan.FromSeconds(30.0)));

			Assert.AreSame(abandonedRead, finished, "abandoning the read did not release the parser within 30s - this is the hang the test exists to catch");
			Assert.AreEqual(100, await abandonedRead);
		}

		/// <summary>
		/// Walking away while the parser is flushing its final partial batch must not hang either. The channel is
		/// routinely full at end of segment, so a flush that cannot be cancelled parks with nobody left to drain it -
		/// and the consumer is waiting on that same parser inside its own dispose.
		///
		/// Tuned to park the parser in that flush specifically: a batch size at the in-flight ceiling gives a one batch
		/// channel, and 7958 entries is seven full batches plus a partial, so a consumer that stops after six leaves
		/// the seventh in a full channel with the parser at end of stream holding the partial.
		/// <see cref="AbandoningTheReadPartWayThroughDoesNotHangAsync"/> cannot reach this: abandoning early parks the
		/// parser in the ordinary full-batch write, which was always cancellable.
		///
		/// The consumer waits for the parser to actually reach end of stream rather than sleeping for a plausible
		/// interval, and fails if it never does. A fixed sleep would let a loaded machine abandon while the parser was
		/// still mid-parse, which passes while covering nothing the sibling test does not - a silent gap in exactly
		/// the test that is supposed to catch this deadlock.
		/// </summary>
		[TestMethod]
		public async Task AbandoningTheReadWhileTheFinalBatchFlushesDoesNotHangAsync()
		{
			const int EntryBatchSize = 1024;
			const int EntriesToRead = 6 * EntryBatchSize;

			// The parser signals end of stream through the stream it is reading, so the consumer waits on the parser's
			// own progress instead of on the clock.
			await using EndOfStreamSignallingFileStream fs = new EndOfStreamSignallingFileStream("CompactBinaryStreams/0000000009d835662da72197fe4de182.bulk");
			bool reachedEndOfStream = false;

			Task<int> abandonedRead = Task.Run(async () =>
			{
				await using DataStoreObjectStreamReader streamReader = new DataStoreObjectStreamReader(fs, 65536, new KeyspaceId("test"), TableType.Ref, "00", DataStoreSegmentId.Parse("0000000009d835662da72197fe4de182"), EntryBatchSize);

				int read = 0;
				await foreach ((DataStorePartitionKey _, byte[] _) in streamReader.GetObjectBuffersAsync(CancellationToken.None))
				{
					if (++read == EntriesToRead)
					{
						// The parser can reach the end without the consumer reading again: the seventh batch is already
						// in the channel and the trailing 790 entries only ever fill the partial batch, so nothing it
						// does from here needs room. Once it is there, the only work left before the flush is decoding
						// those entries, which does not block.
						reachedEndOfStream = await fs.WaitForEndOfStreamAsync(TimeSpan.FromSeconds(10.0));
						await Task.Delay(100);
						break;
					}
				}

				return read;
			});

			Task finished = await Task.WhenAny(abandonedRead, Task.Delay(TimeSpan.FromSeconds(30.0)));

			Assert.AreSame(abandonedRead, finished, "the parser was left parked in its end-of-segment flush with nobody draining the channel");
			Assert.AreEqual(EntriesToRead, await abandonedRead);
			Assert.IsTrue(reachedEndOfStream, "the parser never reached end of stream, so it was not abandoned in the final flush and this test proved nothing");
		}

		/// <summary>
		/// Reports when the reader's parser has read the last byte of the segment, so a test can wait for that instead
		/// of guessing at a duration. Overriding the stream is what keeps this out of the shipping reader, which has no
		/// reason to expose its progress.
		/// </summary>
		private sealed class EndOfStreamSignallingFileStream : FileStream
		{
			private readonly TaskCompletionSource _endOfStream = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public EndOfStreamSignallingFileStream(string path)
				: base(path, FileMode.Open, FileAccess.Read, FileShare.Read, 1, FileOptions.Asynchronous | FileOptions.SequentialScan)
			{
			}

			public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
			{
				int read = await base.ReadAsync(buffer, cancellationToken);
				if (read == 0)
				{
					_endOfStream.TrySetResult();
				}

				return read;
			}

			public async Task<bool> WaitForEndOfStreamAsync(TimeSpan timeout)
			{
				Task finished = await Task.WhenAny(_endOfStream.Task, Task.Delay(timeout));
				return ReferenceEquals(finished, _endOfStream.Task);
			}
		}

		private static async Task<List<(DataStorePartitionKey Key, byte[] Payload)>> ReadAllAsync(string fileName, DataStoreSegmentId segmentId, int entryBatchSize)
		{
			FileInfo fi = new FileInfo(fileName);
			await using FileStream fs = fi.OpenRead();
			await using DataStoreObjectStreamReader streamReader = new DataStoreObjectStreamReader(fs, 65536, new KeyspaceId("test"), TableType.Ref, "00", segmentId, entryBatchSize);

			List<(DataStorePartitionKey, byte[])> entries = new List<(DataStorePartitionKey, byte[])>();
			await foreach ((DataStorePartitionKey key, byte[] payload) in streamReader.GetObjectBuffersAsync(CancellationToken.None))
			{
				entries.Add((key, payload));
			}

			return entries;
		}

		[TestMethod]
		public void HeaderRoundTripsThroughAStream()
		{
			using MemoryStream ms = new MemoryStream();
			new CbObjectStreamHeader().WriteToStream(ms);

			// the header is what every segment read starts with, so its size is also the offset of the first entry
			Assert.AreEqual(16, ms.Length, "header size changed - segment layout is not backwards compatible");

			ms.Position = 0;
			CbObjectStreamHeader header = CbObjectStreamHeader.ReadHeader(ms);

			Assert.AreEqual(2u, header.Version);
			Assert.AreEqual(0xb7756362u, header.Magic);
			Assert.AreEqual(16, ms.Position, "reading the header left the stream somewhere other than the first entry");
		}

		[TestMethod]
		public void HeaderWithWrongMagicIsRejected()
		{
			using MemoryStream ms = new MemoryStream(new byte[16]);

			Assert.ThrowsExactly<InvalidStreamException>(() => CbObjectStreamHeader.ReadHeader(ms));
		}

		[TestMethod]
		public void TruncatedHeaderStopsTheRead()
		{
			// a segment whose header is only partly on disk must not be read as if it were valid
			using MemoryStream full = new MemoryStream();
			new CbObjectStreamHeader().WriteToStream(full);

			for (int length = 0; length < 16; length++)
			{
				using MemoryStream truncated = new MemoryStream(full.ToArray()[..length]);
				Assert.ThrowsExactly<EndOfStreamException>(() => CbObjectStreamHeader.ReadHeader(truncated), $"a {length} byte header was accepted");
			}
		}
	}

	/// <summary>Exercises bounded reads, ownership and changes between stat and read on a real temporary file.</summary>
	[TestClass]
	public class SmallSegmentStreamTests
	{
		private const int BufferSize = 128 * 1024;

		[TestMethod]
		[DataRow(BufferSize - 1)]
		[DataRow(BufferSize)]
		[DataRow(BufferSize + 1)]
		public async Task ThresholdPreservesEveryRecordAsync(int segmentLength)
		{
			byte[] data = MakeSegment(32000, 32000, 32000, segmentLength - 16 - 5 * 24 - 96000, 0);
			Assert.AreEqual(segmentLength, data.Length);
			await using TestSegmentStream stream = new TestSegmentStream(data);
			List<(DataStorePartitionKey Key, byte[] Payload)> entries = await ReadAsync(stream);
			Assert.AreEqual(5, entries.Count);
			AssertEntries(entries, 32000, 32000, 32000, segmentLength - 16 - 5 * 24 - 96000, 0);
		}

		[TestMethod]
		public async Task SmallSegmentHandlesShortReadsAsync()
		{
			await using TestSegmentStream stream = new TestSegmentStream(MakeSegment(3, 71, 0)) { MaxReadSize = 7 };
			AssertEntries(await ReadAsync(stream), 3, 71, 0);
		}

		[TestMethod]
		[DataRow(0)]
		[DataRow(1)]
		[DataRow(15)]
		public async Task ShortHeaderRetainsEndOfStreamExceptionAsync(int length)
		{
			await using TestSegmentStream stream = new TestSegmentStream(MakeSegment()[..length]);
			await Assert.ThrowsExactlyAsync<EndOfStreamException>(() => ReadAsync(stream));
		}

		[TestMethod]
		[DataRow(0)]
		[DataRow(4)]
		public async Task BadMagicOrVersionRemainsInvalidAsync(int offset)
		{
			byte[] data = MakeSegment(3);
			data[offset] ^= 0xff;
			await using TestSegmentStream stream = new TestSegmentStream(data);
			await Assert.ThrowsExactlyAsync<InvalidStreamException>(() => ReadAsync(stream));
		}

		[TestMethod]
		public async Task ReservedHeaderBytesAreStillIgnoredAsync()
		{
			byte[] data = MakeSegment(3, 0);
			data.AsSpan(8, 8).Fill(0xff);
			await using TestSegmentStream stream = new TestSegmentStream(data);
			AssertEntries(await ReadAsync(stream), 3, 0);
		}

		// These are characterization tests: the streaming reader drops an incomplete last record without reporting
		// corruption. The optimization must not silently change the skip count used to accept a partition rebuild.
		[TestMethod]
		[DataRow(1)]
		[DataRow(20)]
		[DataRow(23)]
		[DataRow(24)]
		[DataRow(25)]
		[DataRow(40)]
		public async Task IncompleteTailRetainsCompletePrefixAsync(int tailBytes)
		{
			byte[] data = MakeSegment(3, 64);
			await using TestSegmentStream stream = new TestSegmentStream(data[..(16 + 24 + 3 + tailBytes)]);
			AssertEntries(await ReadAsync(stream), 3);
		}

		[TestMethod]
		[DataRow(-1)]
		[DataRow(Int32.MinValue)]
		[DataRow(Int32.MaxValue)]
		public async Task InvalidLengthRetainsCompletePrefixBeforeThrowingAsync(int length)
		{
			byte[] data = MakeSegment(3, 3);
			System.Buffers.Binary.BinaryPrimitives.WriteInt32LittleEndian(data.AsSpan(16 + 24 + 3 + 20), length);
			await using TestSegmentStream stream = new TestSegmentStream(data);
			await using DataStoreObjectStreamReader reader = CreateReader(stream);
			List<(DataStorePartitionKey Key, byte[] Payload)> entries = new List<(DataStorePartitionKey, byte[])>();
			await Assert.ThrowsExactlyAsync<InvalidStreamException>(async () =>
			{
				await foreach ((DataStorePartitionKey key, byte[] payload) in reader.GetObjectBuffersAsync(CancellationToken.None))
				{
					entries.Add((key, payload));
				}
			});
			AssertEntries(entries, 3);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task AppendBeforeReadReplaysEachEntryOnceAsync(bool growsBeyondLimit)
		{
			byte[] original = MakeSegment(3);
			int[] sizes = growsBeyondLimit ? new[] { 3, 40000, 40000, 40000, 40000, 0 } : new[] { 3, 13, 0 };
			byte[] complete = MakeSegment(sizes);
			await using TestSegmentStream stream = new TestSegmentStream(original);
			stream.BeforeFirstRead = file =>
			{
				file.Position = original.Length;
				file.Write(complete.AsSpan(original.Length));
				file.Position = 0;
			};
			AssertEntries(await ReadAsync(stream), sizes);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task TruncationBeforeReadUsesStreamingBehaviorAsync(bool truncatesHeader)
		{
			await using TestSegmentStream stream = new TestSegmentStream(MakeSegment(3, 100));
			stream.BeforeFirstRead = file => file.SetLength(truncatesHeader ? 8 : 16 + 24 + 3);
			if (truncatesHeader)
			{
				await Assert.ThrowsExactlyAsync<EndOfStreamException>(() => ReadAsync(stream));
			}
			else
			{
				AssertEntries(await ReadAsync(stream), 3);
			}
		}

		[TestMethod]
		public async Task ReadFromCurrentPositionPreservesEmbeddedSegmentAsync()
		{
			byte[] segment = MakeSegment(3, 0);
			byte[] data = new byte[7 + segment.Length];
			segment.CopyTo(data, 7);
			await using TestSegmentStream stream = new TestSegmentStream(data);
			stream.Position = 7;
			AssertEntries(await ReadAsync(stream), 3, 0);
		}

		[TestMethod]
		public async Task CancellationBeforeReadIsObservedAsync()
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			await cancellation.CancelAsync();
			await using TestSegmentStream stream = new TestSegmentStream(MakeSegment());
			await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => ReadAsync(stream, cancellation.Token));
		}

		[TestMethod]
		public async Task CancellationDuringReadIsObservedAsync()
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			await using TestSegmentStream stream = new TestSegmentStream(MakeSegment(3));
			stream.BeforeFirstRead = _ => cancellation.Cancel();
			await Assert.ThrowsAsync<OperationCanceledException>(() => ReadAsync(stream, cancellation.Token));
		}

		[TestMethod]
		public async Task CancellationBetweenEntriesIsObservedAsync()
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			await using TestSegmentStream stream = new TestSegmentStream(MakeSegment(3, 3, 0));
			await using DataStoreObjectStreamReader reader = CreateReader(stream);
			await using IAsyncEnumerator<(DataStorePartitionKey Key, byte[] Payload)> entries = reader.GetObjectBuffersAsync(cancellation.Token).GetAsyncEnumerator();
			Assert.IsTrue(await entries.MoveNextAsync());
			await cancellation.CancelAsync();
			await Assert.ThrowsExactlyAsync<OperationCanceledException>(async () => await entries.MoveNextAsync());
		}

		[TestMethod]
		[Timeout(30000)]
		[DataRow(false)]
		[DataRow(true)]
		public async Task ReturnedEntriesOwnTheirBytesAfterDisposalAsync(bool abandon)
		{
			List<(DataStorePartitionKey Key, byte[] Payload)> retained = new List<(DataStorePartitionKey, byte[])>();
			await using (TestSegmentStream stream = new TestSegmentStream(MakeSegment(32, 32, 0)))
			await using (DataStoreObjectStreamReader reader = CreateReader(stream))
			{
				await foreach ((DataStorePartitionKey key, byte[] payload) in reader.GetObjectBuffersAsync(CancellationToken.None))
				{
					retained.Add((key, payload));
					if (abandon)
					{
						break;
					}
				}
			}

			// Reuse the pool bucket and overwrite a subsequent segment; retained keys and payloads must survive.
			byte[] replacement = MakeSegment(32, 32, 0);
			replacement.AsSpan(16).Fill(0xff);
			for (int i = 0; i < 3; i++)
			{
				using System.Buffers.IMemoryOwner<byte> owner = System.Buffers.MemoryPool<byte>.Shared.Rent(replacement.Length);
				owner.Memory.Span.Fill(0xff);
			}
			AssertEntries(retained, abandon ? new[] { 32 } : new[] { 32, 32, 0 });
		}

		private static DataStoreObjectStreamReader CreateReader(FileStream stream)
		{
			return new DataStoreObjectStreamReader(stream, BufferSize, new KeyspaceId("test"), TableType.Blob, "00", DataStoreSegmentId.Zero);
		}

		private static async Task<List<(DataStorePartitionKey Key, byte[] Payload)>> ReadAsync(FileStream stream, CancellationToken cancellationToken = default)
		{
			await using DataStoreObjectStreamReader reader = CreateReader(stream);
			List<(DataStorePartitionKey Key, byte[] Payload)> entries = new List<(DataStorePartitionKey, byte[])>();
			await foreach ((DataStorePartitionKey key, byte[] payload) in reader.GetObjectBuffersAsync(cancellationToken))
			{
				entries.Add((key, payload));
			}
			return entries;
		}

		private static byte[] MakeSegment(params int[] payloadSizes)
		{
			using MemoryStream stream = new MemoryStream();
			new CbObjectStreamHeader().WriteToStream(stream);
			using BinaryWriter writer = new BinaryWriter(stream);
			for (int i = 0; i < payloadSizes.Length; i++)
			{
				byte[] key = new byte[20];
				key.AsSpan().Fill((byte)(i + 1));
				writer.Write(key);
				writer.Write(payloadSizes[i]);
				byte[] payload = new byte[payloadSizes[i]];
				payload.AsSpan().Fill((byte)(i + 11));
				writer.Write(payload);
			}
			return stream.ToArray();
		}

		private static void AssertEntries(List<(DataStorePartitionKey Key, byte[] Payload)> entries, params int[] payloadSizes)
		{
			Assert.AreEqual(payloadSizes.Length, entries.Count);
			for (int i = 0; i < entries.Count; i++)
			{
				byte[] key = new byte[20];
				key.AsSpan().Fill((byte)(i + 1));
				Assert.AreEqual(new DataStorePartitionKey(key), entries[i].Key);
				byte[] payload = new byte[payloadSizes[i]];
				payload.AsSpan().Fill((byte)(i + 11));
				CollectionAssert.AreEqual(payload, entries[i].Payload);
			}
		}

		/// <summary>Mutates the real file at a deterministic point between the length hint and the first read.</summary>
		private sealed class TestSegmentStream : FileStream
		{
			public Action<FileStream>? BeforeFirstRead { get; set; }
			public int MaxReadSize { get; set; } = Int32.MaxValue;

			public TestSegmentStream(byte[] data)
				: base(Path.Combine(Path.GetTempPath(), $"jupiter-direct-{Guid.NewGuid():N}.bulk"), FileMode.CreateNew,
					FileAccess.ReadWrite, FileShare.ReadWrite, 1, FileOptions.Asynchronous | FileOptions.DeleteOnClose)
			{
				Write(data);
				Position = 0;
			}

			public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
			{
				Action<FileStream>? beforeRead = BeforeFirstRead;
				BeforeFirstRead = null;
				beforeRead?.Invoke(this);
				return base.ReadAsync(buffer[..Math.Min(buffer.Length, MaxReadSize)], cancellationToken);
			}
		}
	}
}
