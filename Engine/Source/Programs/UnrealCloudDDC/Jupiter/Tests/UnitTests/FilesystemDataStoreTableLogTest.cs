// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit
{
	/// <summary>
	/// Covers filesystem segment ordering, resume points, and native Ref replay through the partition.
	/// Physical records use last-write order; native Ref records retain their mutation ordering.
	/// </summary>
	[TestClass]
	public class FilesystemDataStoreTableLogTest
	{
		private string _rootDir = null!;

		[TestInitialize]
		public void Setup()
		{
			_rootDir = Directory.CreateTempSubdirectory("jupiter-tablelog-").FullName;
		}

		[TestCleanup]
		public void Cleanup()
		{
			try
			{
				Directory.Delete(_rootDir, recursive: true);
			}
			catch (Exception e) when (e is IOException or UnauthorizedAccessException)
			{
				// a leftover temp directory is not worth failing a test over - and a still locked or read only file in
				// there surfaces as UnauthorizedAccessException, which does not derive from IOException
			}
		}

		[TestMethod]
		public async Task SegmentsAreReplayedOldestFirstAsync()
		{
			using FilesystemDataStoreTableLog log = CreateLog();

			DataStoreSegmentId first = await WriteSegmentAsync(log, (MakeKey(0), MakePayload(0)));
			DataStoreSegmentId second = await WriteSegmentAsync(log, (MakeKey(1), MakePayload(1)));
			DataStoreSegmentId third = await WriteSegmentAsync(log, (MakeKey(2), MakePayload(2)));

			// Segment ids carry a per-process serial that is incremented on every id, so ids minted inside the same
			// second are distinct rather than collapsing into one segment file, and they still compare in the order they
			// were created. Both halves are what every test in this file relies on, so assert them outright.
			Assert.AreEqual(3, new HashSet<DataStoreSegmentId> { first, second, third }.Count, "segments written back to back must still get distinct ids");
			Assert.IsTrue(first.CompareTo(second) < 0, "segment ids must sort in the order they were created");
			Assert.IsTrue(second.CompareTo(third) < 0, "segment ids must sort in the order they were created");

			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log);

			Assert.AreEqual(3, entries.Count);
			Assert.AreEqual(first, entries[0].Segment, "the oldest segment must be replayed first");
			Assert.AreEqual(second, entries[1].Segment);
			Assert.AreEqual(third, entries[2].Segment, "the newest segment must be replayed last");
		}

		[TestMethod]
		[DataRow(0)]
		[DataRow(1)]
		[DataRow(2)]
		[DataRow(3)]
		public async Task NativeMutationOrderSurvivesFilesystemReplayAsync(int engine)
		{
			using FilesystemDataStoreTableLog log = CreateLog();
			DataStorePartitionKey key = MakeKey(0);
			DateTime freshness = new(2026, 1, 1, 0, 0, 0, DateTimeKind.Utc);
			DataStoreRefRecord older = new() { Blob = new byte[] { 1 }, BlobHash = BlobId.FromBlob(new byte[] { 1 }).AsIoHash(),
				Metadata = new(new EpicGames.Serialization.CbObjectId(new byte[12] { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 }), freshness.Ticks, false, true) };
			DataStoreRefRecord newer = new() { Blob = new byte[] { 2 }, BlobHash = BlobId.FromBlob(new byte[] { 2 }).AsIoHash(),
				Metadata = new(new EpicGames.Serialization.CbObjectId(new byte[12] { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2 }), freshness.Ticks, false, true) };
			DataStoreSegmentId first = new(0, 1, 1, 1);
			DataStoreSegmentId second = new(0, 2, 1, 1);
			DataStorePartitionKey secondKey = MakeKey(1);
			Assert.IsTrue(await log.WriteStagedSegmentAsync(first, StagedEntriesAsync((key, DataStoreRefRecord.Serialize(newer))), default));
			Assert.IsTrue(await log.WriteStagedSegmentAsync(second, StagedEntriesAsync((key, DataStoreRefRecord.Serialize(older)),
				(secondKey, DataStoreRefRecord.Serialize(older))), default));
			DataStoreSettings settings = new()
			{
				CompactPartitionsEnabled = engine != 0,
				BlockPartitions = new() { Enabled = engine >= 2, PayloadPaging = new() { Enabled = engine == 3, RootDir = Path.Combine(_rootDir, "pages") } },
			};
			ServiceCollection services = new();
			services.AddLogging();
			services.AddSingleton(Mock.Of<IOptionsMonitor<DataStoreSettings>>(o => o.CurrentValue == settings));
			services.Configure<BufferedPayloadOptions>(o => o.FilesystemTempPayloadRoot = Path.Combine(_rootDir, "temp"));
			services.AddSingleton<BlockPayloadStorage>();
			services.AddSingleton(TracerProvider.Default.GetTracer("filesystem-replay"));
			services.AddSingleton(Mock.Of<IDataStoreTableLogService>(l => l.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>()) == log));
			await using ServiceProvider provider = services.BuildServiceProvider();
			using DataStoreTablePartition<DataStoreRefRecord> partition = new(provider, log.Keyspace, log.Type, log.Prefix, settings.CompactPartitionsEnabled);
			DataStorePartitionValue value = (await partition.ReadWithoutRefreshAsync(key, default))!.Value;
			value.AsObject(out DataStoreRefRecord actual);
			Assert.AreEqual(newer.Metadata, actual.Metadata);
			CollectionAssert.AreEqual(newer.Blob, actual.Blob);
			Assert.AreEqual(first.AsTimeOffset().UtcDateTime, value.LastLogWriteTimeUtc);
			Assert.IsFalse(partition.IsDegraded, "Both segments must be replayed successfully.");
			Assert.IsNotNull(await partition.ReadWithoutRefreshAsync(secondKey, default), "The older-mutation segment must be consumed.");
		}

		[TestMethod]
		public async Task NewestValueForAKeyWinsAsync()
		{
			using FilesystemDataStoreTableLog log = CreateLog();

			DataStorePartitionKey key = MakeKey(0);
			await WriteSegmentAsync(log, (key, MakePayload(1)));
			await WriteSegmentAsync(log, (key, MakePayload(2)));
			await WriteSegmentAsync(log, (key, MakePayload(3)));

			// replay the log the way a partition does - overwrite unconditionally, last one applied wins
			Dictionary<DataStorePartitionKey, byte[]> resident = await ReplayAsync(log);

			Assert.AreEqual(1, resident.Count);
			CollectionAssert.AreEqual(MakePayload(3), resident[key], "the newest write for the key must be the resident one");
		}

		[TestMethod]
		public async Task DeleteInNewerSegmentIsNotResurrectedAsync()
		{
			using FilesystemDataStoreTableLog log = CreateLog();

			DataStorePartitionKey deletedKey = MakeKey(0);
			DataStorePartitionKey survivingKey = MakeKey(1);

			await WriteSegmentAsync(log, (deletedKey, MakePayload(1)), (survivingKey, MakePayload(2)));
			// a tombstone is an entry with an empty payload
			await WriteSegmentAsync(log, (deletedKey, Array.Empty<byte>()));

			Dictionary<DataStorePartitionKey, byte[]> resident = await ReplayAsync(log);

			Assert.IsFalse(resident.ContainsKey(deletedKey), "the delete was undone by the older write for the same key");
			Assert.IsTrue(resident.ContainsKey(survivingKey));
		}

		[TestMethod]
		public async Task DeleteAsTheLastEntryOfASegmentIsReplayedAsync()
		{
			// A tombstone is exactly the minimum entry size, so a delete written as the last entry of a segment used to
			// be left behind in the reader's partial-read buffer and never yielded at all.
			using FilesystemDataStoreTableLog log = CreateLog();

			DataStorePartitionKey deletedKey = MakeKey(0);
			await WriteSegmentAsync(log, (deletedKey, MakePayload(1)), (MakeKey(1), MakePayload(2)));
			await WriteSegmentAsync(log, (MakeKey(2), MakePayload(3)), (deletedKey, Array.Empty<byte>()));

			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log);
			Assert.AreEqual(4, entries.Count, "the trailing tombstone was dropped by the reader");
			Assert.AreEqual(0, entries[3].Payload.Length, "the last entry replayed should be the tombstone");

			Dictionary<DataStorePartitionKey, byte[]> resident = await ReplayAsync(log);
			Assert.IsFalse(resident.ContainsKey(deletedKey));
		}

		[TestMethod]
		public async Task SegmentWithFarMoreEntriesThanTheReadPipelineHoldsIsReplayedInFullAsync()
		{
			// The reader hands entries to its consumer through a bounded channel, so a segment holding many times the
			// channel's capacity only survives if the producer blocks and resumes correctly. Payload sizes are varied
			// so entries also straddle the read buffer boundaries while that is happening.
			const int EntryCount = 5000;

			using FilesystemDataStoreTableLog log = CreateLog();

			(DataStorePartitionKey Key, byte[] Payload)[] written = new (DataStorePartitionKey, byte[])[EntryCount];
			for (int i = 0; i < EntryCount; i++)
			{
				written[i] = (MakeKey(i), MakePayload(i));
			}

			await WriteSegmentAsync(log, written);

			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log);

			Assert.AreEqual(EntryCount, entries.Count, "the replay lost entries somewhere in the read pipeline");
			for (int i = 0; i < EntryCount; i++)
			{
				Assert.AreEqual(written[i].Key, entries[i].Key, $"entry {i} came back out of order");
				CollectionAssert.AreEqual(written[i].Payload, entries[i].Payload, $"payload {i} did not survive the round trip");
			}
		}

		[TestMethod]
		[Timeout(60000)]
		public async Task AbandoningAReplayPartWayThroughDoesNotHangAsync()
		{
			// The consumer stopping early is normal - it is how the partition reacts to cancellation. The reader's
			// producer must be released rather than left parked on a channel nobody is draining, so this test is
			// really asserting that the enumeration can be disposed without deadlocking.
			const int EntryCount = 5000;

			using FilesystemDataStoreTableLog log = CreateLog();

			(DataStorePartitionKey Key, byte[] Payload)[] written = new (DataStorePartitionKey, byte[])[EntryCount];
			for (int i = 0; i < EntryCount; i++)
			{
				written[i] = (MakeKey(i), MakePayload(i));
			}
			await WriteSegmentAsync(log, written);

			// stop well inside the segment, and while the producer is still busy filling the channel behind us
			int read = 0;
			await foreach ((DataStoreSegmentId _, DataStorePartitionKey _, byte[] _) in log.GetEntriesAsync())
			{
				if (++read == 10)
				{
					break;
				}
			}

			Assert.AreEqual(10, read);

			// and the log is still usable afterwards - an abandoned read must not leave the segment locked or the
			// reader's state poisoned for the next replay
			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log);
			Assert.AreEqual(EntryCount, entries.Count, "a later full replay was affected by the abandoned one");
		}

		[TestMethod]
		[Timeout(60000)]
		public async Task CancellingAReplayStopsItWithoutHangingAsync()
		{
			const int EntryCount = 5000;

			using FilesystemDataStoreTableLog log = CreateLog();

			(DataStorePartitionKey Key, byte[] Payload)[] written = new (DataStorePartitionKey, byte[])[EntryCount];
			for (int i = 0; i < EntryCount; i++)
			{
				written[i] = (MakeKey(i), MakePayload(i));
			}
			await WriteSegmentAsync(log, written);

			using CancellationTokenSource cts = new CancellationTokenSource();
			int read = 0;
			try
			{
				await foreach ((DataStoreSegmentId _, DataStorePartitionKey _, byte[] _) in log.GetEntriesAsync(cancellationToken: cts.Token))
				{
					if (++read == 10)
					{
						await cts.CancelAsync();
					}
				}
			}
			catch (OperationCanceledException)
			{
				// cancelling mid-enumeration is allowed to surface either way, what matters is that it terminates
			}

			Assert.IsTrue(read >= 10, "the enumeration stopped before the cancellation point");
			Assert.IsTrue(read < EntryCount, "cancelling did not stop the replay");
		}

		[TestMethod]
		public async Task EntriesLargerThanTheReadBufferRoundTripAsync()
		{
			// MaxObjectSize payloads are the case most likely to straddle the reader's buffer boundaries and land in
			// its saved-bytes path, which the channel rework had to keep intact.
			using FilesystemDataStoreTableLog log = CreateLog();

			(DataStorePartitionKey Key, byte[] Payload)[] written = new (DataStorePartitionKey, byte[])[40];
			for (int i = 0; i < written.Length; i++)
			{
				byte[] payload = new byte[FilesystemDataStoreTableLog.MaxObjectSize - 24];
				new Random(9000 + i).NextBytes(payload);
				written[i] = (MakeKey(i), payload);
			}

			await WriteSegmentAsync(log, written);

			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log);

			Assert.AreEqual(written.Length, entries.Count);
			for (int i = 0; i < written.Length; i++)
			{
				CollectionAssert.AreEqual(written[i].Payload, entries[i].Payload, $"large payload {i} did not survive the round trip");
			}
		}

		[TestMethod]
		public async Task IncrementalReplayCoversTheStartSegmentAndEverythingNewerAsync()
		{
			using FilesystemDataStoreTableLog log = CreateLog();

			await WriteSegmentAsync(log, (MakeKey(0), MakePayload(0)));
			DataStoreSegmentId second = await WriteSegmentAsync(log, (MakeKey(1), MakePayload(1)));
			DataStoreSegmentId third = await WriteSegmentAsync(log, (MakeKey(2), MakePayload(2)));

			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log, startSegment: second);

			// the start segment is replayed again (applying an entry twice is idempotent) along with everything newer
			Assert.AreEqual(2, entries.Count);
			Assert.AreEqual(second, entries[0].Segment);
			Assert.AreEqual(third, entries[1].Segment);
		}

		[TestMethod]
		public async Task IncrementalReplayFromACollectedSegmentReplaysEverythingAsync()
		{
			// Garbage collection removes the oldest segments first, which is exactly where an incremental hydration
			// resumes from. If the start segment cannot be found we have no idea what has already been applied, so the
			// only safe answer is to replay the whole log rather than yield nothing.
			using FilesystemDataStoreTableLog log = CreateLog();

			DataStoreSegmentId collected = await WriteSegmentAsync(log, (MakeKey(0), MakePayload(0)));
			DataStoreSegmentId second = await WriteSegmentAsync(log, (MakeKey(1), MakePayload(1)));
			DataStoreSegmentId third = await WriteSegmentAsync(log, (MakeKey(2), MakePayload(2)));

			string collectedPath = Path.Combine(log.GetStateDirectory().FullName, collected + ".bulk");
			// File.Delete is happy to do nothing for a path that does not exist, which would leave this test asserting
			// against a precondition that never held
			Assert.IsTrue(File.Exists(collectedPath), $"no segment file at {collectedPath} - the on disk naming has changed and this test is no longer deleting a segment");
			File.Delete(collectedPath);

			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log, startSegment: collected);

			Assert.AreEqual(2, entries.Count, "a collected start segment must not silently swallow the whole replay");
			Assert.AreEqual(second, entries[0].Segment);
			Assert.AreEqual(third, entries[1].Segment);
		}

		[TestMethod]
		public async Task IncrementalReplayFromAnUnknownSegmentReplaysEverythingAsync()
		{
			using FilesystemDataStoreTableLog log = CreateLog();

			DataStoreSegmentId unknown = DataStoreSegmentId.NewId();
			DataStoreSegmentId first = await WriteSegmentAsync(log, (MakeKey(0), MakePayload(0)));
			DataStoreSegmentId second = await WriteSegmentAsync(log, (MakeKey(1), MakePayload(1)));

			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log, startSegment: unknown);

			Assert.AreEqual(2, entries.Count);
			Assert.AreEqual(first, entries[0].Segment);
			Assert.AreEqual(second, entries[1].Segment);
		}

		[TestMethod]
		public async Task CorruptSegmentIsSkippedAndTheSegmentsEitherSideSurviveAsync()
		{
			// One unreadable segment must cost only that segment. Before the replay isolated them, the exception escaped
			// the whole enumeration, which - since a cold load is all or nothing - left the partition empty.
			using FilesystemDataStoreTableLog log = CreateLog();

			DataStoreSegmentId first = await WriteSegmentAsync(log, (MakeKey(0), MakePayload(0)));
			DataStoreSegmentId corrupt = await WriteSegmentAsync(log, (MakeKey(1), MakePayload(1)));
			DataStoreSegmentId last = await WriteSegmentAsync(log, (MakeKey(2), MakePayload(2)));

			CorruptSegmentHeader(log, corrupt);

			List<(DataStoreSegmentId Segment, Exception Exception)> skipped = new List<(DataStoreSegmentId, Exception)>();
			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log, onSegmentSkipped: (segment, e) => skipped.Add((segment, e)));

			Assert.AreEqual(2, entries.Count, "a single corrupt segment took the whole replay with it");
			Assert.AreEqual(first, entries[0].Segment);
			Assert.AreEqual(last, entries[1].Segment, "the replay stopped at the corrupt segment instead of carrying on past it");

			Assert.AreEqual(1, skipped.Count, "the skipped segment was not reported");
			Assert.AreEqual(corrupt, skipped[0].Segment);
			Assert.IsNotNull(skipped[0].Exception);
		}

		[TestMethod]
		public async Task ZeroLengthSegmentIsSkippedRatherThanFatalAsync()
		{
			// A zero length segment fails in the header read with an EndOfStreamException, which is not an
			// InvalidStreamException - it used to escape the hydration entirely and fault it on every retry.
			using FilesystemDataStoreTableLog log = CreateLog();

			DataStoreSegmentId empty = await WriteSegmentAsync(log, (MakeKey(0), MakePayload(0)));
			DataStoreSegmentId good = await WriteSegmentAsync(log, (MakeKey(1), MakePayload(1)));

			TruncateSegment(log, empty, 0);

			List<(DataStoreSegmentId Segment, Exception Exception)> skipped = new List<(DataStoreSegmentId, Exception)>();
			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log, onSegmentSkipped: (segment, e) => skipped.Add((segment, e)));

			Assert.AreEqual(1, entries.Count);
			Assert.AreEqual(good, entries[0].Segment);
			Assert.AreEqual(1, skipped.Count);
			Assert.AreEqual(empty, skipped[0].Segment);
		}

		[TestMethod]
		public async Task SegmentWithATruncatedHeaderIsSkippedAsync()
		{
			using FilesystemDataStoreTableLog log = CreateLog();

			DataStoreSegmentId truncated = await WriteSegmentAsync(log, (MakeKey(0), MakePayload(0)));
			DataStoreSegmentId good = await WriteSegmentAsync(log, (MakeKey(1), MakePayload(1)));

			// less than the 16 byte header, so the header read runs out of stream part way through
			TruncateSegment(log, truncated, 8);

			List<(DataStoreSegmentId Segment, Exception Exception)> skipped = new List<(DataStoreSegmentId, Exception)>();
			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log, onSegmentSkipped: (segment, e) => skipped.Add((segment, e)));

			Assert.AreEqual(1, entries.Count);
			Assert.AreEqual(good, entries[0].Segment);
			Assert.AreEqual(1, skipped.Count);
			Assert.AreEqual(truncated, skipped[0].Segment);
		}

		[TestMethod]
		public async Task EverySegmentBeingUnreadableYieldsNothingAndReportsEachOneAsync()
		{
			// The empty result is the honest answer here, but it is indistinguishable from an empty partition - which is
			// exactly why the skip count has to come back to the caller.
			using FilesystemDataStoreTableLog log = CreateLog();

			DataStoreSegmentId first = await WriteSegmentAsync(log, (MakeKey(0), MakePayload(0)));
			DataStoreSegmentId second = await WriteSegmentAsync(log, (MakeKey(1), MakePayload(1)));

			CorruptSegmentHeader(log, first);
			TruncateSegment(log, second, 0);

			List<(DataStoreSegmentId Segment, Exception Exception)> skipped = new List<(DataStoreSegmentId, Exception)>();
			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log, onSegmentSkipped: (segment, e) => skipped.Add((segment, e)));

			Assert.AreEqual(0, entries.Count);
			Assert.AreEqual(2, skipped.Count, "every unreadable segment has to be reported, not just the first");
			CollectionAssert.AreEquivalent(new List<DataStoreSegmentId> { first, second }, skipped.ConvertAll(s => s.Segment));
		}

		[TestMethod]
		public async Task ReplayWithoutASkipCallbackStillSkipsRatherThanThrowsAsync()
		{
			// The callback is optional, and every existing caller that does not pass one still has to survive a bad segment
			using FilesystemDataStoreTableLog log = CreateLog();

			DataStoreSegmentId corrupt = await WriteSegmentAsync(log, (MakeKey(0), MakePayload(0)));
			DataStoreSegmentId good = await WriteSegmentAsync(log, (MakeKey(1), MakePayload(1)));

			CorruptSegmentHeader(log, corrupt);

			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log);

			Assert.AreEqual(1, entries.Count);
			Assert.AreEqual(good, entries[0].Segment);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task BorrowedReplayMatchesOwnedAcrossSegmentsAndResumeAsync(bool readAhead)
		{
			using FilesystemDataStoreTableLog log = CreateLog(segmentReadAhead: readAhead);
			DataStoreSegmentId first = await WriteSegmentAsync(log, (MakeKey(1), MakePayload(1)));
			DataStoreSegmentId corrupt = await WriteSegmentAsync(log, (MakeKey(2), MakePayload(2)));
			CorruptSegmentHeader(log, corrupt);
			(DataStorePartitionKey Key, byte[] Payload)[] large = new (DataStorePartitionKey, byte[])[3000];
			for (int index = 0; index < large.Length; index++)
			{
				large[index] = (MakeKey(index % 17), MakePayload(index));
			}
			await WriteSegmentAsync(log, large);
			await WriteSegmentAsync(log, (MakeKey(1), Array.Empty<byte>()), (MakeKey(3), MakePayload(6)));
			foreach (DataStoreSegmentId? start in new DataStoreSegmentId?[] { null, first, corrupt, DataStoreSegmentId.Zero })
			{
				List<DataStoreSegmentId> expectedSkips = new List<DataStoreSegmentId>();
				List<DataStoreSegmentId> skips = new List<DataStoreSegmentId>();
				List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> expected = await ReadEntriesAsync(log, start, (segment, _) => expectedSkips.Add(segment));
				List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> actual = new List<(DataStoreSegmentId, DataStorePartitionKey, byte[])>();
				await log.ReplayPayloadsAsync(new DataStorePayloadSink((DataStoreSegmentId segment, DataStorePartitionKey key, ReadOnlySpan<byte> payload) => actual.Add((segment, key, payload.ToArray()))), start, (segment, _) => skips.Add(segment));
				CollectionAssert.AreEqual(expectedSkips, skips);
				Assert.AreEqual(expected.Count, actual.Count);
				for (int index = 0; index < expected.Count; index++)
				{
					Assert.AreEqual(expected[index].Segment, actual[index].Segment);
					Assert.AreEqual(expected[index].Key, actual[index].Key);
					CollectionAssert.AreEqual(expected[index].Payload, actual[index].Payload);
				}
			}
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task BorrowedSinkErrorsAreNeverSkippedAndReplayCanRetryAsync(bool readAhead)
		{
			using FilesystemDataStoreTableLog log = CreateLog(segmentReadAhead: readAhead);
			await WriteSegmentAsync(log, (MakeKey(1), MakePayload(1)), (MakeKey(2), MakePayload(2)));
			await WriteSegmentAsync(log, (MakeKey(3), MakePayload(3)));
			foreach (Exception failure in new Exception[] { new InvalidStreamException("sink"), new EndOfStreamException("sink"), new ArgumentOutOfRangeException(paramName: null, message: "sink") })
			{
				int delivered = 0;
				int skips = 0;
				Exception? caught = null;
				try
				{
					await log.ReplayPayloadsAsync(new DataStorePayloadSink((DataStoreSegmentId segment, DataStorePartitionKey key, ReadOnlySpan<byte> payload) =>
					{
						delivered++;
						throw failure;
					}), onSegmentSkipped: (_, _) => skips++);
				}
				catch (Exception exception)
				{
					caught = exception;
				}
				Assert.AreSame(failure, caught);
				Assert.AreEqual(1, delivered);
				Assert.AreEqual(0, skips);
			}
			int count = 0;
			await log.ReplayPayloadsAsync(new DataStorePayloadSink((DataStoreSegmentId _, DataStorePartitionKey key, ReadOnlySpan<byte> payload) => count++));
			Assert.AreEqual(3, count);
		}

		private static string SegmentPath(FilesystemDataStoreTableLog log, DataStoreSegmentId segmentId)
		{
			string path = Path.Combine(log.GetStateDirectory().FullName, segmentId + ".bulk");
			// asserting the precondition, otherwise a naming change would leave these tests corrupting nothing at all
			Assert.IsTrue(File.Exists(path), $"no segment file at {path} - the on disk naming has changed");
			return path;
		}

		/// <summary>Replaces the stream magic so the segment fails as soon as its header is parsed.</summary>
		private static void CorruptSegmentHeader(FilesystemDataStoreTableLog log, DataStoreSegmentId segmentId)
		{
			using FileStream fs = new FileStream(SegmentPath(log, segmentId), FileMode.Open, FileAccess.Write);
			fs.Write(new byte[] { 0xde, 0xad, 0xbe, 0xef }, 0, 4);
		}

		/// <summary>Cuts a segment short, standing in for a download or a write that never completed.</summary>
		private static void TruncateSegment(FilesystemDataStoreTableLog log, DataStoreSegmentId segmentId, int length)
		{
			using FileStream fs = new FileStream(SegmentPath(log, segmentId), FileMode.Open, FileAccess.Write);
			fs.SetLength(length);
		}

		/// <summary>
		/// The replay opens the next segment and starts reading it while the current one is still being consumed. That is
		/// meant to change only when the reads happen, so the same log has to come back identically either way - and the
		/// path with it switched off has to keep working, since it is what a rollback would run.
		/// </summary>
		[TestMethod]
		public async Task ReadAheadDoesNotChangeWhatIsReplayedAsync()
		{
			using (FilesystemDataStoreTableLog writeLog = CreateLog())
			{
				DataStorePartitionKey rewritten = MakeKey(0);
				await WriteSegmentAsync(writeLog, (rewritten, MakePayload(1)), (MakeKey(1), MakePayload(2)));
				await WriteSegmentAsync(writeLog, (MakeKey(2), MakePayload(3)));
				// a tombstone and a rewrite, so ordering actually decides the outcome rather than just the contents
				await WriteSegmentAsync(writeLog, (rewritten, MakePayload(4)), (MakeKey(1), Array.Empty<byte>()));
			}

			using FilesystemDataStoreTableLog withReadAhead = CreateLog(segmentReadAhead: true);
			using FilesystemDataStoreTableLog withoutReadAhead = CreateLog(segmentReadAhead: false);

			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> ahead = await ReadEntriesAsync(withReadAhead);
			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> serial = await ReadEntriesAsync(withoutReadAhead);

			Assert.AreNotEqual(0, serial.Count);
			Assert.AreEqual(serial.Count, ahead.Count, "read ahead changed how many entries the replay produced");
			for (int i = 0; i < serial.Count; i++)
			{
				Assert.AreEqual(serial[i].Segment, ahead[i].Segment, $"entry {i} came from a different segment");
				Assert.AreEqual(serial[i].Key, ahead[i].Key, $"entry {i} had a different key");
				CollectionAssert.AreEqual(serial[i].Payload, ahead[i].Payload, $"entry {i} had a different payload");
			}
		}

		/// <summary>
		/// Abandoning a replay when the next segment has already been opened and started reading - the disposal path a
		/// single segment log never reaches, and one that awaits an in-flight read, so it can deadlock rather than fail.
		/// </summary>
		[TestMethod]
		[Timeout(60000)]
		public async Task AbandoningAReplayWithASegmentPrefetchedDoesNotHangAsync()
		{
			using (FilesystemDataStoreTableLog writeLog = CreateLog())
			{
				for (int i = 0; i < 8; i++)
				{
					await WriteSegmentAsync(writeLog, (MakeKey(i), MakePayload(i)));
				}
			}

			using FilesystemDataStoreTableLog log = CreateLog();
			int seen = 0;
			await foreach ((DataStoreSegmentId _, DataStorePartitionKey _, byte[] _) in log.GetEntriesAsync())
			{
				if (++seen == 2)
				{
					// walk away with several segments still to go, one of which is already open and being read
					break;
				}
			}

			Assert.AreEqual(2, seen);

			using FilesystemDataStoreTableLog reread = CreateLog();
			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> all = await ReadEntriesAsync(reread);
			Assert.AreEqual(8, all.Count, "the log should still be fully readable after an abandoned replay");
		}

		/// <summary>
		/// Garbage collection reports how many segments it removed rather than merely that it removed some. The count is
		/// what the partition accumulates to decide it owes a rebuild, and it is why the rebuild no longer has to run on
		/// every pass that retires a single file.
		/// </summary>
		[TestMethod]
		public async Task GarbageCollectionReturnsHowManySegmentsItRemovedAsync()
		{
			using FilesystemDataStoreTableLog log = CreateLog();
			await WriteSegmentAsync(log, (MakeKey(0), MakePayload(0)));
			await WriteSegmentAsync(log, (MakeKey(1), MakePayload(1)));
			await WriteSegmentAsync(log, (MakeKey(2), MakePayload(2)));

			int segmentsOnDisk = Directory.GetFiles(Path.Combine(_rootDir, TableType.Ref.ToString(), "test", "testprefix")).Length;
			Assert.AreEqual(3, segmentsOnDisk, "the test needs one file per flushed segment for the count below to mean anything");

			// nothing is anywhere near the default two week cutoff, so this pass has to report zero rather than "some"
			Assert.AreEqual(0, await log.RunGarbageCollectionAsync(CancellationToken.None));

			using FilesystemDataStoreTableLog expiring = CreateLog(lastAccessCutoff: TimeSpan.Zero);
			Assert.AreEqual(3, await expiring.RunGarbageCollectionAsync(CancellationToken.None), "every segment was past the cutoff, so all three should have been reported");
			Assert.AreEqual(0, await expiring.RunGarbageCollectionAsync(CancellationToken.None), "a second pass has nothing left to remove");
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task MixedSegmentSizesPreserveDeletesAndRecreationAsync(bool readAhead)
		{
			using FilesystemDataStoreTableLog log = CreateLog(segmentReadAhead: readAhead);
			DataStorePartitionKey rewritten = MakeKey(0);
			DataStorePartitionKey deleted = MakeKey(1);
			await WriteSegmentAsync(log, (rewritten, MakePayload(1)), (deleted, MakePayload(2)));

			// Five records put this segment above 128 KiB while each payload remains below the object size limit.
			byte[] largePayload = new byte[32000];
			largePayload.AsSpan().Fill(0x5a);
			DataStoreSegmentId large = await WriteSegmentAsync(log, (rewritten, largePayload),
				(MakeKey(2), largePayload), (MakeKey(3), largePayload), (MakeKey(4), largePayload),
				(MakeKey(5), largePayload), (deleted, Array.Empty<byte>()));
			Assert.IsTrue(new FileInfo(SegmentPath(log, large)).Length > 128 * 1024);
			await WriteSegmentAsync(log, (rewritten, Array.Empty<byte>()));
			await WriteSegmentAsync(log, (rewritten, MakePayload(7)));

			Dictionary<DataStorePartitionKey, byte[]> resident = await ReplayAsync(log);
			Assert.AreEqual(5, resident.Count);
			Assert.IsFalse(resident.ContainsKey(deleted));
			CollectionAssert.AreEqual(MakePayload(7), resident[rewritten]);
			for (int i = 2; i <= 5; i++)
			{
				CollectionAssert.AreEqual(largePayload, resident[MakeKey(i)]);
			}
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task BadLengthKeepsValidPrefixAndContinuesNextSegmentAsync(bool readAhead)
		{
			using FilesystemDataStoreTableLog log = CreateLog(segmentReadAhead: readAhead);
			byte[] firstPayload = MakePayload(1);
			DataStoreSegmentId bad = await WriteSegmentAsync(log, (MakeKey(0), firstPayload), (MakeKey(1), MakePayload(2)));
			DataStoreSegmentId good = await WriteSegmentAsync(log, (MakeKey(2), MakePayload(3)));
			using (FileStream stream = File.OpenWrite(SegmentPath(log, bad)))
			using (BinaryWriter writer = new BinaryWriter(stream))
			{
				stream.Position = 16 + 24 + firstPayload.Length + 20;
				writer.Write(-1);
			}

			List<DataStoreSegmentId> skipped = new List<DataStoreSegmentId>();
			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries =
				await ReadEntriesAsync(log, onSegmentSkipped: (id, _) => skipped.Add(id));
			CollectionAssert.AreEqual(new[] { bad }, skipped);
			Assert.AreEqual(2, entries.Count);
			Assert.AreEqual(bad, entries[0].Segment);
			Assert.AreEqual(MakeKey(0), entries[0].Key);
			CollectionAssert.AreEqual(firstPayload, entries[0].Payload);
			Assert.AreEqual(good, entries[1].Segment);
			Assert.AreEqual(MakeKey(2), entries[1].Key);
		}

		[TestMethod]
		[DataRow(false, false)]
		[DataRow(false, true)]
		[DataRow(true, false)]
		[DataRow(true, true)]
		public async Task PartitionRebuildExpiresCollectedSegmentsAndHandlesCorruptionAsync(bool block, bool disk)
		{
			using FilesystemDataStoreTableLog log = CreateLog(lastAccessCutoff: TimeSpan.FromDays(1));
			byte[] Payload(byte value) => DataStoreRefRecord.Serialize(new DataStoreRefRecord(new BlobId(new byte[20]), new byte[] { value }));
			DataStoreSegmentId expired = await WriteSegmentAsync(log, (MakeKey(0), Payload(1)));
			DataStoreSegmentId corrupt = await WriteSegmentAsync(log, (MakeKey(1), Payload(1)));
			await WriteSegmentAsync(log, (MakeKey(2), Payload(1)), (MakeKey(3), Payload(1)));
			DataStoreSettings settings = new() { BackgroundReadRefreshEnabled = false, CompactPartitionsEnabled = true };
			settings.BlockPartitions.Enabled = block;
			settings.DiskBackedRebuild.Enabled = disk;
			BlockMaintenanceBudget budget = new();
			ServiceCollection services = new();
			services.AddLogging();
			services.AddSingleton(budget);
			services.AddSingleton(Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == settings));
			services.AddSingleton(Mock.Of<IDataStoreTableLogService>(m => m.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>()) == log));
			services.AddSingleton(TracerProvider.Default.GetTracer("filesystem-rebuild-tests"));
			services.Configure<BufferedPayloadOptions>(o => o.FilesystemTempPayloadRoot = _rootDir);
			await using ServiceProvider provider = services.BuildServiceProvider();
			using DataStoreTablePartition<DataStoreRefRecord> partition = new(provider, new KeyspaceId("test"), TableType.Ref, "testprefix", compactPartitions: true);
			await partition.EnsureHydrationAsync(default);
			File.SetLastWriteTimeUtc(SegmentPath(log, expired), DateTime.UtcNow.AddDays(-2));
			CorruptSegmentHeader(log, corrupt);
			await WriteSegmentAsync(log, (MakeKey(2), Array.Empty<byte>()), (MakeKey(3), Array.Empty<byte>()));
			// Keep a local write in the open log: rebuild must flush it before enumerating surviving segments.
			await partition.InsertAsync(MakeKey(3), new DataStoreRefRecord(new BlobId(new byte[20]), new byte[] { 7 }), true, default);
			await partition.RunGarbageCollectionAsync(default);
			Assert.IsFalse(File.Exists(Path.Combine(log.GetStateDirectory().FullName, expired + ".bulk")));
			Assert.IsTrue(await partition.RebuildIfPendingAsync(default));
			Assert.IsTrue(partition.IsDegraded);
			Assert.IsNull(await partition.FindAsync(MakeKey(0), false, false, default));
			Assert.IsNull(await partition.FindAsync(MakeKey(1), false, false, default));
			Assert.IsNull(await partition.FindAsync(MakeKey(2), false, false, default));
			CollectionAssert.AreEqual(Payload(7), (await partition.FindAsync(MakeKey(3), false, false, default))!.Value.GetFirstRow());
			// Once the damaged segment also expires, a retry clears degradation without changing survivors.
			File.SetLastWriteTimeUtc(SegmentPath(log, corrupt), DateTime.UtcNow.AddDays(-2));
			await partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await partition.RebuildIfPendingAsync(default));
			Assert.IsFalse(partition.IsDegraded);
			Assert.AreEqual((0L, 0L, 0), budget.Usage);
			if (disk)
			{
				Assert.AreEqual(0, Directory.GetFiles(PartitionReplaySpool.GetDirectory(_rootDir)).Length);
			}
		}

		[TestMethod]
		[DataRow(false, 0)]
		[DataRow(true, 0)]
		[DataRow(false, 64)]
		[DataRow(true, 64)]
		public async Task StagedSegmentIsHiddenUntilCompleteAsync(bool borrowed, int writtenBeforePause)
		{
			using FilesystemDataStoreTableLog log = CreateLog();
			DataStoreSegmentId segment = DataStoreSegmentId.NewId();
			TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
			async IAsyncEnumerable<(DataStorePartitionKey, byte[])> EntriesAsync()
			{
				for (int i = 0; i < writtenBeforePause; i++)
				{
					yield return (MakeKey(i), MakePayload(i));
				}
				entered.TrySetResult();
				await release.Task.WaitAsync(TimeSpan.FromSeconds(10));
				yield return (MakeKey(writtenBeforePause), MakePayload(writtenBeforePause));
			}
			Task<bool> write = log.WriteStagedSegmentAsync(segment, EntriesAsync(), default);
			try
			{
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.AreEqual(0, Directory.GetFiles(log.GetStateDirectory().FullName, "*.bulk").Length);
				Assert.AreEqual(1, Directory.GetFiles(log.GetStateDirectory().FullName, "*.tmp").Length);
				int skipped = 0;
				Assert.AreEqual(0, (await ReadReplayAsync(log, borrowed, (_, _) => skipped++)).Count);
				Assert.AreEqual(0, skipped);
			}
			finally
			{
				release.TrySetResult();
				Assert.IsTrue(await write.WaitAsync(TimeSpan.FromSeconds(10)));
			}
			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadReplayAsync(log, borrowed);
			Assert.AreEqual(writtenBeforePause + 1, entries.Count);
			for (int i = 0; i < entries.Count; i++)
			{
				Assert.AreEqual(segment, entries[i].Segment);
				Assert.AreEqual(MakeKey(i), entries[i].Key);
				CollectionAssert.AreEqual(MakePayload(i), entries[i].Payload);
			}
			Assert.AreEqual(0, Directory.GetFiles(log.GetStateDirectory().FullName, "*.tmp").Length);
		}

		[TestMethod]
		[DataRow(false, false)]
		[DataRow(false, true)]
		[DataRow(true, false)]
		[DataRow(true, true)]
		public async Task InterruptedStagingPreservesPublishedStateAsync(bool cancel, bool replacement)
		{
			using FilesystemDataStoreTableLog log = CreateLog();
			DataStoreSegmentId segment = replacement ? await WriteSegmentAsync(log, (MakeKey(0), MakePayload(0))) : DataStoreSegmentId.NewId();
			using CancellationTokenSource cancellation = new();
			async IAsyncEnumerable<(DataStorePartitionKey, byte[])> EntriesAsync()
			{
				yield return (MakeKey(1), MakePayload(1));
				await Task.Yield();
				if (cancel)
				{
					await cancellation.CancelAsync();
					cancellation.Token.ThrowIfCancellationRequested();
				}
				throw new IOException("Injected failure after the first entry.");
			}
			Task write = log.WriteStagedSegmentAsync(segment, EntriesAsync(), cancellation.Token);
			if (cancel)
			{
				await Assert.ThrowsAsync<OperationCanceledException>(() => write);
			}
			else
			{
				await Assert.ThrowsExactlyAsync<IOException>(() => write);
			}
			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log);
			Assert.AreEqual(replacement ? 1 : 0, entries.Count);
			if (replacement)
			{
				CollectionAssert.AreEqual(MakePayload(0), entries[0].Payload);
			}
			Assert.AreEqual(0, Directory.GetFiles(log.GetStateDirectory().FullName, "*.tmp").Length);
			Assert.IsTrue(await log.WriteStagedSegmentAsync(segment, StagedEntriesAsync((MakeKey(1), MakePayload(1))), default));
			entries = await ReadEntriesAsync(log);
			Assert.AreEqual(1, entries.Count);
			CollectionAssert.AreEqual(MakePayload(1), entries[0].Payload);
		}

		[TestMethod]
		public async Task EmptyStagingDoesNotReplaceExistingSegmentAsync()
		{
			using FilesystemDataStoreTableLog log = CreateLog();
			DataStoreSegmentId segment = await WriteSegmentAsync(log, (MakeKey(0), MakePayload(0)));
			Assert.IsFalse(await log.WriteStagedSegmentAsync(segment, StagedEntriesAsync(), default));
			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log);
			Assert.AreEqual(1, entries.Count);
			CollectionAssert.AreEqual(MakePayload(0), entries[0].Payload);
			Assert.AreEqual(0, Directory.GetFiles(log.GetStateDirectory().FullName, "*.tmp").Length);
		}

		[TestMethod]
		public async Task StagedPublicationCanRetryAfterRenameFailsAsync()
		{
			using FilesystemDataStoreTableLog log = CreateLog();
			DataStoreSegmentId segment = DataStoreSegmentId.NewId();
			string destination = Path.Combine(log.GetStateDirectory().FullName, segment + ".bulk");
			Directory.CreateDirectory(destination);
			Exception exception = await Assert.ThrowsAsync<Exception>(() => log.WriteStagedSegmentAsync(segment, StagedEntriesAsync((MakeKey(0), MakePayload(0))), default));
			Assert.IsTrue(exception is IOException or UnauthorizedAccessException, $"Unexpected publication failure: {exception}");
			Assert.AreEqual(0, Directory.GetFiles(log.GetStateDirectory().FullName, "*.tmp").Length);
			Directory.Delete(destination);
			Assert.IsTrue(await log.WriteStagedSegmentAsync(segment, StagedEntriesAsync((MakeKey(0), MakePayload(0))), default));
			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log);
			Assert.AreEqual(1, entries.Count);
			CollectionAssert.AreEqual(MakePayload(0), entries[0].Payload);
		}

		[TestMethod]
		public async Task StagedReplacementPreservesAnOpenReplayAsync()
		{
			using FilesystemDataStoreTableLog log = CreateLog();
			// Exceed the bounded entry queue and both read buffers.
			const int count = 4096;
			(DataStorePartitionKey, byte[])[] original = new (DataStorePartitionKey, byte[])[count];
			for (int i = 0; i < count; i++)
			{
				byte[] payload = new byte[1024];
				Array.Fill(payload, (byte)i);
				original[i] = (MakeKey(i), payload);
			}
			DataStoreSegmentId segment = await WriteSegmentAsync(log, original);
			await using IAsyncEnumerator<(DataStoreSegmentId, DataStorePartitionKey, byte[])> replay = log.GetEntriesAsync().GetAsyncEnumerator();
			Assert.IsTrue(await replay.MoveNextAsync());
			Assert.IsTrue(await log.WriteStagedSegmentAsync(segment, StagedEntriesAsync((MakeKey(count), MakePayload(count))), default));
			for (int i = 1; i < count; i++)
			{
				Assert.IsTrue(await replay.MoveNextAsync());
				Assert.AreEqual(original[i].Item1, replay.Current.Item2);
				CollectionAssert.AreEqual(original[i].Item2, replay.Current.Item3);
			}
			Assert.IsFalse(await replay.MoveNextAsync());
			List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> entries = await ReadEntriesAsync(log);
			Assert.AreEqual(1, entries.Count);
			CollectionAssert.AreEqual(MakePayload(count), entries[0].Payload);
		}

		[TestMethod]
		public async Task RetentionProtectsStagingAndReleasesAfterPublicationAsync()
		{
			using FilesystemDataStoreTableLog log = CreateLog(lastAccessCutoff: TimeSpan.FromMinutes(1));
			DataStoreSegmentId segment = DataStoreSegmentId.NewId();
			TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
			async IAsyncEnumerable<(DataStorePartitionKey, byte[])> EntriesAsync()
			{
				yield return (MakeKey(0), MakePayload(0));
				entered.TrySetResult();
				await release.Task.WaitAsync(TimeSpan.FromSeconds(10));
			}
			Task<bool> write = log.WriteStagedSegmentAsync(segment, EntriesAsync(), default);
			try
			{
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
				string temporary = Directory.GetFiles(log.GetStateDirectory().FullName, "*.tmp")[0];
				File.SetLastWriteTimeUtc(temporary, DateTime.UtcNow.AddHours(-1));
				Assert.AreEqual(0, await log.RunGarbageCollectionAsync(default));
				Assert.IsTrue(File.Exists(temporary));
			}
			finally
			{
				release.TrySetResult();
				Assert.IsTrue(await write.WaitAsync(TimeSpan.FromSeconds(10)));
			}
			File.SetLastWriteTimeUtc(Path.Combine(log.GetStateDirectory().FullName, segment + ".bulk"), DateTime.UtcNow.AddHours(-1));
			Assert.AreEqual(1, await log.RunGarbageCollectionAsync(default));
		}

		private static async IAsyncEnumerable<(DataStorePartitionKey, byte[])> StagedEntriesAsync(params (DataStorePartitionKey, byte[])[] entries)
		{
			await Task.CompletedTask;
			foreach ((DataStorePartitionKey key, byte[] payload) in entries)
			{
				yield return (key, payload);
			}
		}

		private static async Task<List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)>> ReadReplayAsync(
			FilesystemDataStoreTableLog log, bool borrowed, Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null)
		{
			if (!borrowed)
			{
				return await ReadEntriesAsync(log, onSegmentSkipped: onSegmentSkipped);
			}
			List<(DataStoreSegmentId, DataStorePartitionKey, byte[])> entries = new();
			await log.ReplayPayloadsAsync(new DataStorePayloadSink((DataStoreSegmentId segment, DataStorePartitionKey key, ReadOnlySpan<byte> payload) =>
				entries.Add((segment, key, payload.ToArray()))), onSegmentSkipped: onSegmentSkipped);
			return entries;
		}

		private FilesystemDataStoreTableLog CreateLog(bool segmentReadAhead = true, TimeSpan? lastAccessCutoff = null)
		{
			DataStoreSettings settings = new DataStoreSettings { RootDir = _rootDir, SegmentReadAheadEnabled = segmentReadAhead };
			IOptionsMonitor<DataStoreSettings> settingsMonitor = Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == settings);
			GCSettings gcSettings = new GCSettings();
			if (lastAccessCutoff.HasValue)
			{
				gcSettings.LastAccessCutoff = lastAccessCutoff.Value;
			}

			IOptionsMonitor<GCSettings> gcSettingsMonitor = Mock.Of<IOptionsMonitor<GCSettings>>(m => m.CurrentValue == gcSettings);

			return new FilesystemDataStoreTableLog(settingsMonitor, gcSettingsMonitor, new NullDataStoreObjectStore(), NullLogger<FilesystemDataStoreTableLog>.Instance, new KeyspaceId("test"), TableType.Ref, "testprefix");
		}

		/// <summary>
		/// Writes the entries into the currently open segment and closes it, returning the id of the segment written.
		/// </summary>
		private static async Task<DataStoreSegmentId> WriteSegmentAsync(FilesystemDataStoreTableLog log, params (DataStorePartitionKey Key, byte[] Payload)[] entries)
		{
			DataStoreSegmentId segmentId = log.SegmentId;
			foreach ((DataStorePartitionKey key, byte[] payload) in entries)
			{
				await log.InsertAsync(key, payload);
			}

			await log.FlushAsync();
			return segmentId;
		}

		private static async Task<List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)>> ReadEntriesAsync(FilesystemDataStoreTableLog log, DataStoreSegmentId? startSegment = null, Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null)
		{
			List<(DataStoreSegmentId, DataStorePartitionKey, byte[])> entries = new List<(DataStoreSegmentId, DataStorePartitionKey, byte[])>();
			await foreach ((DataStoreSegmentId segmentId, DataStorePartitionKey key, byte[] payload) in log.GetEntriesAsync(startSegment, onSegmentSkipped))
			{
				entries.Add((segmentId, key, payload));
			}

			return entries;
		}

		/// <summary>
		/// Replays the log the way a partition does: take every entry in the order it is yielded and apply it over
		/// whatever is already resident for that key - an empty payload is a tombstone and removes the key, anything
		/// else overwrites it. So the last entry yielded for a key is the one that decides its fate.
		/// </summary>
		private static async Task<Dictionary<DataStorePartitionKey, byte[]>> ReplayAsync(FilesystemDataStoreTableLog log, DataStoreSegmentId? startSegment = null)
		{
			Dictionary<DataStorePartitionKey, byte[]> resident = new Dictionary<DataStorePartitionKey, byte[]>();
			foreach ((DataStoreSegmentId _, DataStorePartitionKey key, byte[] payload) in await ReadEntriesAsync(log, startSegment))
			{
				if (payload.Length == 0)
				{
					resident.Remove(key);
				}
				else
				{
					resident[key] = payload;
				}
			}

			return resident;
		}

		private static DataStorePartitionKey MakeKey(int index)
		{
			byte[] bytes = new byte[20];
			new Random((index * 2) + 1).NextBytes(bytes);
			// embed the index so keys are unique regardless of RNG collisions
			bytes[16] = (byte)(index >> 24);
			bytes[17] = (byte)(index >> 16);
			bytes[18] = (byte)(index >> 8);
			bytes[19] = (byte)index;
			return new DataStorePartitionKey(bytes);
		}

		private static byte[] MakePayload(int index)
		{
			// deterministic and never empty - an empty payload is a tombstone
			Random rng = new Random((index * 2) + 2);
			byte[] payload = new byte[rng.Next(1, 200)];
			rng.NextBytes(payload);
			return payload;
		}

		/// <summary>
		/// The table log only reaches the object store to back segments up and to reconcile them, neither of which the
		/// replay path under test does, so every call here is a no-op.
		/// </summary>
		private sealed class NullDataStoreObjectStore : IDataStoreObjectStore
		{
			public Task PutFileAsync(KeyspaceId keyspace, FileInfo localPath, string remotePath, CancellationToken cancellationToken) => Task.CompletedTask;

			public IAsyncEnumerable<(KeyspaceId keyspace, string prefix)> EnumeratePrefixesAsync(TableType typeName, CancellationToken cancellationToken) => EmptyAsync<(KeyspaceId, string)>();

			public Task<bool> GetFileAsync(KeyspaceId keyspace, string remotePath, FileInfo localFile, CancellationToken token) => Task.FromResult(false);

			public IAsyncEnumerable<DataStoreFile> EnumerateFilesAsync(KeyspaceId keyspace, string remotePath, CancellationToken cancellationToken) => EmptyAsync<DataStoreFile>();

			public Task DeleteFilesAsync(KeyspaceId keyspace, string remotePath, CancellationToken cancellationToken) => Task.CompletedTask;

			private static async IAsyncEnumerable<T> EmptyAsync<T>()
			{
				await Task.CompletedTask;
				yield break;
			}
		}
	}
}
