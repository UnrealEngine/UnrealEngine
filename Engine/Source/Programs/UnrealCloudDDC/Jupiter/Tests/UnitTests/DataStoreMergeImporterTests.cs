// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;
using StackExchange.Redis;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class DataStoreMergeImporterTests
{
	private static readonly KeyspaceId Keyspace = new("merge-import");
	private static readonly DataStorePartitionKey Key = DataStoreRefRecord.GetPartitionKey(RefId.FromName("key"));
	private static readonly TimeSpan Timeout = TimeSpan.FromSeconds(10);

	private static DataStoreRefRecord Record(byte version, bool finalized = false)
	{
		byte[] id = new byte[12];
		id[^1] = version;
		return new(BlobId.FromBlob(new byte[] { version }), new byte[] { version })
		{
			Metadata = new(new CbObjectId(id), DateTime.UtcNow.AddDays(-8).Ticks, false, finalized),
		};
	}

	private static byte[] Segment(params byte[][] records)
	{
		using MemoryStream stream = new();
		new CbObjectStreamHeader().WriteToStream(stream);
		using BinaryWriter writer = new(stream);
		foreach (byte[] record in records)
		{
			writer.Write(Key.ToByteArray());
			writer.Write(record.Length);
			writer.Write(record);
		}
		return stream.ToArray();
	}

	private static DataStoreSegmentReplicationLogEvent Event(byte[] bytes, string prefix = "bucket")
		=> new(Keyspace, TableType.Ref, prefix, DataStoreSegmentId.NewId(), bytes.Length);

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task NoOpImportsPreserveAgedStateAndColdPayloadsAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreRefRecord resident = Record(2, true);
		fixture.RefLog.Seed(DataStoreRefRecord.Serialize(resident));
		DataStoreRefRecord older = Record(1, true) with { Metadata = Record(1, true).Metadata.Refresh(DateTime.UtcNow) };
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(older));
		DataStoreSegmentReplicationLogEvent source = Event(bytes);
		Assert.IsTrue(await fixture.ImportAsync(source, bytes));
		Assert.AreEqual(0, fixture.RefLog.Appends);
		Assert.AreEqual(1, fixture.ReceiptAppends);
		Assert.IsFalse(await fixture.ImportAsync(source, bytes));
		Assert.AreEqual(1, fixture.Downloads);
		Assert.IsTrue(await fixture.ImportAsync(Event(bytes), bytes), "Repacking has a new physical identity.");
		Assert.AreEqual(0, fixture.RefLog.Appends);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
		DataStoreRefRecord refreshed = resident with { Metadata = resident.Metadata.Refresh(DateTime.UtcNow) };
		bytes = Segment(DataStoreRefRecord.Serialize(refreshed));
		Assert.IsTrue(await fixture.ImportAsync(Event(bytes), bytes));
		Assert.AreEqual(refreshed.Metadata, (await fixture.ReadAsync()).Metadata);
		DataStoreRefRecord tombstone = Record(3) with { BlobHash = default, Blob = Array.Empty<byte>(), Metadata = Record(3).Metadata with { IsDeleted = true } };
		bytes = Segment(DataStoreRefRecord.Serialize(tombstone));
		Assert.IsTrue(await fixture.ImportAsync(Event(bytes), bytes));
		Assert.IsNull(await fixture.Refs.FindAsync(Keyspace, "bucket", Key));
		Assert.AreEqual(0, await fixture.Refs.EnumerateKeysAsync(Keyspace, "bucket", default).CountAsync());
		bytes = Segment(DataStoreRefRecord.Serialize(resident));
		Assert.IsTrue(await fixture.ImportAsync(Event(bytes), bytes));
		Assert.AreEqual(2, fixture.RefLog.Appends, "An older live record cannot replace a retained tombstone.");
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	public async Task MergeOutcomesSurviveReceiptFailureButExcludeReceiptSkipsAsync()
	{
		await using Fixture fixture = new(1);
		DataStoreRefRecord updated = Record(2);
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(Record(1)), DataStoreRefRecord.Serialize(updated), DataStoreRefRecord.Serialize(updated));
		DataStoreSegmentReplicationLogEvent source = Event(bytes);
		List<DataStoreMergeOutcome> outcomes = new();
		fixture.ReceiptFailure = true;
		await Assert.ThrowsExactlyAsync<IOException>(() => fixture.ImportAsync(source, bytes, onRecordMerged: outcomes.Add));
		CollectionAssert.AreEqual(new[] { DataStoreMergeOutcome.Inserted, DataStoreMergeOutcome.Updated, DataStoreMergeOutcome.NoOp }, outcomes);
		Assert.AreEqual(0, fixture.ReceiptAppends);
		fixture.ReceiptFailure = false;
		outcomes.Clear();
		Assert.IsTrue(await fixture.ImportAsync(source, bytes, onRecordMerged: outcomes.Add));
		CollectionAssert.AreEqual(new[] { DataStoreMergeOutcome.NoOp, DataStoreMergeOutcome.NoOp, DataStoreMergeOutcome.NoOp }, outcomes);
		outcomes.Clear();
		Assert.IsFalse(await fixture.ImportAsync(source, bytes, onRecordMerged: outcomes.Add));
		Assert.HasCount(0, outcomes);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ReplacingTombstoneCountsAsUpdateAsync(bool recentOnly)
	{
		await using Fixture fixture = new(1);
		DataStoreRefRecord deleted = Record(1) with { BlobHash = default, Blob = Array.Empty<byte>(), Metadata = Record(1).Metadata with { IsDeleted = true } };
		byte[] tombstone = DataStoreRefRecord.Serialize(deleted);
		if (recentOnly)
		{
			fixture.RefLog.Recent[Key] = tombstone;
		}
		else
		{
			fixture.RefLog.Seed(tombstone);
		}
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(Record(2)));
		List<DataStoreMergeOutcome> outcomes = new();
		Assert.IsTrue(await fixture.ImportAsync(Event(bytes), bytes, onRecordMerged: outcomes.Add));
		CollectionAssert.AreEqual(new[] { DataStoreMergeOutcome.Updated }, outcomes);
	}

	[TestMethod]
	public async Task CanceledImportOnlyReportsAcknowledgedRecordsAsync()
	{
		await using Fixture fixture = new(1);
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(Record(1)), DataStoreRefRecord.Serialize(Record(2)));
		List<DataStoreMergeOutcome> outcomes = new();
		using CancellationTokenSource cancellation = new();
		await Assert.ThrowsAsync<OperationCanceledException>(() => fixture.ImportAsync(Event(bytes), bytes, onRecordMerged: outcome =>
		{
			outcomes.Add(outcome);
			cancellation.Cancel();
		}, token: cancellation.Token));
		CollectionAssert.AreEqual(new[] { DataStoreMergeOutcome.Inserted }, outcomes);
		Assert.AreEqual(0, fixture.ReceiptAppends);
	}

	private static DataStoreSegmentReplicationLogEvent CidEvent(byte[] bytes)
		=> new(Keyspace, TableType.Cid, "bucket", DataStoreSegmentId.NewId(), bytes.Length);

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task CidImportsInsertOnceAndRetryUncertainAcknowledgementsAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreCidRecord record = new(BlobId.FromBlob(new byte[] { 1 }));
		byte[] bytes = Segment(DataStoreCidRecord.Serialize(record));
		DataStoreSegmentReplicationLogEvent source = CidEvent(bytes);
		fixture.CidLog.AfterAppend = () => throw new IOException("CID acknowledgement lost");
		await Assert.ThrowsExactlyAsync<IOException>(() => fixture.ImportAsync(source, bytes));
		Assert.AreEqual(0, fixture.ReceiptAppends);
		fixture.CidLog.AfterAppend = null;
		Assert.IsTrue(await fixture.ImportAsync(source, bytes));
		Assert.AreEqual(1, fixture.CidLog.Appends);
		Assert.AreEqual(1, fixture.ReceiptAppends);
		Assert.IsFalse(await fixture.ImportAsync(source, bytes));
		Assert.IsTrue(await fixture.ImportAsync(CidEvent(bytes), bytes), "A repacked segment gets its own receipt without rewriting the CID.");
		Assert.AreEqual(1, fixture.CidLog.Appends);
		DataStorePartitionValue value = (await fixture.Cids.ReadWithoutRefreshAsync(Keyspace, "bucket", Key, default))!.Value;
		value.AsObject(out DataStoreCidRecord actual);
		Assert.AreEqual(record, actual);
	}

	[TestMethod]
	[DataRow(0, false)]
	[DataRow(1, false)]
	[DataRow(2, false)]
	[DataRow(3, false)]
	[DataRow(0, true)]
	[DataRow(1, true)]
	[DataRow(2, true)]
	[DataRow(3, true)]
	public async Task ExistingCidImportsDoNotRewriteOrRefreshAsync(int engine, bool recentOnly)
	{
		await using Fixture fixture = new(engine);
		DataStoreCidRecord existing = new(BlobId.FromBlob(new byte[] { 1 }));
		if (recentOnly)
		{
			fixture.CidLog.Recent[Key] = DataStoreCidRecord.Serialize(existing);
		}
		else
		{
			fixture.CidLog.Seed(DataStoreCidRecord.Serialize(existing));
		}
		DataStorePartitionValue before = (await fixture.Cids.ReadWithoutRefreshAsync(Keyspace, "bucket", Key, default))!.Value;
		byte[] bytes = Segment(DataStoreCidRecord.Serialize(existing), DataStoreCidRecord.Serialize(new(BlobId.FromBlob(new byte[] { 2 }))));
		Assert.IsTrue(await fixture.ImportAsync(CidEvent(bytes), bytes));
		Assert.AreEqual(0, fixture.CidLog.Appends, "Even a different incoming mapping cannot replace an existing immutable CID.");
		Assert.AreEqual(1, fixture.ReceiptAppends);
		DataStorePartitionValue after = (await fixture.Cids.ReadWithoutRefreshAsync(Keyspace, "bucket", Key, default))!.Value;
		after.AsObject(out DataStoreCidRecord actual);
		Assert.AreEqual(existing, actual);
		if (!recentOnly)
		{
			Assert.AreEqual(before.LastLogWriteTimeUtc, after.LastLogWriteTimeUtc);
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(23)]
	[DataRow(25)]
	public async Task MalformedCidCannotCompleteItsSegmentAsync(int length)
	{
		await using Fixture fixture = new(1);
		byte[] bytes = Segment(new byte[length]);
		await Assert.ThrowsExactlyAsync<InvalidDataException>(() => fixture.ImportAsync(CidEvent(bytes), bytes));
		Assert.AreEqual(0, fixture.CidLog.Appends);
		Assert.AreEqual(0, fixture.ReceiptAppends);
	}

	[TestMethod]
	public async Task ObservedRedisStatePreventsStaleImportAndPreservesFlagsAsync()
	{
		await using Fixture fixture = new(1);
		fixture.RefLog.Seed(DataStoreRefRecord.Serialize(Record(1)));
		DataStoreRefRecord recent = Record(3);
		fixture.RefLog.Recent[Key] = DataStoreRefRecord.Serialize(recent);
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(Record(2)));
		await fixture.ImportAsync(Event(bytes), bytes);
		Assert.AreEqual(0, fixture.RefLog.Appends);
		bytes = Segment(DataStoreRefRecord.Serialize(Record(2, true)));
		await fixture.ImportAsync(Event(bytes), bytes);
		DataStoreRefRecord result = await fixture.ReadAsync();
		Assert.AreEqual(recent.BlobHash, result.BlobHash);
		Assert.AreEqual(recent.Metadata, result.Metadata);
		Assert.AreEqual(0, fixture.RefLog.Appends);
		bytes = Segment(DataStoreRefRecord.Serialize(recent with { Metadata = recent.Metadata with { IsFinalized = true } }));
		await fixture.ImportAsync(Event(bytes), bytes);
		Assert.AreEqual(recent.Metadata with { IsFinalized = true }, (await fixture.ReadAsync()).Metadata);
		Assert.AreEqual(1, fixture.RefLog.Appends);
	}

	[TestMethod]
	[DataRow(0, false, false)]
	[DataRow(0, false, true)]
	[DataRow(0, true, false)]
	[DataRow(0, true, true)]
	[DataRow(1, false, false)]
	[DataRow(1, false, true)]
	[DataRow(1, true, false)]
	[DataRow(1, true, true)]
	[DataRow(2, false, false)]
	[DataRow(2, false, true)]
	[DataRow(2, true, false)]
	[DataRow(2, true, true)]
	[DataRow(3, false, false)]
	[DataRow(3, false, true)]
	[DataRow(3, true, false)]
	[DataRow(3, true, true)]
	public async Task CombinedResidentAndRecentMetadataIsPersistedAsync(int engine, bool sameMutation, bool swap)
	{
		await using Fixture fixture = new(engine);
		DataStoreRefRecord newest = Record(3);
		DataStoreRefRecord finalized = sameMutation
			? newest with { Metadata = newest.Metadata with { FreshnessUtcTicks = newest.Metadata.FreshnessUtcTicks - TimeSpan.TicksPerDay, IsFinalized = true } }
			: Record(2, true) with { Metadata = Record(2, true).Metadata.Refresh(DateTime.UtcNow) };
		fixture.RefLog.Seed(DataStoreRefRecord.Serialize(swap ? finalized : newest));
		fixture.RefLog.Recent[Key] = DataStoreRefRecord.Serialize(swap ? newest : finalized);
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(Record(1)));
		DataStoreSegmentReplicationLogEvent source = Event(bytes);
		fixture.RefLog.BeforeAppend = () =>
		{
			Assert.AreEqual(0, fixture.ReceiptAppends, "Combined state must be acknowledged before the receipt.");
			return Task.CompletedTask;
		};
		Assert.IsTrue(await fixture.ImportAsync(source, bytes));
		Assert.AreEqual(sameMutation ? 1 : 0, fixture.RefLog.Appends, "Only complementary metadata for the same mutation needs a durable join.");
		Assert.AreEqual(1, fixture.ReceiptAppends);
		if (!sameMutation)
		{
			// No joined state was created: the importer leaves both complete observations untouched.
			CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(swap ? newest : finalized), fixture.RefLog.Recent[Key]);
			fixture.RefLog.Recent.Clear();
			Assert.AreEqual((swap ? finalized : newest).Metadata, (await fixture.ReadAsync()).Metadata);
			Assert.IsFalse(await fixture.ImportAsync(source, bytes));
			Assert.AreEqual(0, fixture.RefLog.Appends);
			return;
		}
		DataStoreRefRecord expected = newest with { Metadata = newest.Metadata with { IsFinalized = sameMutation } };
		DataStoreRefRecord actual = await fixture.ReadAsync();
		Assert.AreEqual(expected.BlobHash, actual.BlobHash);
		Assert.AreEqual(expected.Metadata, actual.Metadata);
		fixture.RefLog.Recent.Clear();
		Assert.AreEqual(expected.Metadata, (await fixture.ReadAsync()).Metadata, "Publish the joined resident record too.");
		fixture.RefLog.AllowFlush = true;
		Assert.IsTrue(await fixture.Tables.DehydratePrefixIfIdleAsync(TableType.Ref, Keyspace, "bucket", TimeSpan.Zero, default));
		Assert.AreEqual(expected.Metadata, (await fixture.ReadAsync()).Metadata, "Cold replay must retain the acknowledged join.");
		Assert.IsFalse(await fixture.ImportAsync(source, bytes));
		Assert.IsTrue(await fixture.ImportAsync(Event(bytes), bytes));
		Assert.AreEqual(sameMutation ? 1 : 0, fixture.RefLog.Appends, "A repacked source is a no-op after the joined state is durable.");
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	[DataRow(0, false)]
	[DataRow(0, true)]
	[DataRow(1, false)]
	[DataRow(1, true)]
	[DataRow(2, false)]
	[DataRow(2, true)]
	[DataRow(3, false)]
	[DataRow(3, true)]
	public async Task ObservedCompleteJoinDoesNotRewriteAsync(int engine, bool recentWins)
	{
		await using Fixture fixture = new(engine);
		DataStoreRefRecord complete = Record(3, true);
		DataStoreRefRecord older = Record(2);
		fixture.RefLog.Seed(DataStoreRefRecord.Serialize(recentWins ? older : complete));
		fixture.RefLog.Recent[Key] = DataStoreRefRecord.Serialize(recentWins ? complete : older);
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(Record(1)));
		Assert.IsTrue(await fixture.ImportAsync(Event(bytes), bytes));
		Assert.AreEqual(0, fixture.RefLog.Appends, "Do not rewrite state already covered by either observed record.");
		Assert.AreEqual(1, fixture.ReceiptAppends);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task CombinedMetadataRetriesUncertainAcknowledgementWithoutRewritingAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreRefRecord newest = Record(3);
		fixture.RefLog.Seed(DataStoreRefRecord.Serialize(newest));
		fixture.RefLog.Recent[Key] = DataStoreRefRecord.Serialize(newest with { Metadata = newest.Metadata with { FreshnessUtcTicks = newest.Metadata.FreshnessUtcTicks - 1, IsFinalized = true } });
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(Record(1)));
		DataStoreSegmentReplicationLogEvent source = Event(bytes);
		fixture.RefLog.AfterAppend = () => throw new IOException("Joined-state acknowledgement lost");
		await Assert.ThrowsExactlyAsync<IOException>(() => fixture.ImportAsync(source, bytes));
		Assert.AreEqual(1, fixture.RefLog.Appends);
		Assert.AreEqual(0, fixture.ReceiptAppends);
		fixture.RefLog.AfterAppend = null;
		Assert.IsTrue(await fixture.ImportAsync(source, bytes));
		Assert.AreEqual(1, fixture.RefLog.Appends);
		Assert.AreEqual(1, fixture.ReceiptAppends);
		Assert.AreEqual(newest.Metadata with { IsFinalized = true }, (await fixture.ReadAsync()).Metadata);
	}

	[TestMethod]
	public async Task LegacyConflictsKeepResidentAndNativeVersionsReplaceLegacyAsync()
	{
		await using Fixture fixture = new(1);
		DataStoreRefRecord legacy = new(BlobId.FromBlob(new byte[] { 1 }), new byte[] { 1 });
		fixture.RefLog.Seed(DataStoreRefRecord.Serialize(legacy));
		DataStoreRefRecord conflict = new(BlobId.FromBlob(new byte[] { 2 }), new byte[] { 2 });
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(conflict), Array.Empty<byte>());
		await fixture.ImportAsync(Event(bytes), bytes);
		Assert.AreEqual(0, fixture.RefLog.Appends);
		Assert.AreEqual(legacy.BlobHash, (await fixture.ReadAsync()).BlobHash);
		DataStoreRefRecord native = Record(1);
		bytes = Segment(DataStoreRefRecord.Serialize(native));
		await fixture.ImportAsync(Event(bytes), bytes);
		Assert.AreEqual(native.Metadata, (await fixture.ReadAsync()).Metadata);
		Assert.AreEqual(1, fixture.RefLog.Appends);
	}

	[TestMethod]
	public async Task ReceiptWaitsForDataAcknowledgementAndRetriesAnUncertainAppendAsync()
	{
		await using Fixture fixture = new(1);
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.RefLog.BeforeAppend = async () =>
		{
			entered.SetResult();
			await release.Task;
		};
		fixture.RefLog.AfterAppend = () => throw new IOException("Acknowledgement response lost");
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(Record(1)));
		DataStoreSegmentReplicationLogEvent source = Event(bytes);
		Task<bool> import = fixture.ImportAsync(source, bytes);
		await entered.Task.WaitAsync(Timeout);
		Assert.AreEqual(0, fixture.ReceiptAppends);
		release.SetResult();
		await Assert.ThrowsExactlyAsync<IOException>(() => import);
		Assert.AreEqual(0, fixture.ReceiptAppends);
		fixture.RefLog.BeforeAppend = null;
		fixture.RefLog.AfterAppend = null;
		Assert.IsTrue(await fixture.ImportAsync(source, bytes));
		Assert.AreEqual(1, fixture.RefLog.Appends, "The retry observes acknowledged Redis state.");
		Assert.AreEqual(1, fixture.ReceiptAppends);
	}

	[TestMethod]
	public async Task ReceiptFailureRetriesWithoutAnotherDataWriteAsync()
	{
		await using Fixture fixture = new(1);
		fixture.ReceiptFailure = true;
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(Record(1)));
		DataStoreSegmentReplicationLogEvent source = Event(bytes);
		await Assert.ThrowsExactlyAsync<IOException>(() => fixture.ImportAsync(source, bytes));
		Assert.AreEqual(1, fixture.RefLog.Appends);
		Assert.AreEqual(0, fixture.ReceiptAppends);
		fixture.ReceiptFailure = false;
		Assert.IsTrue(await fixture.ImportAsync(source, bytes));
		Assert.AreEqual(1, fixture.RefLog.Appends);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task InconsistentInlineHashWarnsAndImportsOriginalRecordAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreRefRecord inconsistent = Record(2, true) with { Blob = new byte[] { 99 } };
		byte[] original = DataStoreRefRecord.Serialize(inconsistent);
		DataStoreRefRecord last = Record(3);
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(Record(1)), original, DataStoreRefRecord.Serialize(last));
		DataStoreSegmentReplicationLogEvent source = Event(bytes);
		Assert.IsTrue(await fixture.ImportAsync(source, bytes));
		Assert.AreEqual(3, fixture.RefLog.Appends);
		CollectionAssert.AreEqual(original, fixture.RefLog.Entries[1].Item3, "Preserve the source hash, inline bytes and mutation metadata.");
		DataStoreRefRecord actual = await fixture.ReadAsync();
		Assert.AreEqual(last.BlobHash, actual.BlobHash);
		Assert.AreEqual(last.Metadata, actual.Metadata, "Records after the inconsistency must still be imported.");
		Assert.AreEqual(1, fixture.ReceiptAppends);
		fixture.Logger.Verify(logger => logger.Log(LogLevel.Warning, It.IsAny<EventId>(),
			It.Is<It.IsAnyType>((state, _) => state.ToString()!.Contains(Keyspace.ToString(), StringComparison.Ordinal)
				&& state.ToString()!.Contains("bucket", StringComparison.Ordinal)
				&& state.ToString()!.Contains(Key.ToString(), StringComparison.Ordinal)
				&& state.ToString()!.Contains(inconsistent.BlobHash.ToString(), StringComparison.Ordinal)
				&& state.ToString()!.Contains(BlobId.FromBlob(inconsistent.Blob).AsIoHash().ToString(), StringComparison.Ordinal)),
			It.IsAny<Exception?>(), It.IsAny<Func<It.IsAnyType, Exception?, string>>()), Times.Once);
		Assert.IsFalse(await fixture.ImportAsync(source, bytes));
		Assert.AreEqual(1, fixture.Downloads);
		Assert.AreEqual(3, fixture.RefLog.Appends);
		Assert.AreEqual(1, fixture.ReceiptAppends);
	}

	[TestMethod]
	[DataRow("size")]
	[DataRow("oversize")]
	[DataRow("header")]
	[DataRow("tail")]
	[DataRow("payload")]
	[DataRow("negative")]
	[DataRow("metadata")]
	[DataRow("conflict")]
	public async Task CorruptOrPartialSegmentsNeverGetReceiptsAsync(string corruption)
	{
		await using Fixture fixture = new(1);
		byte[] first = DataStoreRefRecord.Serialize(Record(1));
		byte[] second = DataStoreRefRecord.Serialize(Record(2));
		if (corruption == "metadata")
		{
			second[24] = 255;
		}
		if (corruption == "conflict")
		{
			second = DataStoreRefRecord.Serialize(Record(2) with { Metadata = Record(1).Metadata });
		}
		if (corruption == "oversize")
		{
			second = new byte[FilesystemDataStoreTableLog.MaxObjectSize + 1];
		}
		byte[] bytes = Segment(first, second);
		if (corruption == "header")
		{
			bytes[0] = 0;
		}
		if (corruption == "tail")
		{
			bytes = Segment(first).Concat(new byte[] { 0 }).ToArray();
		}
		if (corruption == "payload")
		{
			bytes = bytes[..^1];
		}
		if (corruption == "negative")
		{
			Array.Fill(bytes, (byte)255, 16 + 24 + first.Length + 20, 4);
		}
		DataStoreSegmentReplicationLogEvent source = Event(bytes);
		if (corruption == "size")
		{
			source.Size++;
		}
		await Assert.ThrowsAsync<Exception>(() => fixture.ImportAsync(source, bytes));
		Assert.AreEqual(0, fixture.ReceiptAppends);
		Assert.IsNotNull(fixture.LastDownload);
		Assert.IsFalse(File.Exists(fixture.LastDownload));
		bytes = Segment(first, DataStoreRefRecord.Serialize(Record(2)));
		source.Size = bytes.Length;
		Assert.IsTrue(await fixture.ImportAsync(source, bytes));
		Assert.AreEqual(2, (await fixture.ReadAsync()).Metadata.MutationId.ToByteArray()[^1]);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CancellationOrHandoverLeavesRetryablePartialWorkAsync(bool handover)
	{
		await using Fixture fixture = new(1);
		using CancellationTokenSource cancellation = new();
		fixture.RefLog.AfterAppend = async () =>
		{
			if (handover)
			{
				fixture.Leader = false;
			}
			else
			{
				await cancellation.CancelAsync();
			}
		};
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(Record(1)), DataStoreRefRecord.Serialize(Record(2)));
		DataStoreSegmentReplicationLogEvent source = Event(bytes);
		await Assert.ThrowsAsync<OperationCanceledException>(() => fixture.ImportAsync(source, bytes, token: cancellation.Token));
		Assert.AreEqual(1, fixture.RefLog.Appends);
		Assert.AreEqual(0, fixture.ReceiptAppends);
		fixture.RefLog.AfterAppend = null;
		fixture.Leader = true;
		using DataStoreMergeImporter successor = new(fixture.Tables);
		Assert.IsTrue(await successor.ImportAsync("source", source, (file, token) => fixture.DownloadAsync(file, bytes, token), null, default));
		Assert.AreEqual(2, fixture.RefLog.Appends);
	}

	[TestMethod]
	public async Task ImportsSerializePerDestinationPartitionAcrossSourcesAsync()
	{
		await using Fixture fixture = new(1);
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(Record(1)));
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		Task<bool> first = fixture.Importer.ImportAsync("first", Event(bytes), async (file, token) =>
		{
			entered.SetResult();
			await release.Task.WaitAsync(token);
			return await fixture.DownloadAsync(file, bytes, token);
		}, null, default);
		await entered.Task.WaitAsync(Timeout);
		int secondEntered = 0;
		Task<bool> second = fixture.Importer.ImportAsync("second", Event(bytes), (file, token) =>
		{
			Interlocked.Increment(ref secondEntered);
			return fixture.DownloadAsync(file, bytes, token);
		}, null, default);
		try
		{
			Assert.IsTrue(await fixture.ImportAsync(Event(bytes, "other"), bytes).WaitAsync(Timeout));
			Assert.AreEqual(0, secondEntered);
		}
		finally
		{
			release.SetResult();
			await Task.WhenAll(first, second).WaitAsync(Timeout);
		}
		Assert.AreEqual(1, fixture.RefLog.Appends);
	}

	[TestMethod]
	public async Task ReceiptExpiryAndAcceptedPendingDataLossRemainIndependentAsync()
	{
		await using Fixture fixture = new(1);
		byte[] bytes = Segment(DataStoreRefRecord.Serialize(Record(1)));
		DataStoreSegmentReplicationLogEvent source = Event(bytes);
		await fixture.ImportAsync(source, bytes);
		foreach (Log log in fixture.Logs.Values.Where(log => log.Type == TableType.ImportReceipt).ToArray())
		{
			log.AllowFlush = true;
			log.Entries.Clear();
			log.Recent.Clear();
			await fixture.Tables.RunGarbageCollectionAsync(log.Type, log.Keyspace, log.Prefix, default);
			Assert.IsTrue(await fixture.Tables.RebuildPrefixIfPendingAsync(log.Type, log.Keyspace, log.Prefix, default));
		}
		Assert.IsTrue(await fixture.ImportAsync(source, bytes));
		Assert.AreEqual(1, fixture.RefLog.Appends);
		fixture.RefLog.AllowFlush = true;
		fixture.RefLog.Entries.Clear();
		fixture.RefLog.Recent.Clear();
		Assert.IsTrue(await fixture.Tables.DehydratePrefixIfIdleAsync(TableType.Ref, Keyspace, "bucket", TimeSpan.Zero, default));
		Assert.IsFalse(await fixture.ImportAsync(source, bytes), "A surviving receipt does not promise an S3 data barrier.");
		Assert.IsNull(await fixture.Refs.ReadWithoutRefreshAsync(Keyspace, "bucket", Key, default));
	}

	[TestMethod]
	public void ReceiptIdentityIncludesEveryScopeComponent()
	{
		string[] components = { "source", "Ref", "namespace", "bucket", "segment" };
		HashSet<DataStorePartitionKey> keys = new() { DataStoreImportReceipt.CreateKey(components) };
		for (int i = 0; i < components.Length; i++)
		{
			string[] changed = components.ToArray();
			changed[i] += "x";
			Assert.IsTrue(keys.Add(DataStoreImportReceipt.CreateKey(changed)));
		}
		Assert.AreNotEqual(DataStoreImportReceipt.CreateKey("a/b", "c"), DataStoreImportReceipt.CreateKey("a", "b/c"));
		Assert.ThrowsExactly<InvalidDataException>(() => DataStoreImportReceipt.Deserialize(new byte[] { 0 }, out _));
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	public async Task RedisRecentPublicationRequiresPendingAndExpiryAcknowledgementsAsync(int failure)
	{
		TaskCompletionSource<RedisResult> pending = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		Mock<IDatabase> database = new();
		database.Setup(db => db.ScriptEvaluateAsync(It.IsAny<string>(), It.IsAny<RedisKey[]>(), It.IsAny<RedisValue[]>(), CommandFlags.None))
			.Callback(() => entered.TrySetResult()).Returns(pending.Task);
		database.Setup(db => db.StringSetAsync(It.IsAny<RedisKey>(), It.IsAny<RedisValue>(), It.IsAny<TimeSpan?>(), false, When.Always, CommandFlags.None)).ReturnsAsync(true);
		Mock<IConnectionMultiplexer> connection = new();
		connection.Setup(redis => redis.GetDatabase(It.IsAny<int>(), It.IsAny<object>())).Returns(database.Object);
		IOptionsMonitor<DataStoreSettings> settings = Mock.Of<IOptionsMonitor<DataStoreSettings>>(options => options.CurrentValue == new DataStoreSettings());
		ServiceCollection services = new();
		services.AddLogging();
		services.AddSingleton(settings);
		services.AddSingleton(Mock.Of<IOptionsMonitor<GCSettings>>(options => options.CurrentValue == new GCSettings()));
		services.AddSingleton(Mock.Of<IDataStoreObjectStore>());
		await using ServiceProvider provider = services.BuildServiceProvider();
		using RedisDataStoreTableLog log = new(provider, settings, connection.Object, NullLogger<RedisDataStoreTableLog>.Instance,
			TracerProvider.Default.GetTracer("redis-acknowledgements"), Mock.Of<ICloudEventPublisher>(), Mock.Of<ICloudEventSource>(), Keyspace, TableType.Ref, "bucket");
		typeof(RedisDataStoreTableLog).GetField("_currentSegmentId", BindingFlags.Instance | BindingFlags.NonPublic)!.SetValue(log, DataStoreSegmentId.NewId());
		Task append = log.InsertAsync(Key, DataStoreRefRecord.Serialize(Record(1)));
		await entered.Task.WaitAsync(Timeout);
		Assert.AreEqual(0, database.Invocations.Count(call => call.Method.Name == nameof(IDatabase.StringSetAsync)));
		if (failure == 1)
		{
			pending.SetException(new RedisException("Pending write/expiry acknowledgement failed"));
		}
		else
		{
			pending.SetResult(RedisResult.Create((RedisValue)(failure == 2 ? 0 : 1)));
		}
		if (failure == 0)
		{
			await append.WaitAsync(Timeout);
			Assert.AreEqual(1, database.Invocations.Count(call => call.Method.Name == nameof(IDatabase.StringSetAsync)));
		}
		else
		{
			await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => append.WaitAsync(Timeout));
			Assert.AreEqual(0, database.Invocations.Count(call => call.Method.Name == nameof(IDatabase.StringSetAsync)));
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task CheckpointMigrationRetriesFailedAcknowledgementsAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		ReplicationStateKey key = new(Keyspace.ToNamespaceId(), "checkpoint", ReplicatorVersion.DataStore, "source");
		fixture.Legacy.Setup(log => log.GetReplicatorStateAsync(key.Namespace, key.Name)).ReturnsAsync(new ReplicatorState { LastBucket = "old" });
		fixture.ReceiptFailure = true;
		await Assert.ThrowsExactlyAsync<IOException>(() => fixture.States.ReadAsync(key));
		fixture.ReceiptFailure = false;
		Assert.AreEqual("old", (await fixture.States.ReadAsync(key))!.LastBucket);
		fixture.Legacy.Verify(log => log.GetReplicatorStateAsync(key.Namespace, key.Name), Times.Exactly(2));
		Log checkpoint = fixture.Logs[(TableType.ImportReceipt, Keyspace, key.Prefix)];
		checkpoint.AfterAppend = () => throw new IOException("Acknowledgement response lost");
		await Assert.ThrowsExactlyAsync<IOException>(() => fixture.States.WriteAsync(key, "next"));
		checkpoint.AfterAppend = null;
		Assert.AreEqual("next", (await fixture.States.ReadAsync(key))!.LastBucket);
		fixture.Legacy.Verify(log => log.GetReplicatorStateAsync(key.Namespace, key.Name), Times.Exactly(2));
		fixture.Legacy.Verify(log => log.UpdateReplicatorStateAsync(It.IsAny<NamespaceId>(), It.IsAny<string>(), It.IsAny<ReplicatorState>()), Times.Never);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task CheckpointRewindMatchingResidentStateReplacesObservedRecentStateAsync(int engine)
	{
		await using Fixture fixture = new(engine, blobCheckpoints: true);
		ReplicationStateKey key = new(Keyspace.ToNamespaceId(), "checkpoint", ReplicatorVersion.Blobs, "source");
		await fixture.States.WriteAsync(key, "old");
		Log checkpoint = fixture.Logs[(TableType.ImportReceipt, Keyspace, key.Prefix)];
		checkpoint.Recent[key.Key] = DataStoreImportReceipt.Serialize(new() { IsCheckpoint = true, LastBucket = "newer", WriteId = Guid.NewGuid() });
		Assert.AreEqual("newer", (await fixture.States.ReadAsync(key))!.LastBucket);
		Assert.IsFalse(await fixture.States.WriteAsync(key, "stale", new ReplicatorState { LastBucket = "old" }));
		Assert.IsTrue(await fixture.States.WriteAsync(key, "old"));
		Assert.AreEqual(2, checkpoint.Appends, "A rewind must append even when its cursor matches stale resident state.");
		Assert.AreEqual("old", (await fixture.States.ReadAsync(key))!.LastBucket);
		Assert.AreEqual(0, fixture.LegacyResolutions, "Existing checkpoints must not even resolve the legacy backend.");
	}

	[TestMethod]
	[DataRow(false, null)]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, null)]
	[DataRow(true, false)]
	public async Task BlobCheckpointsDoNotResolveDataStoreWithoutOptInAsync(bool datastore, bool? blobCheckpoints)
	{
		DataStoreSettings settings = new() { Enabled = datastore };
		if (blobCheckpoints.HasValue)
		{
			settings.BlobReplicationCheckpointsEnabled = blobCheckpoints.Value;
		}
		ReplicationStateKey key = new(Keyspace.ToNamespaceId(), "checkpoint", ReplicatorVersion.Blobs, "source");
		Mock<IReplicationLog> legacy = new(MockBehavior.Strict);
		legacy.Setup(log => log.GetReplicatorStateAsync(key.Namespace, key.Name)).ReturnsAsync(new ReplicatorState { LastBucket = "old" });
		legacy.Setup(log => log.UpdateReplicatorStateAsync(key.Namespace, key.Name, It.Is<ReplicatorState>(state => state.LastBucket == "next"))).Returns(Task.CompletedTask);
		ServiceCollection services = new();
		services.AddSingleton(Mock.Of<IOptionsMonitor<DataStoreSettings>>(options => options.CurrentValue == settings));
		services.Configure<UnrealCloudDDCSettings>(options => options.ReplicationLogWriterImplementation = UnrealCloudDDCSettings.ReplicationLogWriterImplementations.Scylla);
		services.AddSingleton(legacy.Object);
		services.AddSingleton<IDataStoreTableService>(_ => throw new InvalidOperationException("Blob checkpoints must not resolve DataStore without an enabled opt-in."));
		services.AddSingleton<ReplicatorStateStore>();
		await using ServiceProvider provider = services.BuildServiceProvider();
		ReplicatorStateStore store = provider.GetRequiredService<ReplicatorStateStore>();
		Assert.AreEqual("old", (await store.ReadAsync(key))!.LastBucket);
		Assert.IsFalse(await store.WriteAsync(key, "stale", new ReplicatorState { LastBucket = "different" }));
		Assert.IsTrue(await store.WriteAsync(key, "next", new ReplicatorState { LastBucket = "old" }));
		legacy.Verify(log => log.UpdateReplicatorStateAsync(key.Namespace, key.Name, It.Is<ReplicatorState>(state => state.LastBucket == "next")), Times.Once);
	}

	private sealed class Fixture : IAsyncDisposable
	{
		private readonly ServiceProvider _provider;
		private readonly string _root = Path.Combine(Path.GetTempPath(), "jupiter-import-tests-" + Guid.NewGuid().ToString("N"));
		public ConcurrentDictionary<(TableType, KeyspaceId, string), Log> Logs { get; } = new();
		public bool ReceiptFailure { get; set; }
		public bool Leader { get; set; } = true;
		public int Downloads { get; private set; }
		public string? LastDownload { get; private set; }
		public DataStoreTableService Tables { get; }
		public DataStoreMergeImporter Importer { get; }
		public ReplicatorStateStore States { get; }
		public Mock<IReplicationLog> Legacy { get; } = new();
		public Mock<ILogger<DataStoreTableService>> Logger { get; } = new();
		public int LegacyResolutions { get; private set; }
		public DataStoreTable<DataStoreRefRecord> Refs => Tables.GetLocalTableByType<DataStoreRefRecord>();
		public DataStoreTable<DataStoreCidRecord> Cids => Tables.GetLocalTableByType<DataStoreCidRecord>();
		public Log CidLog => GetLog(Keyspace, TableType.Cid, "bucket");
		public Log RefLog => GetLog(Keyspace, TableType.Ref, "bucket");
		public int ReceiptAppends => Logs.Values.Where(log => log.Type == TableType.ImportReceipt).Sum(log => log.Appends);
		public BlockPayloadStorage Storage => _provider.GetRequiredService<BlockPayloadStorage>();
		public Fixture(int engine, bool blobCheckpoints = false)
		{
			DataStoreSettings settings = new()
			{
				Enabled = true, BlobReplicationCheckpointsEnabled = blobCheckpoints, CompactPartitionsEnabled = engine != 0, DehydrationEnabled = true,
				BlockPartitions = new() { Enabled = engine >= 2, PayloadPaging = new() { Enabled = engine == 3, RootDir = Path.Combine(_root, "payloads") } },
			};
			Mock<IDataStoreTableLogService> logs = new();
			logs.Setup(log => log.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>())).Returns((KeyspaceId keyspace, TableType type, string prefix) => GetLog(keyspace, type, prefix));
			ServiceCollection services = new();
			services.AddLogging();
			services.AddSingleton(Logger.Object);
			services.AddSingleton(Mock.Of<IOptionsMonitor<DataStoreSettings>>(options => options.CurrentValue == settings));
			services.Configure<BufferedPayloadOptions>(options => options.FilesystemTempPayloadRoot = Path.Combine(_root, "temp"));
			services.AddSingleton(logs.Object);
			services.AddSingleton<IDataStoreTableService, DataStoreTableService>();
			services.AddSingleton<ReplicatorStateStore>();
			services.Configure<UnrealCloudDDCSettings>(options => options.ReplicationLogWriterImplementation = UnrealCloudDDCSettings.ReplicationLogWriterImplementations.Scylla);
			services.AddSingleton<IReplicationLog>(_ =>
			{
				LegacyResolutions++;
				return Legacy.Object;
			});
			services.AddSingleton(TracerProvider.Default.GetTracer("import-tests"));
			services.AddSingleton<BlockPayloadStorage>();
			_provider = services.BuildServiceProvider();
			Tables = (DataStoreTableService)_provider.GetRequiredService<IDataStoreTableService>();
			States = _provider.GetRequiredService<ReplicatorStateStore>();
			Mock<ILeaderElection> election = new();
			election.Setup(e => e.IsThisInstanceLeader()).Returns(() => Leader);
			Importer = new(Tables, election.Object);
		}
		private Log GetLog(KeyspaceId keyspace, TableType type, string prefix) => Logs.GetOrAdd((type, keyspace, prefix), _ => new(this, keyspace, type, prefix));
		public Task<bool> ImportAsync(DataStoreSegmentReplicationLogEvent source, byte[] bytes, string origin = "source", Action<DataStoreMergeOutcome>? onRecordMerged = null, CancellationToken token = default)
			=> Importer.ImportAsync(origin, source, (file, cancellation) => DownloadAsync(file, bytes, cancellation), onRecordMerged, token);
		public async Task<bool> DownloadAsync(FileInfo file, byte[] bytes, CancellationToken token)
		{
			Downloads++;
			LastDownload = file.FullName;
			await File.WriteAllBytesAsync(file.FullName, bytes, token);
			return true;
		}
		public async Task<DataStoreRefRecord> ReadAsync()
		{
			DataStorePartitionValue value = (await Refs.ReadWithoutRefreshAsync(Keyspace, "bucket", Key, default))!.Value;
			value.AsObject(out DataStoreRefRecord record);
			return record;
		}
		private void DisposeTable<T>() where T : struct, IDataStoreTableObject<T>
		{
			ConcurrentDictionary<KeyspaceId, ConcurrentDictionary<string, DataStoreTablePartition<T>>> partitions =
				(ConcurrentDictionary<KeyspaceId, ConcurrentDictionary<string, DataStoreTablePartition<T>>>)typeof(DataStoreTable<T>).GetField("_partitions", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(Tables.GetLocalTableByType<T>())!;
			foreach (DataStoreTablePartition<T> partition in partitions.Values.SelectMany(prefixes => prefixes.Values))
			{
				partition.Dispose();
			}
		}
		public async ValueTask DisposeAsync()
		{
			Importer.Dispose();
			DisposeTable<DataStoreRefRecord>();
			DisposeTable<DataStoreCidRecord>();
			DisposeTable<DataStoreImportReceipt>();
			await _provider.DisposeAsync();
			if (Directory.Exists(_root))
			{
				Directory.Delete(_root, true);
			}
		}
	}

	private sealed class Log(Fixture fixture, KeyspaceId keyspace, TableType type, string prefix) : IDataStoreTableLog
	{
		public KeyspaceId Keyspace => keyspace;
		public TableType Type => type;
		public string Prefix => prefix;
		public int Appends { get; private set; }
		public bool AllowFlush { get; set; }
		public List<(DataStoreSegmentId, DataStorePartitionKey, byte[])> Entries { get; } = new();
		public Dictionary<DataStorePartitionKey, byte[]> Recent { get; } = new();
		public Func<Task>? BeforeAppend { get; set; }
		public Func<Task>? AfterAppend { get; set; }
		public bool ReadRecentValueSupported => true;
		public void Seed(byte[] record) => Entries.Add((new DataStoreSegmentId(0, 1, 0, 1), Key, record));
		public async Task InsertAsync(DataStorePartitionKey key, byte[] data, CancellationToken cancellationToken = default)
		{
			if (BeforeAppend != null)
			{
				await BeforeAppend();
			}
			cancellationToken.ThrowIfCancellationRequested();
			if (type == TableType.ImportReceipt && fixture.ReceiptFailure)
			{
				throw new IOException("Receipt acknowledgement failed");
			}
			Appends++;
			Entries.Add((DataStoreSegmentId.NewId(), key, data));
			Recent[key] = data;
			if (AfterAppend != null)
			{
				await AfterAppend();
			}
		}
		public Task<byte[]?> ReadRecentValueAsync(DataStorePartitionKey key) => Task.FromResult(Recent.GetValueOrDefault(key));
		public async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> GetEntriesAsync(DataStoreSegmentId? startSegment = null,
			Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, [EnumeratorCancellation] CancellationToken cancellationToken = default)
		{
			await Task.CompletedTask;
			foreach ((DataStoreSegmentId segment, DataStorePartitionKey key, byte[] payload) in Entries.ToArray())
			{
				cancellationToken.ThrowIfCancellationRequested();
				yield return (segment, key, payload);
			}
		}
		public Task FlushAsync() => AllowFlush ? Task.CompletedTask : throw new AssertFailedException("Import must not wait for an object-store flush.");
		public Task<int> RunGarbageCollectionAsync(CancellationToken cancellationToken) => Task.FromResult(1);
		public Task DownloadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken) => Task.CompletedTask;
		public Task ReconcileLogEntriesAsync(bool allowUploads = true, CancellationToken cancellationToken = default) => Task.CompletedTask;
		public Task DropPartitionAsync(CancellationToken cancellationToken) => Task.CompletedTask;
	}
}
