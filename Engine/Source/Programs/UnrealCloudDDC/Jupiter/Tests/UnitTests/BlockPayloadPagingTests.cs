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
using EpicGames.Serialization;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class BlockPayloadPagingTests
{
	[TestMethod]
	[DataRow(false, 8, 32, 2)]
	[DataRow(true, 8, 32, 2)]
	[DataRow(false, 16384, 256, 256)]
	[DataRow(true, 16384, 256, 256)]
	public async Task ReaderTimeoutPublishesPagedBlockWithoutRetainedCopiesAsync(bool compact, int records, int payloadBytes, int publishRecords)
	{
		using Fixture fixture = new(cacheBytes: 0, captureRefMetadata: false, targetBlockBytes: records * payloadBytes,
			maxBlockRecords: records, coordinated: true, maxPendingBytes: 512L * 1024 * 1024, maxPendingEntries: 1048576,
			handoffToReaders: true, maxPublishRecords: publishRecords, readerWaitLimit: TimeSpan.Zero);
		BlockMaintenanceService coordinator = fixture.Coordinator!;
		BlockPartitionStore store = fixture.Store;
		BlockReaderHandoff handoff = (BlockReaderHandoff)typeof(BlockPartitionStore).GetField("_readerHandoff", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(store)!;
		for (int i = 0; i < records; i++)
		{
			byte[] payload = new byte[payloadBytes];
			payload.AsSpan().Fill((byte)(i % 251));
			store.Upsert(NumberedKey(i), new(payload, true), deferMerge: true);
		}
		if (compact)
		{
			Assert.IsTrue(await store.ReclaimAsync(default));
			for (int i = 0; i < records; i += 2)
			{
				store.Remove(NumberedKey(i), deferMerge: true);
			}
			Assert.IsTrue(await store.TryPackPendingAsync(default));
			using (BlockMaintenanceBudget.Lease held = coordinator.Budget.TryReserve(1)!)
			{
				Assert.IsFalse(await store.ReclaimAsync(default));
			}
		}
		else
		{
			fixture.Settings.PartitionMergeMinEntries = fixture.Settings.PartitionMergeMaxEntries = 1;
			store.MergeIfDue();
		}
		int copies = 0, reads = 0;
		store.BeforeCompactionPublish = () => copies++;
		store.BeforeFlushPublish = () => copies++;
		fixture.Storage.BeforeReadAsync = _ =>
		{
			Interlocked.Increment(ref reads);
			return Task.CompletedTask;
		};
		int cohort = handoff.Enter(); // Model a reader paused between admission and store-lock acquisition.
		try
		{
			Assert.IsTrue(await coordinator.RunNextAsync(false, default));
			BlockStoreStatistics statistics = store.GetStatistics();
			Console.WriteLine($"reader_timeout compact={compact} rows={records} pending={statistics.PendingEntries} obsolete={statistics.ObsoletePayloadBytes} copies={copies} reads={reads}");
			Assert.AreEqual(0, statistics.PendingEntries);
			Assert.AreEqual(0L, statistics.ObsoletePayloadBytes, "A reader timeout must not strand an unpublished suffix in a live block.");
			Assert.AreEqual(1, statistics.Blocks);
			Assert.AreEqual(1, copies);
			Assert.AreEqual(compact ? records / 2 : 0, reads);
			Assert.AreEqual((long)records * payloadBytes / (compact ? 2 : 1), compact ? statistics.CompactionCopiedBytes : statistics.FlushCopiedBytes);
			Assert.IsTrue(handoff.HasPendingHandoff);
			Assert.AreEqual(1, coordinator.PendingWork);
			Assert.AreEqual((0L, 0L, 0), fixture.Budget.Usage);
			bool otherRan = false;
			coordinator.SchedulePacking(new object(), _ =>
			{
				using BlockMaintenanceBudget.Lease? lease = coordinator.Budget.TryReserve(1);
				Assert.IsNotNull(lease);
				otherRan = true;
				return Task.FromResult(BlockRetryOutcome.Complete);
			}, true, "Blob");
			await coordinator.RunPassAsync(default);
			Assert.IsTrue(otherRan, "A stalled handoff must leave capacity available to another owner.");
			Assert.AreEqual(1, copies, "Waiting for the existing cohort must not repeat the copy.");
			Assert.AreEqual(compact ? records / 2 : 0, reads);
			fixture.Storage.Sweep();
			Assert.AreEqual(1, fixture.Storage.Statistics.Files);
			handoff.Exit(cohort);
			cohort = -1;
			await coordinator.RunPassAsync(default);
			Assert.AreEqual(0, coordinator.PendingWork);
			Assert.IsFalse(handoff.HasPendingHandoff);
			Assert.AreEqual(1, copies, "Recovery must not need another packing or reclamation request.");
			Assert.AreEqual(compact ? records / 2 : records, store.Count);
			foreach (int key in new[] { 1, records - 1 })
			{
				using BlockPartitionStore.ReadLease read = store.CaptureRead(NumberedKey(key))!;
				DataStorePartitionValue value = await read.ReadAsync(false, default);
				byte[] expected = new byte[payloadBytes];
				expected.AsSpan().Fill((byte)(key % 251));
				CollectionAssert.AreEqual(expected, value.GetFirstRow());
			}
			store.Clear();
			fixture.Storage.Sweep();
			Assert.AreEqual(0L, fixture.Storage.Statistics.DiskBytes);
			Assert.AreEqual((0L, 0L, 0), fixture.Budget.Usage);
		}
		finally
		{
			if (cohort >= 0)
			{
				handoff.Exit(cohort);
			}
		}
	}

	[TestMethod]
	[DataRow(8, 32)]
	[DataRow(16384, 256)]
	public async Task SlowScheduledPagedCompactionCopiesEachLiveRowOnceAsync(int records, int payloadBytes)
	{
		using Fixture fixture = new(cacheBytes: 0, captureRefMetadata: false, targetBlockBytes: records * payloadBytes,
			maxBlockRecords: records, coordinated: true, maxPendingBytes: 512L * 1024 * 1024, maxPendingEntries: 1048576);
		for (int i = 0; i < records; i++)
		{
			fixture.Store.Upsert(NumberedKey(i), new(new byte[payloadBytes], true), deferMerge: true);
		}
		Assert.IsTrue(await fixture.Store.ReclaimAsync(default));
		for (int i = 0; i < records; i += 2)
		{
			fixture.Store.Remove(NumberedKey(i), deferMerge: true);
		}
		using (BlockMaintenanceBudget.Lease held = fixture.Budget.TryReserve(1)!)
		{
			Assert.IsFalse(await fixture.Store.ReclaimAsync(default));
		}
		int reads = 0, copies = 0;
		fixture.Storage.BeforeReadAsync = _ =>
		{
			Interlocked.Increment(ref reads);
			return Task.CompletedTask;
		};
		fixture.Store.BeforeCompactionPublish = () =>
		{
			copies++;
			Thread.Sleep(250);
		};
		long allocated = GC.GetTotalAllocatedBytes();
		System.Diagnostics.Stopwatch elapsed = System.Diagnostics.Stopwatch.StartNew();
		for (int i = 0; i < 3; i++)
		{
			await fixture.Coordinator!.RunPassAsync(default);
		}
		elapsed.Stop();
		fixture.Storage.Sweep();
		BlockStoreStatistics statistics = fixture.Store.GetStatistics();
		Console.WriteLine($"slow_paged records={records} elapsed_ms={elapsed.Elapsed.TotalMilliseconds:F1} copies={copies} reads={reads} copied_bytes={statistics.CompactionCopiedBytes} completed={statistics.CompactionCount} obsolete_bytes={statistics.ObsoletePayloadBytes} allocated_bytes={GC.GetTotalAllocatedBytes() - allocated} disk_bytes={fixture.Storage.Statistics.DiskBytes} budget={fixture.Budget.Usage}");
		Assert.AreEqual(1, copies, "Copy time alone must not restart an unchanged compaction prefix.");
		Assert.AreEqual(records / 2, reads);
		Assert.AreEqual((long)records * payloadBytes / 2, statistics.CompactionCopiedBytes);
		Assert.AreEqual(0L, statistics.ObsoletePayloadBytes);
		Assert.AreEqual(1L, statistics.CompactionCount);
		Assert.AreEqual((0L, 0L, 0), fixture.Budget.Usage);
		Assert.AreEqual(1, fixture.Storage.Statistics.Files);
		for (int i = 0; i < records; i++)
		{
			using BlockPartitionStore.ReadLease? value = fixture.Store.CaptureRead(NumberedKey(i));
			Assert.AreEqual(i % 2 != 0, value != null);
		}
		fixture.Store.Clear();
		fixture.Storage.Sweep();
		Assert.AreEqual(0L, fixture.Storage.Statistics.DiskBytes);
	}

	[TestMethod]
	[DataRow("disk")]
	[DataRow("bulk")]
	[DataRow("drain")]
	public async Task MergeMetadataStaysPagedUntilTheRecordIsReadAsync(string mode)
	{
		using Fixture fixture = new(targetBlockBytes: 1024 * 1024);
		DataStoreMergeMetadata metadata = new DataStoreMergeMetadata(new CbObjectId(1, 2, 3), 123, false, true);
		DataStoreRefRecord[] records = new DataStoreRefRecord[]
		{
			new DataStoreRefRecord(new BlobId(new byte[20]), new byte[128]) { Metadata = metadata },
			new DataStoreRefRecord(new BlobId(new byte[20]), Array.Empty<byte>()) { Metadata = metadata },
			new DataStoreRefRecord(new BlobId(new byte[20]), Array.Empty<byte>()),
			new DataStoreRefRecord(new BlobId(new byte[20]), new byte[] { 1 }),
		};
		List<(byte Key, byte[] Payload, DateTime Timestamp)> entries = new List<(byte Key, byte[] Payload, DateTime Timestamp)>();
		for (byte index = 0; index < records.Length; index++)
		{
			entries.Add(((byte)(index + 1), DataStoreRefRecord.Serialize(records[index]), DateTime.UtcNow));
		}
		if (mode == "disk")
		{
			await fixture.Store.BulkLoadFromDiskAsync<ReplayTestRecord>(EntriesAsync(entries.ToArray()), fixture.Settings.DiskBackedRebuild,
				fixture.SpoolRoot, NullLogger.Instance, token: default);
		}
		else if (mode == "bulk")
		{
			await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync(entries.ToArray()));
		}
		else
		{
			foreach ((byte key, byte[] payload, DateTime timestamp) in entries)
			{
				fixture.Store.Upsert(Key(key), new DataStorePartitionValue(payload, true, timestamp), deferMerge: true);
			}
			Assert.IsTrue(await fixture.Store.DrainAsync());
		}
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
		int payloadReads = 0;
		fixture.Storage.BeforeRead = () => payloadReads++;
		foreach ((byte key, byte[] payload, DateTime _) in entries)
		{
			using BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(key))!;
			PartitionRecordMetadata header = read.Metadata;
			Assert.AreEqual(payload.Length, header.PayloadLength);
			DataStoreRefRecord projected = DataStoreRefRecord.DeserializeMetadata(header.Header.Span, header.PayloadLength);
			Assert.AreEqual(24, header.Header.Length);
			Assert.AreEqual(records[key - 1].BlobHash, projected.BlobHash);
			Assert.AreEqual(0, projected.Blob.Length);
			if (key <= 2)
			{
				Assert.AreEqual(key - 1, payloadReads, "Reading the resident header must not load merge metadata.");
				Assert.ThrowsExactly<InvalidOperationException>(() => DataStoreRefRecord.Merge(projected, records[key - 1]));
				DataStorePartitionValue value = await read.ReadAsync(false, default);
				value.AsObject(out DataStoreRefRecord loaded);
				Assert.AreEqual(records[key - 1].Metadata, loaded.Metadata);
				CollectionAssert.AreEqual(records[key - 1].Blob, loaded.Blob);
				Assert.IsFalse(DataStoreRefRecord.Merge(loaded, records[key - 1]).WriteRequired);
			}
			else
			{
				Assert.AreEqual(default(DataStoreMergeMetadata), projected.Metadata);
				Assert.IsFalse(DataStoreRefRecord.Merge(projected, records[key - 1]).WriteRequired);
			}
		}
		Assert.AreEqual(2, payloadReads);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes, "Merge reads must not populate the foreground payload cache.");
	}

	[TestMethod]
	public void ColdWritePoolReusesReturnedBufferWithoutSharingActiveRentals()
	{
		BlockMaintenanceBudget budget = new(maxOperations: 2);
		byte[] first = budget.RentColdWriteBuffer();
		byte[] second = budget.RentColdWriteBuffer();
		budget.ReturnColdWriteBuffer(first);
		byte[] reused = budget.RentColdWriteBuffer();
		try
		{
			Assert.AreSame(first, reused);
			Assert.AreNotSame(second, reused);
			Assert.AreEqual(BlockMaintenanceBudget.ColdWriteBufferBytes, reused.Length);
			Assert.AreEqual(BlockMaintenanceBudget.ColdWriteBufferBytes, second.Length);
		}
		finally
		{
			budget.ReturnColdWriteBuffer(reused);
			budget.ReturnColdWriteBuffer(second);
		}
	}

	[TestMethod]
	public async Task ColdOutputReusePreservesDifferentBlocksAndShortFinalBlockAsync()
	{
		using Fixture fixture = new(targetBlockBytes: 4 * 1024 * 1024);
		byte[] output = fixture.Budget.RentColdWriteBuffer();
		fixture.Budget.ReturnColdWriteBuffer(output);
		List<(byte Key, byte[] Payload, DateTime Timestamp)> entries = new();
		DateTime timestamp = DateTime.UtcNow;
		for (byte key = 1; key <= 8; key++)
		{
			entries.Add((key, Payload(key, 400 * 1024 + key), timestamp));
		}
		await fixture.Store.BulkLoadFromDiskAsync<ReplayTestRecord>(EntriesAsync(entries.ToArray()), fixture.Settings.DiskBackedRebuild,
			fixture.SpoolRoot, NullLogger.Instance, token: default);
		Assert.AreEqual(3, fixture.Storage.Statistics.Files, "Three-row blocks force repeated rentals and a short final block.");
		AssertColdWriteBufferReturned(fixture.Budget, output);
		Assert.AreEqual(0L, fixture.Budget.Usage.ScratchBytes);
		foreach ((byte key, byte[] payload, DateTime _) in entries)
		{
			using BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(key))!;
			CollectionAssert.AreEqual(payload, (await read.ReadAsync(false, default)).GetFirstRow());
		}
		fixture.Store.Clear();
		fixture.Storage.Sweep();
		Assert.AreEqual(0L, fixture.Storage.Statistics.DiskBytes);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
		Assert.AreEqual(0, Directory.GetFiles(PartitionReplaySpool.GetDirectory(fixture.SpoolRoot)).Length);
	}

	[TestMethod]
	public async Task ColdOutputRentalReturnsWhenWriterCreationFailsAsync()
	{
		using Fixture fixture = new(diskBytes: 200, targetBlockBytes: 4 * 1024 * 1024);
		byte[] output = fixture.Budget.RentColdWriteBuffer();
		fixture.Budget.ReturnColdWriteBuffer(output);
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(() => fixture.Store.BulkLoadFromDiskAsync<ReplayTestRecord>(
			EntriesAsync((1, Payload(1, 1024 * 1024), DateTime.UtcNow)), fixture.Settings.DiskBackedRebuild,
			fixture.SpoolRoot, NullLogger.Instance, token: default));
		AssertColdWriteBufferReturned(fixture.Budget, output);
		Assert.AreEqual(0L, fixture.Budget.Usage.ScratchBytes);
		Assert.AreEqual(0L, fixture.Storage.Statistics.DiskBytes);
		Assert.IsTrue(fixture.Store.IsEmpty);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, Payload(1, 40), DateTime.UtcNow)));
		Assert.AreEqual(1, fixture.Store.Count);
	}

	[TestMethod]
	[DataRow(1024 * 1024 + 37)]
	[DataRow(4 * 1024 * 1024 + 37)]
	public async Task ColdBatchesPreserveRecordsAcrossWindowsAndSpoolGapsAsync(int middleBytes)
	{
		using Fixture fixture = new(targetBlockBytes: 4 * 1024 * 1024);
		byte[][] payloads = new[] { Payload(1, 1024 * 1024 - 37), Payload(2, 1024 * 1024 + 77), Payload(3, middleBytes - 24) };
		DateTime timestamp = DateTime.UtcNow;
		await fixture.Store.BulkLoadFromDiskAsync<ReplayTestRecord>(EntriesAsync(
			(1, payloads[0], timestamp), (2, Payload(9, 43), timestamp), (3, payloads[2], timestamp),
			(2, payloads[1], timestamp), (4, Payload(4, 37), timestamp), (4, Array.Empty<byte>(), timestamp)),
			fixture.Settings.DiskBackedRebuild, fixture.SpoolRoot, NullLogger.Instance, token: default);
		Assert.AreEqual(3, fixture.Store.Count);
		Assert.IsFalse(fixture.Store.ContainsKey(Key(4)));
		for (byte key = 1; key <= 3; key++)
		{
			using BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(key))!;
			Assert.AreEqual(timestamp, read.Metadata.LastLogWriteTimeUtc);
			Assert.IsTrue(read.Metadata.IsFinalized);
			Assert.IsTrue(read.Metadata.Header.Span.SequenceEqual(payloads[key - 1].AsSpan(0, DataStoreRefRecord.PayloadHeaderLength)));
			CollectionAssert.AreEqual(payloads[key - 1], (await read.ReadAsync(false, default)).GetFirstRow());
		}
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
		Assert.AreEqual(0L, fixture.Budget.Usage.ScratchBytes);
		fixture.Store.Clear();
		fixture.Storage.Sweep();
		Assert.AreEqual(0L, fixture.Storage.Statistics.DiskBytes);
		Assert.AreEqual(0, Directory.GetFiles(PartitionReplaySpool.GetDirectory(fixture.SpoolRoot)).Length);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ColdBatchFailureAfterWritingReleasesPrivateFilesAndScratchAsync(bool cancel)
	{
		using CancellationTokenSource cancellation = new();
		int validated = 0;
		using Fixture fixture = new(targetBlockBytes: 4 * 1024 * 1024, validatePayloadHeader: (header, length) =>
		{
			DataStoreRefRecord.ValidatePayloadHeader(header, length);
			if (++validated == 2)
			{
				if (cancel)
				{
					cancellation.Cancel();
				}
				else
				{
					throw new InvalidDataException("Injected second-row header validation failure.");
				}
			}
		});
		byte[] output = fixture.Budget.RentColdWriteBuffer();
		fixture.Budget.ReturnColdWriteBuffer(output);
		Task build = fixture.Store.BulkLoadFromDiskAsync<ReplayTestRecord>(EntriesAsync(
			(1, Payload(1, 1024 * 1024 + 13), DateTime.UtcNow), (2, Payload(2, 40), DateTime.UtcNow),
			(3, Payload(3, 40), DateTime.UtcNow)), fixture.Settings.DiskBackedRebuild, fixture.SpoolRoot, NullLogger.Instance, token: cancellation.Token);
		if (cancel)
		{
			await Assert.ThrowsAsync<OperationCanceledException>(() => build);
		}
		else
		{
			await Assert.ThrowsExactlyAsync<InvalidDataException>(() => build);
		}
		Assert.AreEqual(2, validated);
		Assert.IsTrue(fixture.Store.IsEmpty);
		Assert.AreEqual(0L, fixture.Budget.Usage.ScratchBytes);
		AssertColdWriteBufferReturned(fixture.Budget, output);
		fixture.Storage.Sweep();
		Assert.AreEqual(0L, fixture.Storage.Statistics.DiskBytes);
		Assert.AreEqual(0, Directory.GetFiles(PartitionReplaySpool.GetDirectory(fixture.SpoolRoot)).Length);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, Payload(1, 40), DateTime.UtcNow)));
		Assert.AreEqual(1, fixture.Store.Count);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ColdReplayChecksumsHandleMixedWindowSizesAsync(bool captureRefMetadata)
	{
		using Fixture fixture = new(cacheBytes: 0, captureRefMetadata: captureRefMetadata, targetBlockBytes: 8 * 1024 * 1024, maxBlockRecords: 64);
		// Alternate complete rows with rows crossing one or several read windows, then reuse the incremental hasher.
		int[] lengths = new int[] { 64, 1024 * 1024 - 96, 64, 24, 1024 * 1024 + 17, 127, 2 * 1024 * 1024 + 1, 256 };
		List<(byte Key, byte[] Payload, DateTime Timestamp)> entries = new();
		Random random = new(42);
		for (byte key = 1; key <= lengths.Length; key++)
		{
			byte[] payload = new byte[lengths[key - 1]];
			random.NextBytes(payload);
			BinaryPrimitives.WriteInt32LittleEndian(payload.AsSpan(20), payload.Length - 24);
			entries.Add((key, payload, DateTime.UtcNow));
		}
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync(entries.ToArray()));
		Assert.AreEqual(1, fixture.Storage.Statistics.Files, "All rows must share read windows in one block.");
		foreach ((byte key, byte[] payload, DateTime timestamp) in entries)
		{
			using BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(key))!;
			Assert.AreEqual(timestamp, read.Metadata.LastLogWriteTimeUtc);
			CollectionAssert.AreEqual(payload, (await read.ReadAsync(false, default)).GetFirstRow());
		}
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	[DataRow(30)]
	[DataRow(1024 * 1024 - 1)]
	[DataRow(1024 * 1024 + 23)]
	public async Task SplitPayloadChecksumDetectsCorruptionAsync(int corruptOffset)
	{
		using Fixture fixture = new();
		byte[] payload = Payload(1, 1024 * 1024);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, payload, DateTime.UtcNow)));
		string path = Directory.EnumerateFiles(fixture.Root, "*.payload", SearchOption.AllDirectories).Single();
		await using (FileStream stream = new(path, FileMode.Open, FileAccess.Write, FileShare.Read, 4096, FileOptions.Asynchronous))
		{
			stream.Position = BlockPayloadStorage.HeaderBytes + corruptOffset;
			await stream.WriteAsync(new byte[] { 99 });
		}
		using BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(1))!;
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(async () => await read.ReadAsync(false, default));
		Assert.IsTrue(fixture.Store.ContainsKey(Key(1)));
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	public async Task GenericPayloadsDoNotRequireRefSerializationAsync()
	{
		using Fixture fixture = new(captureRefMetadata: false);
		byte[] payload = new byte[] { 42, 10, 20 };
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, payload, DateTime.UtcNow)));
		using (BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(1))!)
		{
			CollectionAssert.AreEqual(payload, (await read.ReadAsync(true, default)).GetFirstRow());
		}
		fixture.Store.Upsert(Key(2), new DataStorePartitionValue(new byte[] { 4, 5 }, true), deferMerge: true);
		Assert.IsTrue(await fixture.Store.DrainAsync());
		using BlockPartitionStore.ReadLease added = fixture.Store.CaptureRead(Key(2))!;
		CollectionAssert.AreEqual(new byte[] { 4, 5 }, (await added.ReadAsync(false, default)).GetFirstRow());
	}

	[TestMethod]
	public async Task ColdReplayResolvesHistoryWithoutWarmingPayloadsAsync()
	{
		using Fixture fixture = new();
		byte[] first = Payload(1, 30), replacement = Payload(2, 40), oversized = Payload(3, 1024);
		DateTime earlier = DateTime.UtcNow.AddDays(-1);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync(
			(1, first, DateTime.UtcNow), (2, first, earlier), (1, replacement, earlier),
			(2, Array.Empty<byte>(), earlier), (3, oversized, earlier)));
		Assert.AreEqual(2, fixture.Store.Count);
		Assert.AreEqual(0, fixture.Storage.Statistics.ResidentBytes);
		Assert.IsFalse(fixture.Store.ContainsKey(Key(2)));
		int reads = 0;
		fixture.Storage.BeforeRead = () => reads++;
		using (BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(1))!)
		{
			Assert.AreEqual(replacement.Length, read.Metadata.PayloadLength);
			Assert.AreEqual(earlier, read.Metadata.LastLogWriteTimeUtc);
			Assert.AreEqual(0, reads);
			CollectionAssert.AreEqual(replacement, (await read.ReadAsync(true, default)).GetFirstRow());
			CollectionAssert.AreEqual(replacement, (await read.ReadAsync(true, default)).GetFirstRow());
			Assert.AreEqual(1, reads);
		}
		using BlockPartitionStore.ReadLease large = fixture.Store.CaptureRead(Key(3))!;
		CollectionAssert.AreEqual(oversized, (await large.ReadAsync(false, default)).GetFirstRow());
		Assert.AreEqual(replacement.Length, fixture.Storage.Statistics.ResidentBytes, "Maintenance must not populate the cache.");
	}

	[TestMethod]
	public async Task HeldReaderSurvivesClearAndCannotWarmRetiredPayloadAsync()
	{
		using Fixture fixture = new();
		byte[] payload = Payload(1, 40);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, payload, DateTime.UtcNow)));
		BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(1))!;
		try
		{
			fixture.Store.Clear();
			fixture.Storage.Sweep();
			Assert.AreEqual(1, fixture.Storage.Statistics.Files);
			CollectionAssert.AreEqual(payload, (await read.ReadAsync(true, default)).GetFirstRow());
			Assert.AreEqual(0, fixture.Storage.Statistics.ResidentBytes);
		}
		finally
		{
			read.Dispose();
		}
		fixture.Storage.Sweep();
		Assert.AreEqual(0, fixture.Storage.Statistics.DiskBytes);
		Assert.AreEqual(0, fixture.Storage.Statistics.Files);
	}

	[TestMethod]
	public async Task CachePressureAndIdleExpiryDoNotChangeMetadataAsync()
	{
		using Fixture fixture = new(cacheBytes: 400);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, Payload(1, 40), DateTime.UtcNow), (2, Payload(2, 40), DateTime.UtcNow)));
		using BlockPartitionStore.ReadLease one = fixture.Store.CaptureRead(Key(1))!;
		using BlockPartitionStore.ReadLease two = fixture.Store.CaptureRead(Key(2))!;
		await one.ReadAsync(true, default);
		await two.ReadAsync(true, default);
		Assert.IsTrue(fixture.Storage.Statistics.ResidentBytes <= 400);
		fixture.Clock.Advance(TimeSpan.FromHours(23));
		Assert.AreEqual(64, one.Metadata.PayloadLength);
		fixture.Clock.Advance(TimeSpan.FromHours(1));
		fixture.Storage.Sweep();
		Assert.AreEqual(0, fixture.Storage.Statistics.ResidentBytes);
		Assert.AreEqual(2, fixture.Store.Count);
		CollectionAssert.AreEqual(Payload(1, 40), (await one.ReadAsync(false, default)).GetFirstRow());
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task UnlimitedDiskPreservesPayloadsThroughMemoryEvictionAsync(bool explicitUnlimitedLimit)
	{
		using Fixture fixture = new(diskBytes: explicitUnlimitedLimit ? 0 : null, cacheBytes: 600);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync(
			(1, Payload(1, 256), DateTime.UtcNow), (2, Payload(2, 256), DateTime.UtcNow),
			(3, Payload(3, 256), DateTime.UtcNow), (4, Payload(4, 256), DateTime.UtcNow)));
		long diskBytes = fixture.Storage.Statistics.DiskBytes;
		Assert.IsTrue(diskBytes > fixture.Settings.BlockPartitions.PayloadPaging.MaxResidentBytes);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
		int reads = 0;
		fixture.Storage.BeforeRead = () => reads++;
		for (byte key = 1; key <= 4; key++)
		{
			using BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(key))!;
			CollectionAssert.AreEqual(Payload(key, 256), (await read.ReadAsync(true, default)).GetFirstRow());
			await read.ReadAsync(true, default);
			Assert.AreEqual((int)key, reads, "Repeated reads should use the resident cache.");
			Assert.AreEqual(280L, fixture.Storage.Statistics.ResidentBytes, "The memory limit holds only one cached record.");
		}
		using BlockPartitionStore.ReadLease evicted = fixture.Store.CaptureRead(Key(1))!;
		CollectionAssert.AreEqual(Payload(1, 256), (await evicted.ReadAsync(true, default)).GetFirstRow());
		Assert.AreEqual(5, reads, "An evicted payload should be read back from disk.");
		Assert.AreEqual(diskBytes, fixture.Storage.Statistics.DiskBytes);
	}

	[TestMethod]
	public void NegativeDiskLimitIsRejected()
	{
		Assert.ThrowsExactly<ArgumentException>(() => new Fixture(diskBytes: -1));
	}

	[TestMethod]
	[DataRow("missing")]
	[DataRow("truncate")]
	[DataRow("corrupt")]
	public async Task KnownPayloadFailuresNeverBecomeMissesAsync(string fault)
	{
		using Fixture fixture = new();
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, Payload(1, 40), DateTime.UtcNow)));
		string path = Directory.EnumerateFiles(fixture.Root, "*.payload", SearchOption.AllDirectories).Single();
		if (fault == "missing")
		{
			File.Delete(path);
		}
		else
		{
			using FileStream stream = new(path, FileMode.Open, FileAccess.Write);
			if (fault == "truncate")
			{
				stream.SetLength(BlockPayloadStorage.HeaderBytes + 1);
			}
			else
			{
				stream.Position = BlockPayloadStorage.HeaderBytes + 30;
				stream.WriteByte(99);
			}
		}
		using BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(1))!;
		Assert.AreEqual(64, read.Metadata.PayloadLength);
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(async () => await read.ReadAsync(true, default));
		Assert.IsTrue(fixture.Store.ContainsKey(Key(1)));
		Assert.AreEqual(0, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	public async Task ExactColdAdmissionPreservesFinalizationAndDetectsDifferentInlineBytesAsync()
	{
		using Fixture fixture = new();
		byte[] payload = Payload(1, 40);
		DateTime timestamp = DateTime.UtcNow;
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, payload, timestamp)));
		using (BlockPartitionStore.WriteReservation unchanged = await fixture.Store.ReserveWriteAsync(Key(1), payload, default))
		{
			Assert.AreEqual(timestamp, unchanged.MatchingPayloadWriteTimeUtc);
			unchanged.Publish(new DataStorePartitionValue(payload, false, timestamp));
		}
		Assert.AreEqual(0, fixture.Store.GetStatistics().PendingEntries);
		using (BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(1))!)
		{
			Assert.IsFalse(read.Metadata.IsFinalized);
		}
		byte[] changed = payload.AsSpan().ToArray();
		changed[^1]++;
		using (BlockPartitionStore.WriteReservation update = await fixture.Store.ReserveWriteAsync(Key(1), changed, default))
		{
			Assert.IsNull(update.MatchingPayloadWriteTimeUtc, "The identical Ref blob hash is not proof that serialized bytes match.");
			update.Publish(new DataStorePartitionValue(changed, true));
		}
		Assert.IsTrue(await fixture.Store.DrainAsync());
		using BlockPartitionStore.ReadLease current = fixture.Store.CaptureRead(Key(1))!;
		CollectionAssert.AreEqual(changed, (await current.ReadAsync(false, default)).GetFirstRow());
		Assert.AreEqual(0, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	public async Task OversizedAdmissionPreparesFileAndCancellationReleasesItAsync()
	{
		using Fixture fixture = new();
		byte[] payload = Payload(1, 1024);
		using (BlockPartitionStore.WriteReservation abandoned = await fixture.Store.ReserveWriteAsync(Key(1), payload, default))
		{
			Assert.AreEqual(1, fixture.Storage.Statistics.Files);
			Assert.IsFalse(fixture.Store.ContainsKey(Key(1)));
		}
		fixture.Storage.Sweep();
		Assert.AreEqual(0, fixture.Storage.Statistics.DiskBytes);
		using (BlockPartitionStore.WriteReservation write = await fixture.Store.ReserveWriteAsync(Key(1), payload, default))
		{
			write.Publish(new DataStorePartitionValue(payload, true));
		}
		Assert.AreEqual(0, fixture.Store.GetStatistics().PendingBytes);
		using BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(1))!;
		Assert.ThrowsExactly<InvalidOperationException>(() => read.ReadResident());
		CollectionAssert.AreEqual(payload, (await read.ReadAsync(false, default)).GetFirstRow());
	}

	[TestMethod]
	public async Task ExplicitDiskLimitRejectsDirectWriteWithoutChangingServingDataAsync()
	{
		using Fixture fixture = new(diskBytes: 96);
		byte[] payload = Payload(1, 40);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, payload, DateTime.UtcNow)));
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(async () => await fixture.Store.ReserveWriteAsync(Key(2), Payload(2, 1024), default));
		Assert.AreEqual(1, fixture.Store.Count);
		Assert.IsFalse(fixture.Store.ContainsKey(Key(2)));
		Assert.AreEqual(0L, fixture.Store.GetStatistics().PendingBytes);
		Assert.AreEqual(96L, fixture.Storage.Statistics.DiskBytes);
		using BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(1))!;
		CollectionAssert.AreEqual(payload, (await read.ReadAsync(false, default)).GetFirstRow());
	}

	[TestMethod]
	public async Task QuotaAndPublicationCancellationLeaveColdLoadRetryableAsync()
	{
		using Fixture fixture = new(diskBytes: 200);
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(() => fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, Payload(1, 256), DateTime.UtcNow))));
		Assert.IsTrue(fixture.Store.IsEmpty);
		fixture.Storage.Sweep();
		Assert.AreEqual(0, fixture.Storage.Statistics.DiskBytes);
		using CancellationTokenSource cancellation = new();
		fixture.Store.BeforeBulkPublish = cancellation.Cancel;
		await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => fixture.Store.BulkLoadFromDiskAsync<ReplayTestRecord>(
			EntriesAsync((1, Payload(1, 40), DateTime.UtcNow)), fixture.Settings.DiskBackedRebuild, fixture.SpoolRoot, NullLogger.Instance, token: cancellation.Token));
		fixture.Store.BeforeBulkPublish = null;
		fixture.Storage.Sweep();
		Assert.IsTrue(fixture.Store.IsEmpty);
		Assert.AreEqual(0, fixture.Storage.Statistics.DiskBytes);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, Payload(1, 40), DateTime.UtcNow)));
		Assert.AreEqual(1, fixture.Store.Count);
	}

	[TestMethod]
	public async Task FailedSealKeepsPendingPayloadAsync()
	{
		using Fixture fixture = new(diskBytes: 80);
		byte[] payload = Payload(1, 40);
		fixture.Store.Upsert(Key(1), new DataStorePartitionValue(payload, true), deferMerge: true);
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(async () => await fixture.Store.DrainAsync());
		using BlockPartitionStore.ReadLease pending = fixture.Store.CaptureRead(Key(1))!;
		CollectionAssert.AreEqual(payload, (await pending.ReadAsync(false, default)).GetFirstRow());
		Assert.AreEqual(payload.Length, fixture.Store.GetStatistics().PendingBytes);
	}

	[TestMethod]
	public async Task CanceledWaitingReadDoesNotCancelAnotherReaderAsync()
	{
		using Fixture fixture = new();
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, Payload(1, 40), DateTime.UtcNow)));
		using ManualResetEventSlim entered = new();
		using ManualResetEventSlim release = new();
		fixture.Storage.BeforeRead = () =>
		{
			entered.Set();
			Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(10)));
		};
		using BlockPartitionStore.ReadLease first = fixture.Store.CaptureRead(Key(1))!;
		using BlockPartitionStore.ReadLease second = fixture.Store.CaptureRead(Key(1))!;
		Task<DataStorePartitionValue> active = Task.Run(async () => await first.ReadAsync(false, default));
		try
		{
			Assert.IsTrue(entered.Wait(TimeSpan.FromSeconds(10)));
			using CancellationTokenSource cancellation = new();
			Task<DataStorePartitionValue> waiting = second.ReadAsync(false, cancellation.Token).AsTask();
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => waiting);
		}
		finally
		{
			release.Set();
		}
		CollectionAssert.AreEqual(Payload(1, 40), (await active.WaitAsync(TimeSpan.FromSeconds(10))).GetFirstRow());
	}

	[TestMethod]
	public async Task CleanupFailureStaysChargedAndCanBeRetriedAsync()
	{
		using Fixture fixture = new(diskBytes: 96);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, Payload(1, 40), DateTime.UtcNow)));
		fixture.Storage.BeforeDelete = () => throw new IOException("temporary cleanup failure");
		fixture.Store.Clear();
		fixture.Storage.Sweep();
		Assert.AreEqual(96L, fixture.Storage.Statistics.DiskBytes);
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(() => fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((2, Payload(2, 40), DateTime.UtcNow))));
		fixture.Storage.BeforeDelete = null;
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((2, Payload(2, 40), DateTime.UtcNow)));
		Assert.AreEqual(96L, fixture.Storage.Statistics.DiskBytes);
	}

	[TestMethod]
	public async Task ShutdownKeepsCapturedReadersAliveUntilReleaseAsync()
	{
		using Fixture fixture = new();
		byte[] payload = Payload(1, 40);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, payload, DateTime.UtcNow)));
		using (BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(1))!)
		{
			fixture.Storage.Dispose();
			fixture.Storage.Sweep();
			Assert.AreEqual(1, fixture.Storage.Statistics.Files);
			CollectionAssert.AreEqual(payload, (await read.ReadAsync(true, default)).GetFirstRow());
		}
		fixture.Storage.Sweep();
		Assert.AreEqual(0, fixture.Storage.Statistics.Files);
		string marker = Directory.EnumerateFiles(fixture.Root, "owner.lock", SearchOption.AllDirectories).Single();
		using FileStream ownership = new(marker, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
	}

	[TestMethod]
	public async Task ShutdownKeepsAnActiveWriterChargedUntilItsStreamClosesAsync()
	{
		using Fixture fixture = new();
		await using (BlockPayloadStorage.Writer writer = await fixture.Storage.CreateAsync(64, default))
		{
			fixture.Storage.Dispose();
			fixture.Storage.Sweep();
			Assert.AreEqual(96L, fixture.Storage.Statistics.DiskBytes);
			await writer.Stream.WriteAsync(new byte[64]);
		}
		fixture.Storage.Sweep();
		Assert.AreEqual(0L, fixture.Storage.Statistics.DiskBytes);
	}

	[TestMethod]
	public async Task CompactionPreservesCapturedBytesAndLatestMetadataAsync()
	{
		using Fixture fixture = new();
		byte[] one = Payload(1, 40), two = Payload(2, 40);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, one, DateTime.UtcNow), (2, two, DateTime.UtcNow)));
		using BlockPartitionStore.ReadLease captured = fixture.Store.CaptureRead(Key(2))!;
		fixture.Store.Remove(Key(1), deferMerge: true);
		using BlockPartitionStore.WriteReservation same = await fixture.Store.ReserveWriteAsync(Key(2), two, default);
		fixture.Store.BeforeCompactionPublish = () => same.Publish(new DataStorePartitionValue(two, false));
		Assert.IsTrue(await fixture.Store.DrainAsync());
		fixture.Storage.Sweep();
		CollectionAssert.AreEqual(two, (await captured.ReadAsync(false, default)).GetFirstRow());
		Assert.IsTrue(captured.IsFinalized);
		using BlockPartitionStore.ReadLease current = fixture.Store.CaptureRead(Key(2))!;
		Assert.IsFalse(current.IsFinalized);
		CollectionAssert.AreEqual(two, (await current.ReadAsync(false, default)).GetFirstRow());
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	public async Task BackgroundRetirementReclaimsAllCachedRowsAndPreservesHeldReaderAsync()
	{
		using Fixture fixture = new(cacheBytes: 1024 * 1024);
		byte[] payload = Payload(1, 40);
		BlockPayloadStorage.PayloadFile retired = await CreateCachedFileAsync(fixture, payload, 600);
		BlockPayloadStorage.PayloadFile live = await CreateCachedFileAsync(fixture, payload, 300);
		retired.Acquire();
		try
		{
			retired.Retire();
			await fixture.Storage.StartAsync(default);
			await WaitForAsync(() => fixture.Storage.Statistics.ResidentBytes == 300 * payload.Length);
			Assert.AreEqual(2, fixture.Storage.Statistics.Files, "The captured reader must keep its backing file alive.");
			CollectionAssert.AreEqual(payload, await fixture.Storage.ReadAsync(retired, 0, payload.Length, BlockPayloadChecksum.Compute(payload), true, default));
			Assert.AreEqual(300L * payload.Length, fixture.Storage.Statistics.ResidentBytes, "A late read must not repopulate retired cache entries.");
			fixture.Storage.BeforeRead = () => Assert.Fail("Live cached rows should survive retirement of a different generation.");
			for (int row = 0; row < 300; row++)
			{
				CollectionAssert.AreEqual(payload, await fixture.Storage.ReadAsync(live, row * payload.Length, payload.Length, BlockPayloadChecksum.Compute(payload), true, default));
			}
		}
		finally
		{
			retired.Release();
			try
			{
				await WaitForAsync(() => fixture.Storage.Statistics.DiskBytes == live.DiskBytes);
			}
			finally
			{
				await fixture.Storage.StopAsync(default);
			}
		}
	}

	[TestMethod]
	public async Task RetirementAtEndOfBackgroundSweepIsNotLostAsync()
	{
		using Fixture fixture = new(cacheBytes: 1024 * 1024);
		byte[] payload = Payload(1, 40);
		BlockPayloadStorage.PayloadFile first = await CreateCachedFileAsync(fixture, payload, 400);
		BlockPayloadStorage.PayloadFile second = await CreateCachedFileAsync(fixture, payload, 400);
		using ManualResetEventSlim release = new();
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		int passes = 0;
		fixture.Storage.AfterBackgroundSweep = () =>
		{
			if (Interlocked.Increment(ref passes) == 1)
			{
				entered.SetResult();
				Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(10)));
			}
		};
		first.Retire();
		await fixture.Storage.StartAsync(default);
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.AreEqual(400L * payload.Length, fixture.Storage.Statistics.ResidentBytes);
			second.Retire();
			release.Set();
			await WaitForAsync(() => fixture.Storage.Statistics.ResidentBytes == 0 && fixture.Storage.Statistics.Files == 0);
		}
		finally
		{
			release.Set();
			await fixture.Storage.StopAsync(default);
		}
	}

	[TestMethod]
	public async Task CacheHitAtSweepCursorDoesNotSkipRetiredRowsAsync()
	{
		using Fixture fixture = new(cacheBytes: 1024 * 1024);
		byte[] payload = Payload(1, 40);
		BlockPayloadStorage.PayloadFile live = await CreateCachedFileAsync(fixture, payload, 600);
		BlockPayloadStorage.PayloadFile retired = await CreateCachedFileAsync(fixture, payload, 300);
		TaskCompletionSource swept = new(TaskCreationOptions.RunContinuationsAsynchronously);
		int batches = 0;
		fixture.Storage.AfterBackgroundSweepBatch = () =>
		{
			if (Interlocked.Increment(ref batches) == 1)
			{
				// The first batch leaves the cursor at row 256. A cache hit moves that node to the LRU tail.
				CollectionAssert.AreEqual(payload, fixture.Storage.ReadAsync(live, 256 * payload.Length, payload.Length, BlockPayloadChecksum.Compute(payload), true, default).AsTask().GetAwaiter().GetResult());
			}
		};
		fixture.Storage.AfterBackgroundSweep = () => swept.TrySetResult();
		retired.Retire();
		await fixture.Storage.StartAsync(default);
		try
		{
			await swept.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.AreEqual(600L * payload.Length, fixture.Storage.Statistics.ResidentBytes, "One complete pass must reach all retired entries even when cache hits move the cursor.");
		}
		finally
		{
			await fixture.Storage.StopAsync(default);
		}
	}

	[TestMethod]
	public async Task FailedBackgroundDeletionWaitsForTimerAndIdleExpiryStillRunsAsync()
	{
		using Fixture fixture = new();
		byte[] payload = Payload(1, 40);
		BlockPayloadStorage.PayloadFile retired = await CreateCachedFileAsync(fixture, payload, 1);
		BlockPayloadStorage.PayloadFile live = await CreateCachedFileAsync(fixture, payload, 1);
		int attempts = 0;
		fixture.Storage.BeforeDelete = () =>
		{
			Interlocked.Increment(ref attempts);
			throw new IOException("temporary cleanup failure");
		};
		TaskCompletionSource swept = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.AfterBackgroundSweep = () => swept.TrySetResult();
		retired.Retire();
		await fixture.Storage.StartAsync(default);
		try
		{
			await swept.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.AreEqual(retired.DiskBytes + live.DiskBytes, fixture.Storage.Statistics.DiskBytes);
			Assert.AreEqual((long)payload.Length, fixture.Storage.Statistics.ResidentBytes);
			await Task.Delay(100);
			Assert.AreEqual(1, Volatile.Read(ref attempts), "Failed deletion must not continually signal another immediate retry.");
			fixture.Storage.BeforeDelete = null;
			fixture.Clock.Advance(TimeSpan.FromHours(24));
			fixture.Clock.Tick();
			await WaitForAsync(() => fixture.Storage.Statistics.DiskBytes == live.DiskBytes && fixture.Storage.Statistics.ResidentBytes == 0);
		}
		finally
		{
			fixture.Storage.BeforeDelete = null;
			await fixture.Storage.StopAsync(default);
		}
	}

	[TestMethod]
	public async Task BackgroundSweepStopsBetweenBatchesAsync()
	{
		using Fixture fixture = new(cacheBytes: 1024 * 1024);
		BlockPayloadStorage.PayloadFile retired = await CreateCachedFileAsync(fixture, Payload(1, 40), 600);
		using ManualResetEventSlim release = new();
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.AfterBackgroundSweepBatch = () =>
		{
			entered.TrySetResult();
			Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(10)));
		};
		retired.Retire();
		await fixture.Storage.StartAsync(default);
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Task stopping = fixture.Storage.StopAsync(default);
			release.Set();
			await stopping.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.IsTrue(fixture.Storage.Statistics.ResidentBytes > 0, "Stopping should cancel the remaining scan batches.");
		}
		finally
		{
			release.Set();
			await fixture.Storage.StopAsync(default);
		}
	}

	[TestMethod]
	public async Task EvictedCacheCopyRemainsChargedUntilLastReaderAsync()
	{
		// Each 64-byte payload costs 320 bytes including its entry; two cannot fit.
		using Fixture fixture = new(cacheBytes: 639);
		byte[] first = Payload(1, 40), second = Payload(2, 40);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, first, DateTime.UtcNow), (2, second, DateTime.UtcNow)));
		using BlockPartitionStore.ReadLease one = fixture.Store.CaptureRead(Key(1))!;
		using BlockPartitionStore.ReadLease two = fixture.Store.CaptureRead(Key(2))!;
		await one.ReadAsync(true, default);
		using ManualResetEventSlim releaseFirst = new(), releaseSecond = new();
		TaskCompletionSource enteredFirst = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource enteredSecond = new(TaskCreationOptions.RunContinuationsAsynchronously);
		int copies = 0, misses = 0;
		fixture.Storage.BeforeRead = () => Interlocked.Increment(ref misses);
		fixture.Storage.BeforeCacheReadCopy = () =>
		{
			bool firstReader = Interlocked.Increment(ref copies) == 1;
			(firstReader ? enteredFirst : enteredSecond).SetResult();
			Assert.IsTrue((firstReader ? releaseFirst : releaseSecond).Wait(TimeSpan.FromSeconds(10)));
		};
		Task<DataStorePartitionValue> readFirst = Task.Run(async () => await one.ReadAsync(true, default));
		Task<DataStorePartitionValue>? readSecond = null;
		try
		{
			await enteredFirst.Task.WaitAsync(TimeSpan.FromSeconds(10));
			readSecond = Task.Run(async () => await one.ReadAsync(true, default));
			await enteredSecond.Task.WaitAsync(TimeSpan.FromSeconds(10));
			fixture.Storage.BeforeCacheReadCopy = null;
			for (int i = 0; i < 2; i++)
			{
				CollectionAssert.AreEqual(second, (await two.ReadAsync(true, default).AsTask().WaitAsync(TimeSpan.FromSeconds(10))).GetFirstRow());
				Assert.AreEqual((long)first.Length, fixture.Storage.Statistics.ResidentBytes);
			}
			Assert.AreEqual(2, misses, "Pinned entry overhead must count toward admission even after eviction.");
			releaseFirst.Set();
			CollectionAssert.AreEqual(first, (await readFirst).GetFirstRow());
			Assert.AreEqual((long)first.Length, fixture.Storage.Statistics.ResidentBytes, "The other copying reader still owns the evicted array.");
			releaseSecond.Set();
			CollectionAssert.AreEqual(first, (await readSecond).GetFirstRow());
			Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
			await two.ReadAsync(true, default);
			await two.ReadAsync(true, default);
			Assert.AreEqual(3, misses, "Cache admission should resume after the final reader releases its charge.");
			Assert.AreEqual((long)second.Length, fixture.Storage.Statistics.ResidentBytes);
		}
		finally
		{
			releaseFirst.Set();
			releaseSecond.Set();
			await readFirst;
			if (readSecond != null)
			{
				await readSecond;
			}
		}
	}

	[TestMethod]
	[DataRow("idle")]
	[DataRow("retire")]
	[DataRow("shutdown")]
	public async Task CacheCopySurvivesConcurrentRemovalAsync(string removal)
	{
		using Fixture fixture = new();
		byte[] payload = Payload(1, 40);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, payload, DateTime.UtcNow)));
		using BlockPartitionStore.ReadLease captured = fixture.Store.CaptureRead(Key(1))!;
		await captured.ReadAsync(true, default);
		using ManualResetEventSlim release = new();
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.BeforeCacheReadCopy = () =>
		{
			entered.SetResult();
			Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<DataStorePartitionValue> read = Task.Run(async () => await captured.ReadAsync(true, default));
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			await Task.Run(() =>
			{
				switch (removal)
				{
					case "idle":
						fixture.Clock.Advance(TimeSpan.FromHours(24));
						break;
					case "retire":
						fixture.Store.Clear();
						break;
					case "shutdown":
						fixture.Storage.Dispose();
						break;
				}
				fixture.Storage.Sweep();
			}).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.AreEqual((long)payload.Length, fixture.Storage.Statistics.ResidentBytes);
			Assert.AreEqual(1, fixture.Storage.Statistics.Files, "The read lease still retains its serving file.");
			release.Set();
			CollectionAssert.AreEqual(payload, (await read).GetFirstRow());
			Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
		}
		finally
		{
			release.Set();
			await read;
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task FailedCacheCopyReleasesRetiredOwnershipAsync(bool cancel)
	{
		using Fixture fixture = new();
		using CancellationTokenSource cancellation = new();
		byte[] payload = Payload(1, 40);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, payload, DateTime.UtcNow)));
		using BlockPartitionStore.ReadLease captured = fixture.Store.CaptureRead(Key(1))!;
		await captured.ReadAsync(true, default);
		fixture.Storage.BeforeCacheReadCopy = () =>
		{
			fixture.Store.Clear();
			fixture.Storage.Sweep();
			Assert.AreEqual((long)payload.Length, fixture.Storage.Statistics.ResidentBytes);
			if (cancel)
			{
				cancellation.Cancel();
			}
			else
			{
				throw new InvalidOperationException("Injected cache copy failure.");
			}
		};
		if (cancel)
		{
			await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => captured.ReadAsync(true, cancellation.Token).AsTask());
		}
		else
		{
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => captured.ReadAsync(true, default).AsTask());
		}
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	public async Task ReplacementAndResponseMutationDoNotChangeCapturedCacheCopyAsync()
	{
		using Fixture fixture = new();
		byte[] oldPayload = Payload(1, 40), newPayload = Payload(2, 40);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, oldPayload, DateTime.UtcNow)));
		using BlockPartitionStore.ReadLease captured = fixture.Store.CaptureRead(Key(1))!;
		byte[] cold = (await captured.ReadAsync(true, default)).GetFirstRow();
		cold.AsSpan().Clear();
		byte[] hit = (await captured.ReadAsync(true, default)).GetFirstRow();
		CollectionAssert.AreEqual(oldPayload, hit);
		hit.AsSpan().Clear();
		using ManualResetEventSlim release = new();
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.BeforeCacheReadCopy = () =>
		{
			entered.SetResult();
			Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<DataStorePartitionValue> read = Task.Run(async () => await captured.ReadAsync(true, default));
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			fixture.Storage.BeforeCacheReadCopy = null;
			fixture.Store.Clear();
			await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, newPayload, DateTime.UtcNow)));
			fixture.Storage.Sweep();
			using BlockPartitionStore.ReadLease current = fixture.Store.CaptureRead(Key(1))!;
			CollectionAssert.AreEqual(newPayload, (await current.ReadAsync(true, default)).GetFirstRow());
			Assert.AreEqual((long)oldPayload.Length + newPayload.Length, fixture.Storage.Statistics.ResidentBytes);
			release.Set();
			CollectionAssert.AreEqual(oldPayload, (await read).GetFirstRow());
			Assert.AreEqual((long)newPayload.Length, fixture.Storage.Statistics.ResidentBytes);
		}
		finally
		{
			release.Set();
			await read;
		}
	}

	[TestMethod]
	[DataRow(true, 4096L)]
	[DataRow(true, 0L)]
	[DataRow(false, 4096L)]
	[DataRow(false, 0L)]
	public async Task ConcurrentPayloadReadsShareIoAndReturnIndependentArraysAsync(bool foreground, long cacheBytes)
	{
		using Fixture fixture = new(cacheBytes: cacheBytes);
		byte[] payload = Payload(1, 40);
		BlockPayloadStorage.PayloadFile file = await CreateFileAsync(fixture, payload);
		BlockPayloadChecksum checksum = BlockPayloadChecksum.Compute(payload);
		using ManualResetEventSlim entered = new();
		using ManualResetEventSlim release = new();
		int reads = 0;
		fixture.Storage.BeforeRead = () =>
		{
			Interlocked.Increment(ref reads);
			entered.Set();
			Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(10)));
		};
		List<Task<byte[]>> requests = new() { Task.Run(async () => await fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, foreground, default)) };
		try
		{
			Assert.IsTrue(entered.Wait(TimeSpan.FromSeconds(10)));
			for (int i = 1; i < 16; i++)
			{
				requests.Add(fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, foreground, default).AsTask());
			}
			Assert.AreEqual(16, fixture.Storage.ReadStatistics.Requests);
			Assert.AreEqual(1, fixture.Storage.ReadStatistics.Inflight);
		}
		finally
		{
			release.Set();
		}
		byte[][] responses = await Task.WhenAll(requests).WaitAsync(TimeSpan.FromSeconds(10));
		Assert.AreEqual(1, reads, "Only the shared producer should read the file, even when caching is disabled.");
		foreach (byte[] response in responses)
		{
			CollectionAssert.AreEqual(payload, response);
			response[^1]++;
		}
		await WaitForAsync(() => fixture.Storage.ReadStatistics == (0, 0, 0L));
		Assert.AreEqual(foreground && cacheBytes != 0 ? payload.Length : 0, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	public async Task CacheIsRecheckedAfterMissAndAdmissionAsync()
	{
		using Fixture fixture = new();
		byte[] payload = Payload(1, 40);
		BlockPayloadStorage.PayloadFile file = await CreateFileAsync(fixture, payload);
		BlockPayloadChecksum checksum = BlockPayloadChecksum.Compute(payload);
		using ManualResetEventSlim missed = new();
		using ManualResetEventSlim release = new();
		int admissions = 0, reads = 0;
		fixture.Storage.BeforeReadAdmission = () =>
		{
			if (Interlocked.Increment(ref admissions) == 1)
			{
				missed.Set();
				Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(10)));
			}
		};
		fixture.Storage.BeforeRead = () => Interlocked.Increment(ref reads);
		Task<byte[]> delayed = Task.Run(async () => await fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, true, default));
		try
		{
			Assert.IsTrue(missed.Wait(TimeSpan.FromSeconds(10)));
			CollectionAssert.AreEqual(payload, await fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, true, default));
		}
		finally
		{
			release.Set();
		}
		CollectionAssert.AreEqual(payload, await delayed.WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.AreEqual(2, admissions);
		Assert.AreEqual(1, reads, "A payload cached after the original miss must avoid another file read.");
		await WaitForAsync(() => fixture.Storage.ReadStatistics == (0, 0, 0L));
	}

	[TestMethod]
	public async Task CancelingReadInitiatorPreservesJoinedReaderAndRetiredFileAsync()
	{
		using Fixture fixture = new(cacheBytes: 0);
		byte[] payload = Payload(1, 40);
		BlockPayloadStorage.PayloadFile file = await CreateFileAsync(fixture, payload);
		BlockPayloadChecksum checksum = BlockPayloadChecksum.Compute(payload);
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		using CancellationTokenSource cancellation = new();
		fixture.Storage.BeforeReadAsync = _ =>
		{
			entered.TrySetResult();
			return release.Task;
		};
		Task<byte[]> initiator = fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, true, cancellation.Token).AsTask();
		Task<byte[]>? joined = null;
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			joined = fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, true, default).AsTask();
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => initiator);
			file.Retire();
			fixture.Storage.Sweep();
			Assert.IsTrue(File.Exists(file.Path));
			Assert.IsFalse(joined.IsCompleted);
		}
		finally
		{
			release.TrySetResult();
		}
		CollectionAssert.AreEqual(payload, await joined!.WaitAsync(TimeSpan.FromSeconds(10)));
		await WaitForAsync(() => fixture.Storage.ReadStatistics == (0, 0, 0L));
		fixture.Storage.Sweep();
		Assert.IsFalse(File.Exists(file.Path));
	}

	[TestMethod]
	public async Task CancelingAllQueuedReadersReleasesSharedAdmissionAsync()
	{
		using Fixture fixture = new(cacheBytes: 0, maxQueuedReads: 2);
		byte[] payload = Payload(1, 40);
		BlockPayloadStorage.PayloadFile first = await CreateFileAsync(fixture, payload);
		BlockPayloadStorage.PayloadFile second = await CreateFileAsync(fixture, payload);
		BlockPayloadChecksum checksum = BlockPayloadChecksum.Compute(payload);
		using ManualResetEventSlim entered = new();
		using ManualResetEventSlim release = new();
		fixture.Storage.BeforeRead = () =>
		{
			entered.Set();
			Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<byte[]> active = Task.Run(async () => await fixture.Storage.ReadAsync(first, 0, payload.Length, checksum, true, default));
		try
		{
			Assert.IsTrue(entered.Wait(TimeSpan.FromSeconds(10)));
			using CancellationTokenSource cancellation = new();
			Task<byte[]> waiting = fixture.Storage.ReadAsync(second, 0, payload.Length, checksum, true, cancellation.Token).AsTask();
			Task<byte[]> joined = fixture.Storage.ReadAsync(second, 0, payload.Length, checksum, true, cancellation.Token).AsTask();
			await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(async () => await fixture.Storage.ReadAsync(second, 0, payload.Length, checksum, true, default));
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => waiting);
			await Assert.ThrowsAsync<OperationCanceledException>(() => joined);
			await WaitForAsync(() => fixture.Storage.ReadStatistics.Requests == 1 && fixture.Storage.ReadStatistics.Inflight == 1);
			second.Retire();
			fixture.Storage.Sweep();
			Assert.IsFalse(File.Exists(second.Path));
		}
		finally
		{
			release.Set();
		}
		CollectionAssert.AreEqual(payload, await active.WaitAsync(TimeSpan.FromSeconds(10)));
		await WaitForAsync(() => fixture.Storage.ReadStatistics == (0, 0, 0L));
	}

	[TestMethod]
	public async Task SharedReadFailureReachesAllReadersAndCanRetryAsync()
	{
		using Fixture fixture = new(cacheBytes: 0);
		byte[] payload = Payload(1, 40);
		BlockPayloadStorage.PayloadFile file = await CreateFileAsync(fixture, payload);
		BlockPayloadChecksum checksum = BlockPayloadChecksum.Compute(payload);
		byte[] contents = await File.ReadAllBytesAsync(file.Path);
		byte[] corrupt = contents.AsSpan().ToArray();
		corrupt[^1]++;
		await File.WriteAllBytesAsync(file.Path, corrupt);
		using ManualResetEventSlim entered = new();
		using ManualResetEventSlim release = new();
		int reads = 0;
		fixture.Storage.BeforeRead = () =>
		{
			Interlocked.Increment(ref reads);
			entered.Set();
			Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<byte[]> first = Task.Run(async () => await fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, true, default));
		Task<byte[]>? second = null;
		try
		{
			Assert.IsTrue(entered.Wait(TimeSpan.FromSeconds(10)));
			second = fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, true, default).AsTask();
		}
		finally
		{
			release.Set();
		}
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(() => first);
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(() => second!);
		Assert.AreEqual(1, reads);
		await WaitForAsync(() => fixture.Storage.ReadStatistics == (0, 0, 0L));
		await File.WriteAllBytesAsync(file.Path, contents);
		CollectionAssert.AreEqual(payload, await fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, true, default));
		Assert.AreEqual(2, reads);
	}

	[TestMethod]
	public async Task SharedResultRemainsChargedUntilConsumerCopiesFinishAsync()
	{
		using Fixture fixture = new(cacheBytes: 0);
		byte[] payload = Payload(1, 40);
		BlockPayloadStorage.PayloadFile file = await CreateFileAsync(fixture, payload);
		using ManualResetEventSlim copying = new();
		using ManualResetEventSlim release = new();
		fixture.Storage.BeforeSharedReadCopy = () =>
		{
			copying.Set();
			Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<byte[]> read = Task.Run(async () => await fixture.Storage.ReadAsync(file, 0, payload.Length, BlockPayloadChecksum.Compute(payload), true, default));
		try
		{
			Assert.IsTrue(copying.Wait(TimeSpan.FromSeconds(10)));
			Assert.AreEqual(2L * payload.Length + BlockPayloadStorage.HeaderBytes, fixture.Storage.ReadStatistics.BufferBytes);
			file.Retire();
			fixture.Storage.Sweep();
			Assert.IsTrue(File.Exists(file.Path));
		}
		finally
		{
			release.Set();
		}
		CollectionAssert.AreEqual(payload, await read.WaitAsync(TimeSpan.FromSeconds(10)));
		await WaitForAsync(() => fixture.Storage.ReadStatistics == (0, 0, 0L));
		fixture.Storage.Sweep();
		Assert.IsFalse(File.Exists(file.Path));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task DifferentPayloadMetadataAvoidsOldFileReadAsync(bool differentLength)
	{
		using Fixture fixture = new();
		byte[] original = Payload(1, 40);
		byte[] changed = Payload(1, differentLength ? 41 : 40);
		changed[^1]++;
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, original, DateTime.UtcNow)));
		fixture.Storage.BeforeRead = () => Assert.Fail("Resident length/checksum differences prove inequality without reading old bytes.");
		using BlockPartitionStore.WriteReservation write = await fixture.Store.ReserveWriteAsync(Key(1), changed, default);
		Assert.IsNull(write.MatchingPayloadWriteTimeUtc);
		write.Publish(new DataStorePartitionValue(changed, false));
		using BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(1))!;
		CollectionAssert.AreEqual(changed, read.ReadResident().GetFirstRow());
		Assert.IsFalse(read.IsFinalized);
		Assert.AreEqual((0, 0, 0L), fixture.Storage.ReadStatistics);
	}

	[TestMethod]
	public async Task MatchingChecksumStillRequiresExactBytesAsync()
	{
		using Fixture fixture = new();
		byte[] original = Payload(1, 40);
		byte[] changed = original.AsSpan().ToArray();
		changed[^1]++;
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, original, DateTime.UtcNow)));
		int reads = 0;
		fixture.Storage.BeforeRead = () => reads++;
		using BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(1))!;
		// Supply the resident checksum to simulate a collision in the incoming comparison fingerprint.
		Assert.IsFalse(await read.MatchesPayloadAsync(changed, BlockPayloadChecksum.Compute(original), default));
		Assert.IsTrue(await read.MatchesPayloadAsync(original, BlockPayloadChecksum.Compute(original), default));
		Assert.AreEqual(2, reads);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes, "Comparison misses must not populate the demand cache.");
	}

	[TestMethod]
	public async Task WriteComparisonUsesCacheWithoutRefreshingItsIdleLifetimeAsync()
	{
		using Fixture fixture = new();
		byte[] payload = Payload(1, 40);
		DateTime timestamp = DateTime.UtcNow;
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, payload, timestamp)));
		using BlockPartitionStore.ReadLease read = fixture.Store.CaptureRead(Key(1))!;
		CollectionAssert.AreEqual(payload, (await read.ReadAsync(true, default)).GetFirstRow());
		fixture.Clock.Advance(TimeSpan.FromHours(23));
		fixture.Storage.BeforeRead = () => Assert.Fail("A comparison should reuse already validated cache bytes.");
		using (BlockPartitionStore.WriteReservation write = await fixture.Store.ReserveWriteAsync(Key(1), payload, default))
		{
			Assert.AreEqual(timestamp, write.MatchingPayloadWriteTimeUtc);
			write.Publish(new DataStorePartitionValue(payload, false, timestamp));
		}
		fixture.Clock.Advance(TimeSpan.FromHours(2));
		int reads = 0;
		fixture.Storage.BeforeRead = () => reads++;
		CollectionAssert.AreEqual(payload, (await read.ReadAsync(true, default)).GetFirstRow());
		Assert.AreEqual(1, reads, "The comparison must not keep an otherwise idle cache entry resident.");
	}

	[TestMethod]
	public async Task WriteComparisonRevalidatesGenerationAfterSharedReadAsync()
	{
		using Fixture fixture = new();
		byte[] original = Payload(1, 40);
		byte[] replacement = Payload(2, 40);
		await fixture.Store.BulkLoadAsync<ReplayTestRecord>(EntriesAsync((1, original, DateTime.UtcNow)));
		using ManualResetEventSlim entered = new();
		using ManualResetEventSlim release = new();
		fixture.Storage.BeforeRead = () =>
		{
			entered.Set();
			Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(10)));
		};
		Task<BlockPartitionStore.WriteReservation> comparison = Task.Run(async () => await fixture.Store.ReserveWriteAsync(Key(1), original, default));
		try
		{
			Assert.IsTrue(entered.Wait(TimeSpan.FromSeconds(10)));
			fixture.Store.Upsert(Key(1), new DataStorePartitionValue(replacement, false), deferMerge: true);
		}
		finally
		{
			release.Set();
		}
		using BlockPartitionStore.WriteReservation write = await comparison.WaitAsync(TimeSpan.FromSeconds(10));
		Assert.IsNull(write.MatchingPayloadWriteTimeUtc, "A matching old generation must not suppress the replacement write.");
		write.Publish(new DataStorePartitionValue(original, true));
		using BlockPartitionStore.ReadLease current = fixture.Store.CaptureRead(Key(1))!;
		CollectionAssert.AreEqual(original, current.ReadResident().GetFirstRow());
	}

	[TestMethod]
	public async Task AbandonedReadRetainsAdmissionUntilIoStopsAsync()
	{
		using Fixture fixture = new(cacheBytes: 0, maxQueuedReads: 0);
		byte[] payload = Payload(1, 40);
		BlockPayloadStorage.PayloadFile file = await CreateFileAsync(fixture, payload);
		BlockPayloadChecksum checksum = BlockPayloadChecksum.Compute(payload);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.BeforeReadAsync = _ => release.Task;
		using CancellationTokenSource cancellation = new();
		Task<byte[]> read = fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, true, cancellation.Token).AsTask();
		try
		{
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => read);
			Assert.AreEqual(1, fixture.Storage.ReadStatistics.Requests);
			Assert.AreEqual(0, fixture.Storage.ReadStatistics.Inflight, "New readers cannot join an abandoned producer.");
			Assert.AreEqual(2L * payload.Length + BlockPayloadStorage.HeaderBytes, fixture.Storage.ReadStatistics.BufferBytes);
			await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(async () => await fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, true, default));
			file.Retire();
			fixture.Storage.Sweep();
			Assert.IsTrue(File.Exists(file.Path));
		}
		finally
		{
			release.TrySetResult();
		}
		await WaitForAsync(() => fixture.Storage.ReadStatistics == (0, 0, 0L));
		fixture.Storage.Sweep();
		Assert.IsFalse(File.Exists(file.Path));
	}

	[TestMethod]
	public async Task ForegroundReaderJoiningComparisonPopulatesCacheOnceAsync()
	{
		using Fixture fixture = new();
		byte[] payload = Payload(1, 40);
		BlockPayloadStorage.PayloadFile file = await CreateFileAsync(fixture, payload);
		BlockPayloadChecksum checksum = BlockPayloadChecksum.Compute(payload);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.BeforeReadAsync = _ => release.Task;
		int reads = 0;
		fixture.Storage.BeforeRead = () => reads++;
		Task<byte[]> comparison = fixture.Storage.ReadWithoutCachePromotionAsync(file, 0, payload.Length, checksum, default).AsTask();
		Task<byte[]> foreground = fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, true, default).AsTask();
		release.TrySetResult();
		byte[][] results = await Task.WhenAll(comparison, foreground).WaitAsync(TimeSpan.FromSeconds(10));
		Assert.AreEqual(1, reads);
		Assert.AreEqual(payload.Length, fixture.Storage.Statistics.ResidentBytes);
		Assert.AreNotSame(results[0], results[1]);
		CollectionAssert.AreEqual(payload, await fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, false, default));
		Assert.AreEqual(2, reads, "Maintenance-only reads continue to bypass the demand cache.");
	}

	[TestMethod]
	[DataRow("generation")]
	[DataRow("offset")]
	[DataRow("length")]
	[DataRow("checksum")]
	public async Task SharedReadsPreservePayloadIdentityAsync(string difference)
	{
		using Fixture fixture = new(cacheBytes: 0);
		byte[] payload = Payload(1, 40);
		byte[] combined = payload.Concat(payload).ToArray();
		BlockPayloadStorage.PayloadFile file = await CreateFileAsync(fixture, combined);
		BlockPayloadStorage.PayloadFile other = difference == "generation" ? await CreateFileAsync(fixture, combined) : file;
		BlockPayloadChecksum checksum = BlockPayloadChecksum.Compute(payload);
		int offset = difference == "offset" ? payload.Length : 0;
		int length = difference == "length" ? payload.Length / 2 : payload.Length;
		BlockPayloadChecksum otherChecksum = difference == "checksum" ? new(checksum.Value ^ 1) : BlockPayloadChecksum.Compute(payload.AsSpan(0, length));
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.BeforeReadAsync = _ => release.Task;
		int reads = 0;
		fixture.Storage.BeforeRead = () => reads++;
		Task<byte[]> first = fixture.Storage.ReadAsync(file, 0, payload.Length, checksum, true, default).AsTask();
		Task<byte[]> second = fixture.Storage.ReadAsync(other, offset, length, otherChecksum, true, default).AsTask();
		try
		{
			Assert.AreEqual(2, fixture.Storage.ReadStatistics.Inflight);
		}
		finally
		{
			release.TrySetResult();
		}
		CollectionAssert.AreEqual(payload, await first.WaitAsync(TimeSpan.FromSeconds(10)));
		if (difference == "checksum")
		{
			await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(() => second);
		}
		else
		{
			CollectionAssert.AreEqual(payload.AsSpan(0, length).ToArray(), await second.WaitAsync(TimeSpan.FromSeconds(10)));
		}
		Assert.AreEqual(2, reads);
		await WaitForAsync(() => fixture.Storage.ReadStatistics == (0, 0, 0L));
	}

	private static async Task<BlockPayloadStorage.PayloadFile> CreateFileAsync(Fixture fixture, byte[] payload)
	{
		await using BlockPayloadStorage.Writer writer = await fixture.Storage.CreateAsync(payload.Length, default);
		await writer.Stream.WriteAsync(payload);
		return await writer.CompleteAsync(default);
	}

	private static async Task<BlockPayloadStorage.PayloadFile> CreateCachedFileAsync(Fixture fixture, byte[] payload, int rows)
	{
		await using BlockPayloadStorage.Writer writer = await fixture.Storage.CreateAsync(rows * payload.Length, default);
		for (int row = 0; row < rows; row++)
		{
			await writer.Stream.WriteAsync(payload);
		}
		BlockPayloadStorage.PayloadFile file = await writer.CompleteAsync(default);
		for (int row = 0; row < rows; row++)
		{
			CollectionAssert.AreEqual(payload, await fixture.Storage.ReadAsync(file, row * payload.Length, payload.Length, BlockPayloadChecksum.Compute(payload), true, default));
		}
		return file;
	}

	private static async Task WaitForAsync(Func<bool> condition)
	{
		using CancellationTokenSource timeout = new(TimeSpan.FromSeconds(10));
		while (!condition())
		{
			await Task.Delay(10, timeout.Token);
		}
	}

	private static byte[] Payload(byte seed, int inlineBytes)
	{
		byte[] payload = new byte[24 + inlineBytes];
		payload.AsSpan().Fill(seed);
		BinaryPrimitives.WriteInt32LittleEndian(payload.AsSpan(20), inlineBytes);
		return payload;
	}
	private static DataStorePartitionKey NumberedKey(int value)
	{
		byte[] bytes = new byte[20];
		BinaryPrimitives.WriteInt32BigEndian(bytes, value);
		return new(bytes);
	}

	private static DataStorePartitionKey Key(byte value)
	{
		byte[] bytes = new byte[20];
		bytes[^1] = value;
		return new(bytes);
	}
	private static async IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> EntriesAsync(
		params (byte Key, byte[] Payload, DateTime Timestamp)[] entries)
	{
		await Task.CompletedTask;
		foreach ((byte key, byte[] payload, DateTime timestamp) in entries)
		{
			yield return (Key(key), new DataStorePartitionValue(payload, true, timestamp));
		}
	}

	private sealed class TestClock : TimeProvider
	{
		private long _ticks;
		private Action? _tick;
		public override long TimestampFrequency => TimeSpan.TicksPerSecond;
		public override long GetTimestamp() => _ticks;
		internal void Advance(TimeSpan elapsed) => _ticks += elapsed.Ticks;
		public override ITimer CreateTimer(TimerCallback callback, object? state, TimeSpan dueTime, TimeSpan period)
		{
			Volatile.Write(ref _tick, () => callback(state));
			return TimeProvider.System.CreateTimer(callback, state, Timeout.InfiniteTimeSpan, Timeout.InfiniteTimeSpan);
		}
		internal void Tick() => Volatile.Read(ref _tick)!.Invoke();
	}
	private static void AssertColdWriteBufferReturned(BlockMaintenanceBudget budget, byte[] expected)
	{
		byte[] actual = budget.RentColdWriteBuffer();
		try
		{
			Assert.AreSame(expected, actual, "The single pooled output buffer must be returned after packing finishes.");
		}
		finally
		{
			budget.ReturnColdWriteBuffer(actual);
		}
	}

	private sealed class Fixture : IDisposable
	{
		internal string Root { get; } = Path.Combine(Path.GetTempPath(), "jupiter-paging-tests", Guid.NewGuid().ToString("N"));
		internal string SpoolRoot => Root + "-spools";
		internal DataStoreSettings Settings { get; }
		internal TestClock Clock { get; } = new();
		internal BlockPayloadStorage Storage { get; }
		internal BlockPartitionStore Store { get; }
		internal BlockMaintenanceBudget Budget { get; }
		internal BlockMaintenanceService? Coordinator { get; }
		internal Fixture(long? diskBytes = null, long cacheBytes = 4096, bool captureRefMetadata = true,
			int targetBlockBytes = 128, int maxBlockRecords = 3, PayloadHeaderValidator? validatePayloadHeader = null, int maxQueuedReads = 128, bool coordinated = false, long maxPendingBytes = 1024, int maxPendingEntries = 100,
			bool handoffToReaders = false, int maxPublishRecords = 65536, TimeSpan? readerWaitLimit = null)
		{
			Settings = new()
			{
				BlockPartitions = new()
				{
					Enabled = true,
					PayloadPaging = new() { Enabled = true, RootDir = Root, MaxResidentBytes = cacheBytes, MaxConcurrentReads = 1, MaxQueuedReads = maxQueuedReads },
				},
			};
			if (diskBytes.HasValue)
			{
				Settings.BlockPartitions.PayloadPaging.MaxDiskBytes = diskBytes.Value;
			}
			IOptionsMonitor<DataStoreSettings> options = Mock.Of<IOptionsMonitor<DataStoreSettings>>(o => o.CurrentValue == Settings);
			Coordinator = coordinated ? new(options, NullLogger<BlockMaintenanceService>.Instance) { RetryInterval = TimeSpan.Zero, ReaderHandoffWaitLimit = readerWaitLimit ?? TimeSpan.FromMilliseconds(100) } : null;
			Budget = Coordinator?.Budget ?? new();
			BufferedPayloadOptions buffers = new() { FilesystemTempPayloadRoot = SpoolRoot };
			Storage = new(options, Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(o => o.CurrentValue == buffers), NullLogger<BlockPayloadStorage>.Instance) { Clock = Clock };
			Store = new(options, new BlockPartitionStoreOptions { PagePayloads = true, PayloadHeaderLength = captureRefMetadata ? DataStoreRefRecord.PayloadHeaderLength : 0, ValidatePayloadHeader = validatePayloadHeader ?? (captureRefMetadata ? DataStoreRefRecord.ValidatePayloadHeader : null), TargetBlockBytes = targetBlockBytes, MaxBlockRecords = maxBlockRecords, MaxPendingBytes = maxPendingBytes, MaxPendingEntries = maxPendingEntries, HandoffToReaders = handoffToReaders, MaxPublishRecords = maxPublishRecords }, Budget, Coordinator, Storage);
		}
		public void Dispose()
		{
			Store.Clear();
			Storage.Sweep();
			Storage.Dispose();
			Coordinator?.Dispose();
			Directory.Delete(Root, true);
			if (Directory.Exists(SpoolRoot))
			{
				Directory.Delete(SpoolRoot, true);
			}
		}
	}
}
