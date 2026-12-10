// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class BlockPayloadPartitionTests
{
	private static DataStorePartitionKey Key => new(new byte[20]);
	private static DataStoreRefRecord Record(byte value) => new(new BlobId(new byte[20]), new byte[] { value });

	[TestMethod]
	[DataRow("cold")]
	[DataRow("warm")]
	[DataRow("different")]
	public async Task ReplayMetricsSeparateCacheAndComparisonResultsAsync(string state)
	{
		await using Fixture fixture = new();
		await fixture.LoadAsync(false);
		if (state == "warm")
		{
			await fixture.Partition.FindRecordAsync(Key, false, true, true, default);
		}
		using ReplayProbe probe = new();
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(Record(state == "different" ? (byte)2 : (byte)1))));
		await fixture.Partition.IncrementallyHydrateAsync(segment, default);
		Assert.AreEqual(1L, probe.Count("enumerated"));
		Assert.AreEqual(1L, probe.Count("applied"));
		Assert.AreEqual(1L, probe.Count("comparison"));
		Assert.AreEqual(state == "different" ? 0L : 1L, probe.Count("payload_match"));
		Assert.AreEqual(state == "different" ? 1L : 0L, probe.Count("filter_mismatch"));
		Assert.AreEqual(state == "cold" ? 1L : 0L, probe.Count("cache_miss"));
		Assert.AreEqual(state == "warm" ? 1L : 0L, probe.Count("cache_hit"));
		Assert.AreEqual(state == "cold" ? 1L : 0L, probe.Count("disk_read_result"));
		Assert.AreEqual(0, fixture.Appends.Count);
		Assert.AreEqual(0L, probe.Active);
		Assert.AreEqual("success", probe.Outcome);
		Assert.IsTrue(probe.Stage("enumeration") > 0);
		Assert.IsTrue(probe.Stage("comparison") > 0);
		if (state == "cold")
		{
			Assert.IsTrue(probe.Stage("read_io") > 0);
			Assert.IsTrue(probe.Stage("payload_wait") > 0);
		}
	}

	[TestMethod]
	[DataRow(false, "same")]
	[DataRow(false, "different")]
	[DataRow(false, "length")]
	[DataRow(true, "same")]
	[DataRow(true, "different")]
	[DataRow(true, "length")]
	public async Task ResidentReplayReportsComparisonWorkAsync(bool packed, string state)
	{
		await using Fixture fixture = new(paged: false);
		await fixture.Partition.EnsureHydrationAsync(default);
		fixture.Store.Upsert(Key, new(DataStoreRefRecord.Serialize(Record(1)), true, DateTime.UtcNow), deferMerge: true);
		if (packed)
		{
			Assert.IsTrue(await fixture.Store.DrainAsync());
		}
		using ReplayProbe probe = new();
		DataStoreRefRecord record = state == "length" ? new(new BlobId(new byte[20]), new byte[] { 1, 2 }) : Record(state == "different" ? (byte)2 : (byte)1);
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(record)));
		await fixture.Partition.IncrementallyHydrateAsync(segment, default);
		Assert.AreEqual(1L, probe.Count("comparison"));
		Assert.AreEqual(state == "length" ? 0L : 1L, probe.Count("resident_comparison"));
		Assert.AreEqual(state == "length" ? 1L : 0L, probe.Count("filter_mismatch"));
		Assert.AreEqual(state == "same" ? 1L : 0L, probe.Count("payload_match"));
		Assert.AreEqual(1L, probe.Count("applied"));
		Assert.AreEqual(0L, probe.Count("cache_miss"));
		Assert.AreEqual(0L, probe.Count("disk_read_result"));
		Assert.IsTrue(probe.Stage("comparison") > 0);
		Assert.AreEqual("success", probe.Outcome);
	}

	[TestMethod]
	public async Task CanceledReplayReportsCompletedIoBeforeSharedReadPublishesCacheAsync()
	{
		await using Fixture fixture = new();
		await fixture.LoadAsync(false);
		using ReplayProbe probe = new();
		using CancellationTokenSource cancellation = new();
		using ManualResetEventSlim publish = new();
		TaskCompletionSource readEntered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource allowRead = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource ioCompleted = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.BeforeReadAsync = _ =>
		{
			readEntered.TrySetResult();
			return allowRead.Task;
		};
		using MeterListener listener = new();
		listener.InstrumentPublished = (instrument, meterListener) =>
		{
			if (instrument.Name == "datastore.block.payload.read_bytes")
			{
				meterListener.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<long>((_, _, _, _) =>
		{
			// This counter is emitted after disk I/O and before cache publication/task completion.
			ioCompleted.TrySetResult();
			Assert.IsTrue(publish.Wait(TimeSpan.FromSeconds(5)));
		});
		listener.Start();
		Task<PartitionReadResult> foreground = fixture.Partition.FindRecordAsync(Key, false, true, true, default);
		try
		{
			await readEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
			DataStoreSegmentId segment = DataStoreSegmentId.NewId();
			fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(Record(1))));
			Task replay = fixture.Partition.IncrementallyHydrateAsync(segment, cancellation.Token);
			Assert.AreEqual(2, fixture.Storage.ReadStatistics.Requests);
			allowRead.TrySetResult();
			await ioCompleted.Task.WaitAsync(TimeSpan.FromSeconds(5));
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => replay.WaitAsync(TimeSpan.FromSeconds(5)));
			Assert.IsFalse(foreground.IsCompleted);
			Assert.AreEqual(1, fixture.Storage.ReadStatistics.Requests);
			Assert.AreEqual("canceled", probe.Outcome);
			Assert.AreEqual(1L, probe.Count("shared_read"));
			Assert.AreEqual(1L, probe.Count("disk_read_result"));
			Assert.IsTrue(probe.Stage("read_io") > 0);
			Assert.AreEqual(0L, probe.Count("applied"));
			Assert.AreEqual(0L, probe.Active);
		}
		finally
		{
			allowRead.TrySetResult();
			publish.Set();
			await foreground.WaitAsync(TimeSpan.FromSeconds(5));
			fixture.Storage.BeforeReadAsync = null;
		}
	}

	[TestMethod]
	public async Task CanceledReplayReportsItsPartialWorkAndReleasesActiveCountAsync()
	{
		await using Fixture fixture = new();
		await fixture.LoadAsync(false);
		using ReplayProbe probe = new();
		using CancellationTokenSource cancellation = new();
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.BeforeReadAsync = _ =>
		{
			entered.TrySetResult();
			return release.Task;
		};
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(Record(1))));
		Task replay = fixture.Partition.IncrementallyHydrateAsync(segment, cancellation.Token);
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => replay.WaitAsync(TimeSpan.FromSeconds(5)));
			Assert.AreEqual("canceled", probe.Outcome);
			Assert.AreEqual(1L, probe.Count("enumerated"));
			Assert.AreEqual(0L, probe.Count("applied"));
			Assert.AreEqual(0L, probe.Active);
			Assert.IsTrue(probe.Stage("payload_wait") > 0);
			Assert.IsTrue(probe.Stage("read_admission") > 0);
			Assert.AreEqual(0.0, probe.Stage("read_io"));
			Assert.AreEqual(1, fixture.Storage.ReadStatistics.Requests, "The shared producer must still be blocked when diagnostics are reported.");
		}
		finally
		{
			release.TrySetResult();
			using CancellationTokenSource timeout = new(TimeSpan.FromSeconds(5));
			while (fixture.Storage.ReadStatistics.Requests != 0)
			{
				await Task.Delay(10, timeout.Token);
			}
			fixture.Storage.BeforeReadAsync = null;
		}
	}

	[TestMethod]
	public async Task ReplaySharingAForegroundReadReportsTheJoinedOperationAsync()
	{
		await using Fixture fixture = new();
		await fixture.LoadAsync(false);
		using ReplayProbe probe = new();
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.BeforeReadAsync = async token =>
		{
			entered.TrySetResult();
			await release.Task.WaitAsync(token);
		};
		Task<PartitionReadResult> foreground = fixture.Partition.FindRecordAsync(Key, false, true, true, default);
		await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(Record(1))));
		Task replay = fixture.Partition.IncrementallyHydrateAsync(segment, default);
		try
		{
			Assert.AreEqual(2, fixture.Storage.ReadStatistics.Requests);
			Assert.AreEqual(1, fixture.Storage.ReadStatistics.Inflight);
		}
		finally
		{
			release.TrySetResult();
		}
		await Task.WhenAll(foreground, replay).WaitAsync(TimeSpan.FromSeconds(5));
		Assert.AreEqual(1L, probe.Count("shared_read"));
		Assert.AreEqual(1L, probe.Count("disk_read_result"));
		Assert.AreEqual(1L, probe.Count("applied"));
		Assert.IsTrue(probe.Stage("read_admission") > 0);
		Assert.IsTrue(probe.Stage("read_io") > 0);
	}

	[TestMethod]
	public async Task UnavailablePayloadReportsReplayFailureWithoutApplyingItAsync()
	{
		await using Fixture fixture = new();
		await fixture.LoadAsync(false);
		using ReplayProbe probe = new();
		fixture.Storage.BeforeReadAsync = _ => Task.FromException(new IOException("unavailable payload"));
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(Record(1))));
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(() => fixture.Partition.IncrementallyHydrateAsync(segment, default));
		Assert.AreEqual("error", probe.Outcome);
		Assert.AreEqual(0L, probe.Count("applied"));
		Assert.AreEqual(0L, probe.Active);
		Assert.IsTrue(probe.Stage("payload_wait") > 0);
		fixture.Storage.BeforeReadAsync = null;
	}

	[TestMethod]
	public async Task ReplayReportsCacheHitAfterInitialMissAndAdmissionAsync()
	{
		await using Fixture fixture = new();
		await fixture.LoadAsync(false);
		using ReplayProbe probe = new();
		using ManualResetEventSlim release = new();
		TaskCompletionSource missed = new(TaskCreationOptions.RunContinuationsAsynchronously);
		int admissions = 0, reads = 0;
		fixture.Storage.BeforeReadAdmission = () =>
		{
			if (Interlocked.Increment(ref admissions) == 1)
			{
				missed.TrySetResult();
				Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(5)));
			}
		};
		fixture.Storage.BeforeRead = () => Interlocked.Increment(ref reads);
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(Record(1))));
		Task replay = Task.Run(() => fixture.Partition.IncrementallyHydrateAsync(segment, default));
		try
		{
			await missed.Task.WaitAsync(TimeSpan.FromSeconds(5));
			await fixture.Partition.FindRecordAsync(Key, false, true, true, default).WaitAsync(TimeSpan.FromSeconds(5));
		}
		finally
		{
			release.Set();
			await replay.WaitAsync(TimeSpan.FromSeconds(5));
		}
		Assert.AreEqual(2, admissions);
		Assert.AreEqual(1, reads, "Only the foreground read should read the file.");
		Assert.AreEqual(1L, probe.Count("cache_miss"));
		Assert.AreEqual(1L, probe.Count("cache_recheck_hit"));
		Assert.AreEqual(0L, probe.Count("cache_hit"));
		Assert.AreEqual(0L, probe.Count("disk_read_result"));
		Assert.AreEqual(1L, probe.Count("applied"));
	}

	[TestMethod]
	public async Task TruncatedReplayReportsIncompleteInsteadOfSuccessAsync()
	{
		await using Fixture fixture = new();
		await fixture.Partition.EnsureHydrationAsync(default);
		using ReplayProbe probe = new();
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(Record(1))));
		fixture.AfterReplayEntry = () => Task.FromException(new InvalidStreamException("truncated replay"));
		await fixture.Partition.IncrementallyHydrateAsync(segment, default);
		Assert.IsTrue(fixture.Partition.IsDegraded);
		Assert.AreEqual("incomplete", probe.Outcome);
		Assert.AreEqual(1L, probe.Count("enumerated"));
		Assert.AreEqual(1L, probe.Count("applied"));
		Assert.AreEqual(0L, probe.Active);
	}

	private sealed class ReplayProbe : IDisposable
	{
		private readonly MeterListener _listener = new();
		private readonly Dictionary<string, long> _counts = new();
		private readonly Dictionary<string, double> _stages = new();
		internal long Active { get; private set; }
		internal string? Outcome { get; private set; }

		internal ReplayProbe()
		{
			_listener.InstrumentPublished = (instrument, listener) =>
			{
				if (instrument.Meter.Name == DataStoreTelemetry.Name && instrument.Name.StartsWith("datastore.replay.", StringComparison.Ordinal))
				{
					listener.EnableMeasurementEvents(instrument);
				}
			};
			_listener.SetMeasurementEventCallback<long>((instrument, value, tags, _) =>
			{
				if (instrument.Name == "datastore.replay.active")
				{
					Active += value;
				}
				foreach (KeyValuePair<string, object?> tag in tags)
				{
					Assert.AreNotEqual("datastore.prefix", tag.Key);
					if (tag.Key == "datastore.replay.result")
					{
						string key = (string)tag.Value!;
						_counts[key] = _counts.GetValueOrDefault(key) + value;
					}
					if (tag.Key == "datastore.replay.outcome")
					{
						Outcome = (string)tag.Value!;
					}
				}
			});
			_listener.SetMeasurementEventCallback<double>((_, value, tags, _) =>
			{
				foreach (KeyValuePair<string, object?> tag in tags)
				{
					Assert.AreNotEqual("datastore.prefix", tag.Key);
					if (tag.Key == "datastore.replay.stage")
					{
						_stages[(string)tag.Value!] = value;
					}
				}
			});
			_listener.Start();
		}

		internal long Count(string result) => _counts.GetValueOrDefault(result);
		internal double Stage(string stage) => _stages.GetValueOrDefault(stage);
		public void Dispose() => _listener.Dispose();
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MergeReadsReuseCachedPayloadsWithoutWarmingColdRecordsAsync(bool warm)
	{
		await using Fixture fixture = new();
		DataStoreRefRecord record = Record(1) with { Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isFinalized: true) };
		await fixture.LoadAsync(false, record);
		byte[] expected = DataStoreRefRecord.Serialize(record);
		if (warm)
		{
			await fixture.Partition.FindRecordAsync(Key, false, true, true, default);
		}
		int reads = 0, admissions = 0;
		fixture.Storage.BeforeRead = () => reads++;
		fixture.Storage.BeforeReadAdmission = () => admissions++;
		DataStoreRefRecord retry = record with { Metadata = record.Metadata with { IsFinalized = false } };
		await fixture.Partition.InsertAsync(Key, retry, false, default);
		Assert.AreEqual(0, fixture.Appends.Count, "Merging an earlier unfinalized retry must preserve finalization and suppress the duplicate append.");
		if (warm)
		{
			Assert.AreEqual(0, reads);
			Assert.AreEqual(0, admissions);
		}
		else
		{
			Assert.IsTrue(reads > 0);
			Assert.IsTrue(admissions > 0);
		}
		Assert.AreEqual(warm ? expected.Length : 0L, fixture.Storage.Statistics.ResidentBytes);
		PartitionReadResult result = await fixture.Partition.FindRecordAsync(Key, false, true, true, default);
		Assert.IsTrue(result.Value!.Value.IsFinalized);
		CollectionAssert.AreEqual(expected, result.Value.Value.GetFirstRow());
	}

	[TestMethod]
	public async Task MergeReadsDoNotExtendCachedPayloadLifetimeAsync()
	{
		await using Fixture fixture = new();
		TestClock clock = fixture.Clock;
		DataStoreRefRecord record = Record(1) with { Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isFinalized: true) };
		await fixture.LoadAsync(false, record);
		await fixture.Partition.FindRecordAsync(Key, false, true, true, default);
		clock.Advance(TimeSpan.FromHours(23));
		int reads = 0;
		fixture.Storage.BeforeRead = () => reads++;
		await fixture.Partition.InsertAsync(Key, record, true, default);
		Assert.AreEqual(0, reads);
		clock.Advance(TimeSpan.FromHours(2));
		fixture.Storage.Sweep();
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes, "Merge traffic must not extend the foreground cache's idle lifetime.");
		await fixture.Partition.InsertAsync(Key, record, true, default);
		Assert.IsTrue(reads > 0);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
		Assert.AreEqual(0, fixture.Appends.Count);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task FreshDependencyRefreshSkipsPayloadReadAsync(bool paged)
	{
		await using Fixture fixture = new(paged: paged);
		await fixture.LoadAsync(false);
		int copies = 0, admissions = 0, notifications = 0;
		fixture.Store.AfterReadCapture = () => copies++;
		fixture.Storage.BeforeReadAdmission = () => admissions++;
		fixture.OnWritten = _ =>
		{
			notifications++;
			return Task.CompletedTask;
		};
		await fixture.Partition.EnsureRefreshAsync(Key, default);
		Assert.AreEqual(0, copies, "Freshness can be checked before copying resident bytes or reading a payload file.");
		Assert.AreEqual(0, admissions);
		Assert.AreEqual(0, notifications);
		Assert.AreEqual(0, fixture.Appends.Count);
		using CancellationTokenSource canceled = new();
		await canceled.CancelAsync();
		await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => fixture.Partition.EnsureRefreshAsync(Key, canceled.Token));
	}

	[TestMethod]
	public async Task FreshBlobDependencyRefreshSkipsResidentPayloadCopyAsync()
	{
		await using Fixture fixture = new();
		using DataStoreTablePartition<DataStoreBlobRecord> blobs = new(fixture.Provider, new("test"), TableType.Blob, "00", compactPartitions: true);
		await blobs.EnsureHydrationAsync(default);
		DataStoreBlobRecord record = new(new BlobId(new byte[20]).AsIoHash(), 1, 1);
		BlockPartitionStore store = Store(blobs);
		store.Upsert(Key, new(DataStoreBlobRecord.Serialize(record), true, DateTime.UtcNow), deferMerge: true);
		Assert.IsTrue(await store.DrainAsync());
		int copies = 0;
		store.AfterReadCapture = () => copies++;
		await blobs.EnsureRefreshAsync(Key, default);
		Assert.AreEqual(0, copies);
		Assert.AreEqual(0, fixture.Appends.Count);
	}

	[TestMethod]
	public async Task FailedRefreshCallbackKeepsOldPagedReplayDueForRetryAsync()
	{
		await using Fixture fixture = new();
		DataStoreRefRecord record = Record(1) with { Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow.AddDays(-8), isFinalized: true) };
		await fixture.LoadAsync(true, record);
		int notifications = 0;
		fixture.OnWritten = _ => ++notifications == 1 ? Task.FromException(new InvalidOperationException("callback failed")) : Task.CompletedTask;
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => fixture.Partition.EnsureRefreshAsync(Key, default));
		Assert.AreEqual(0, fixture.Appends.Count);
		DataStoreSegmentId segment = new DataStoreSegmentId(0, 1, 1, 1);
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(record)));
		await fixture.Partition.IncrementallyHydrateAsync(segment, default);
		Assert.IsTrue(await fixture.Store.DrainAsync());
		using (BlockPartitionStore.ReadLease replayed = fixture.Store.CaptureRead(Key)!)
		{
			Assert.IsTrue(replayed.LastLogWriteTimeUtc < DateTime.UtcNow.AddDays(-7), "Failed foreground callbacks leave the old durable retention evidence unchanged.");
		}
		int reads = 0;
		fixture.Storage.BeforeRead = () => reads++;
		await fixture.Partition.EnsureRefreshAsync(Key, default);
		Assert.IsTrue(reads > 0, "Replayed retention evidence must still require the dependency callback.");
		Assert.AreEqual(2, notifications);
		Assert.AreEqual(1, fixture.Appends.Count);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
		await fixture.Partition.EnsureRefreshAsync(Key, default);
		Assert.AreEqual(2, notifications, "A successfully retried callback clears the outstanding failure.");
	}

	[TestMethod]
	public async Task QueuedRefreshRetriesUnacknowledgedAppendAfterFreshPagedReplayAsync()
	{
		await using Fixture fixture = new(background: true);
		await fixture.LoadAsync(true);
		int notifications = 0;
		fixture.OnWritten = _ =>
		{
			notifications++;
			return Task.CompletedTask;
		};
		fixture.AfterAppend = () => fixture.Appends.Count == 1 ? Task.FromException(new InvalidOperationException("append acknowledgment lost")) : Task.CompletedTask;
		TaskCompletionSource waiting = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Refreshes.DelayAsync = async (_, token) =>
		{
			waiting.TrySetResult();
			await release.Task.WaitAsync(token);
		};
		await fixture.Refreshes.StartAsync(default);
		try
		{
			await fixture.Partition.FindRecordAsync(Key, false, true, false, default);
			await waiting.Task.WaitAsync(TimeSpan.FromSeconds(10));
			await fixture.ReplayAppendAsync();
		}
		finally
		{
			release.TrySetResult();
		}
		await fixture.Refreshes.DrainAsync(default).WaitAsync(TimeSpan.FromSeconds(10));
		Assert.AreEqual(2, fixture.Appends.Count, "An attempted payload still requires retry after replay, even without a failed-callback marker.");
		Assert.AreEqual(2, notifications);
		CollectionAssert.AreEqual(fixture.Appends[0], fixture.Appends[1]);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	public async Task RecentValueAndTombstoneTakePrecedenceOverUnavailablePayloadAsync()
	{
		await using Fixture fixture = new();
		await fixture.LoadAsync(false);
		foreach (string file in Directory.GetFiles(fixture.Root, "*.payload", SearchOption.AllDirectories))
		{
			File.Delete(file);
		}
		fixture.Recent = DataStoreRefRecord.Serialize(Record(2));
		PartitionReadResult full = await fixture.Partition.FindRecordAsync(Key, true, true, true, default);
		CollectionAssert.AreEqual(fixture.Recent, full.Value!.Value.GetFirstRow());
		PartitionReadResult metadata = await fixture.Partition.FindRecordAsync(Key, true, true, false, default);
		Assert.IsTrue(metadata.Metadata.HasValue);
		fixture.Recent = Array.Empty<byte>();
		Assert.IsFalse((await fixture.Partition.FindRecordAsync(Key, true, true, false, default)).Found);
		fixture.Recent = null;
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(() => fixture.Partition.FindRecordAsync(Key, true, true, true, default));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MetadataRetentionRefreshAppendsCompleteBytesWithoutWarmingAsync(bool background)
	{
		await using Fixture fixture = new(background);
		await fixture.LoadAsync(true);
		PartitionReadResult result = await fixture.Partition.FindRecordAsync(Key, false, true, false, default);
		Assert.IsTrue(result.Metadata.HasValue);
		if (background)
		{
			Assert.AreEqual(0, fixture.Appends.Count);
			// The only durable segment may already be collected; the queued read must survive the rebuild.
			await fixture.Partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.DrainAsync(default).WaitAsync(TimeSpan.FromSeconds(10));
		}
		Assert.AreEqual(1, fixture.Appends.Count);
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(Record(1)), fixture.Appends[0]);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
		PartitionReadResult refreshed = await fixture.Partition.FindRecordAsync(Key, false, true, false, default);
		Assert.IsTrue(refreshed.Metadata!.Value.LastLogWriteTimeUtc > DateTime.UtcNow.AddMinutes(-1));
	}

	[TestMethod]
	public async Task ColdDuplicateWriteIsSuppressedButDifferentInlineBytesAreAppendedAsync()
	{
		await using Fixture fixture = new();
		await fixture.LoadAsync(false);
		await fixture.Partition.InsertAsync(Key, Record(1), true, default);
		Assert.AreEqual(0, fixture.Appends.Count);
		await fixture.Partition.InsertAsync(Key, Record(2), true, default);
		Assert.AreEqual(1, fixture.Appends.Count);
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(Record(2)), fixture.Appends[0]);
	}

	[TestMethod]
	public async Task FactoryPagesOnlyRefsAndSelectionSurvivesReloadAsync()
	{
		await using Fixture fixture = new();
		using DataStoreTablePartition<DataStoreBlobRecord> blobs = new(fixture.Provider, new("test"), TableType.Blob, "00", compactPartitions: true);
		using DataStoreTablePartition<DataStoreCidRecord> cids = new(fixture.Provider, new("test"), TableType.Cid, "00", compactPartitions: true);
		Assert.IsFalse(Store(blobs).UsesPayloadFiles);
		Assert.IsFalse(Store(cids).UsesPayloadFiles);
		Assert.IsTrue(fixture.Store.UsesPayloadFiles);
		fixture.Settings.BlockPartitions.PayloadPaging.Enabled = false;
		await fixture.LoadAsync(false);
		Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		Assert.IsTrue(fixture.Store.UsesPayloadFiles);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ResidentPayloadMetricTracksOwnershipIndependentlyOfLogicalSizeAsync(bool paged)
	{
		using PayloadMetrics metrics = new();
		string keyspace = "memory-" + Guid.NewGuid().ToString("N");
		await using Fixture fixture = new(paged: paged, keyspace: keyspace);
		byte[] payload = DataStoreRefRecord.Serialize(Record(1));
		await fixture.Partition.InsertAsync(Key, Record(1), true, default);
		Assert.AreEqual((long)payload.Length, metrics.Read("datastore.partition.size", keyspace));
		Assert.AreEqual((long)payload.Length, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
		Assert.IsTrue(await fixture.Store.DrainAsync());
		Assert.AreEqual((long)payload.Length, metrics.Read("datastore.partition.size", keyspace));
		Assert.AreEqual(paged ? 0L : payload.Length, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
		await fixture.Partition.FindRecordAsync(Key, false, true, true, default);
		Assert.AreEqual((long)payload.Length, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
		using (BlockPartitionStore.ReadLease captured = fixture.Store.CaptureRead(Key)!)
		{
			Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			Assert.AreEqual(0L, metrics.Read("datastore.partition.size", keyspace));
			Assert.AreEqual((long)payload.Length, metrics.Read("datastore.block.resident_payload_bytes", keyspace), "Retired blocks/cache must remain attributed until their payload ownership is released.");
			fixture.Storage.Sweep();
			Assert.AreEqual(paged ? 0L : payload.Length, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			CollectionAssert.AreEqual(payload, (await captured.ReadAsync(true, default)).GetFirstRow());
		}
		Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
	}

	[TestMethod]
	public async Task ResidentPayloadMetricSeparatesKeyspacesAndAccountsForCacheEvictionAsync()
	{
		using PayloadMetrics metrics = new();
		string firstKeyspace = "memory-a-" + Guid.NewGuid().ToString("N");
		string secondKeyspace = "memory-b-" + Guid.NewGuid().ToString("N");
		await using Fixture first = new(keyspace: firstKeyspace, cacheBytes: 281);
		await using Fixture second = new(keyspace: secondKeyspace);
		byte[] keyBytes = new byte[20];
		keyBytes[0] = 1;
		DataStorePartitionKey otherKey = new(keyBytes);
		await first.Partition.InsertAsync(Key, Record(1), true, default);
		await first.Partition.InsertAsync(otherKey, Record(2), true, default);
		DataStoreRefRecord larger = new(new BlobId(new byte[20]), new byte[50]);
		await second.Partition.InsertAsync(Key, larger, true, default);
		Assert.IsTrue(await first.Store.DrainAsync());
		Assert.IsTrue(await second.Store.DrainAsync());
		Assert.AreEqual(50L, metrics.Read("datastore.partition.size", firstKeyspace));
		Assert.AreEqual(74L, metrics.Read("datastore.partition.size", secondKeyspace));
		Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", firstKeyspace));
		Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", secondKeyspace));
		await first.Partition.FindRecordAsync(Key, false, true, true, default);
		await second.Partition.FindRecordAsync(Key, false, true, true, default);
		Assert.AreEqual(25L, metrics.Read("datastore.block.resident_payload_bytes", firstKeyspace));
		Assert.AreEqual(74L, metrics.Read("datastore.block.resident_payload_bytes", secondKeyspace));
		int misses = 0;
		first.Storage.BeforeRead = () => misses++;
		await first.Partition.FindRecordAsync(otherKey, false, true, true, default);
		await first.Partition.FindRecordAsync(Key, false, true, true, default);
		Assert.AreEqual(2, misses, "The first key must have been evicted to admit the second.");
		Assert.AreEqual(25L, metrics.Read("datastore.block.resident_payload_bytes", firstKeyspace));
		Assert.AreEqual(50L, metrics.Read("datastore.partition.size", firstKeyspace));
		Assert.IsTrue(await first.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		first.Storage.Sweep();
		Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", firstKeyspace));
		Assert.AreEqual(74L, metrics.Read("datastore.block.resident_payload_bytes", secondKeyspace));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task HydrationAndRebuildKeepResidentPayloadMetricBalancedAsync(bool paged)
	{
		using PayloadMetrics metrics = new();
		string keyspace = "memory-rebuild-" + Guid.NewGuid().ToString("N");
		await using (Fixture fixture = new(paged: paged, keyspace: keyspace))
		{
			fixture.Entries.Add((DataStoreSegmentId.NewId(), Key, DataStoreRefRecord.Serialize(Record(1))));
			await fixture.Partition.EnsureHydrationAsync(default);
			Assert.AreEqual(25L, metrics.Read("datastore.partition.size", keyspace));
			Assert.AreEqual(paged ? 0L : 25L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			await fixture.Partition.FindRecordAsync(Key, false, true, true, default);
			Assert.AreEqual(25L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			await fixture.Partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			Assert.AreEqual(25L, metrics.Read("datastore.partition.size", keyspace));
			Assert.AreEqual(25L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			fixture.Storage.Sweep();
			Assert.AreEqual(paged ? 0L : 25L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			await fixture.Partition.FindRecordAsync(Key, false, true, true, default);
			Assert.AreEqual(25L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
		}
		Assert.AreEqual(0L, metrics.Read("datastore.partition.size", keyspace));
		Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CopyingReaderKeepsRetiredPayloadMetricUntilReleaseAsync(bool shutdown)
	{
		using PayloadMetrics metrics = new();
		string keyspace = "memory-copy-" + Guid.NewGuid().ToString("N");
		string otherKeyspace = "memory-other-" + Guid.NewGuid().ToString("N");
		await using Fixture fixture = new(keyspace: keyspace);
		await using Fixture other = new(keyspace: otherKeyspace);
		await fixture.LoadAsync(false);
		await other.LoadAsync(false);
		await other.Partition.FindRecordAsync(Key, false, true, true, default);
		using BlockPartitionStore.ReadLease captured = fixture.Store.CaptureRead(Key)!;
		byte[] payload = (await captured.ReadAsync(true, default)).GetFirstRow();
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
			Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			await Task.Run(() =>
			{
				if (shutdown)
				{
					fixture.Storage.Dispose();
				}
				fixture.Storage.Sweep();
			}).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.AreEqual(0L, metrics.Read("datastore.partition.size", keyspace));
			Assert.AreEqual((long)payload.Length, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			release.Set();
			CollectionAssert.AreEqual(payload, (await read).GetFirstRow());
			Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", keyspace));
			Assert.AreEqual((long)payload.Length, metrics.Read("datastore.block.resident_payload_bytes", otherKeyspace));
			fixture.Storage.Sweep();
			Assert.AreEqual(0L, metrics.Read("datastore.block.resident_payload_bytes", keyspace), "Final release must subtract the charge exactly once.");
		}
		finally
		{
			release.Set();
			await read;
		}
	}

	private sealed class PayloadMetrics : IDisposable
	{
		private readonly MeterListener _listener = new();
		private readonly object _gate = new();
		private readonly Dictionary<(string Name, string Keyspace), long> _values = new();
		internal PayloadMetrics()
		{
			_listener.InstrumentPublished = (instrument, listener) =>
			{
				if (instrument.Name is "datastore.partition.size" or "datastore.block.resident_payload_bytes")
				{
					listener.EnableMeasurementEvents(instrument);
				}
			};
			_listener.SetMeasurementEventCallback<long>((instrument, value, tags, _) =>
			{
				string? keyspace = null;
				bool isRef = false;
				foreach (KeyValuePair<string, object?> tag in tags)
				{
					if (tag.Key == "datastore.keyspace")
					{
						keyspace = tag.Value as string;
					}
					if (tag.Key == "datastore.table_type")
					{
						isRef = Equals(tag.Value, "Ref");
					}
				}
				if (keyspace != null && isRef)
				{
					lock (_gate)
					{
						(string Name, string Keyspace) key = (instrument.Name, keyspace);
						_values[key] = _values.GetValueOrDefault(key) + value;
					}
				}
			});
			_listener.Start();
		}
		internal long Read(string name, string keyspace)
		{
			lock (_gate)
			{
				return _values.GetValueOrDefault((name, keyspace));
			}
		}
		public void Dispose() => _listener.Dispose();
	}

	private static BlockPartitionStore Store<T>(DataStoreTablePartition<T> partition) where T : struct, IDataStoreTableObject<T>
		=> (BlockPartitionStore)partition.GetType().GetField("_store", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(partition)!;

	private sealed class TestClock : TimeProvider
	{
		private long _ticks;
		public override long TimestampFrequency => TimeSpan.TicksPerSecond;
		public override long GetTimestamp() => _ticks;
		internal void Advance(TimeSpan elapsed) => _ticks += elapsed.Ticks;
	}

	private sealed class Fixture : IAsyncDisposable
	{
		internal string Root { get; } = Path.Combine(Path.GetTempPath(), "jupiter-payload-partition-" + Guid.NewGuid().ToString("N"));
		internal ServiceProvider Provider { get; }
		internal DataStoreSettings Settings { get; }
		internal TestClock Clock { get; } = new();
		internal DataStoreTablePartition<DataStoreRefRecord> Partition { get; }
		internal BlockPartitionStore Store => BlockPayloadPartitionTests.Store(Partition);
		internal BlockPayloadStorage Storage => Provider.GetRequiredService<BlockPayloadStorage>();
		internal DataStoreRefreshService Refreshes => Provider.GetRequiredService<DataStoreRefreshService>();
		internal List<byte[]> Appends { get; } = new();
		internal List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> Entries { get; } = new();
		internal byte[]? Recent { get; set; }
		internal Func<DataStoreRefRecord, Task>? OnWritten { get; set; }
		internal Func<Task>? AfterAppend { get; set; }
		internal Func<Task>? AfterReplayEntry { get; set; }

		internal Fixture(bool background = false, bool paged = true, string keyspace = "test", long cacheBytes = 8L * 1024 * 1024 * 1024)
		{
			Settings = new()
			{
				BackgroundReadRefreshEnabled = background, CompactPartitionsEnabled = true, DehydrationEnabled = true,
				BlockPartitions = new() { Enabled = true, PayloadPaging = new() { Enabled = paged, RootDir = Root, MaxDiskBytes = 1024 * 1024, MaxResidentBytes = cacheBytes } },
			};
			Mock<IDataStoreTableLog> log = new();
			log.SetupGet(x => x.ReadRecentValueSupported).Returns(true);
			log.Setup(x => x.ReadRecentValueAsync(It.IsAny<DataStorePartitionKey>())).ReturnsAsync(() => Recent);
			log.Setup(x => x.GetEntriesAsync(It.IsAny<DataStoreSegmentId?>(), It.IsAny<Action<DataStoreSegmentId, Exception>?>(), It.IsAny<CancellationToken>())).Returns(ReplayEntriesAsync());
			log.Setup(x => x.InsertAsync(It.IsAny<DataStorePartitionKey>(), It.IsAny<byte[]>(), It.IsAny<CancellationToken>())).Returns((DataStorePartitionKey _, byte[] payload, CancellationToken _) =>
			{
				Appends.Add(payload);
				return AfterAppend?.Invoke() ?? Task.CompletedTask;
			});
			log.Setup(x => x.RunGarbageCollectionAsync(It.IsAny<CancellationToken>())).ReturnsAsync(1);
			ServiceCollection services = new();
			services.AddLogging();
			services.AddSingleton(Mock.Of<IOptionsMonitor<DataStoreSettings>>(o => o.CurrentValue == Settings));
			services.Configure<BufferedPayloadOptions>(o => o.FilesystemTempPayloadRoot = Root + "-temp");
			services.AddSingleton(provider => new BlockPayloadStorage(provider.GetRequiredService<IOptionsMonitor<DataStoreSettings>>(),
				provider.GetRequiredService<IOptionsMonitor<BufferedPayloadOptions>>(), provider.GetRequiredService<ILogger<BlockPayloadStorage>>()) { Clock = Clock });
			services.AddSingleton<DataStoreRefreshService>();
			services.AddSingleton(TracerProvider.Default.GetTracer("paging-tests"));
			services.AddSingleton(Mock.Of<IDataStoreTableLogService>(l => l.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>()) == log.Object));
			Provider = services.BuildServiceProvider();
			Partition = new(Provider, new(keyspace), TableType.Ref, "bucket", compactPartitions: true, onObjectWritten: (_, _, record, _) => OnWritten?.Invoke(record) ?? Task.CompletedTask);
		}

		internal async Task LoadAsync(bool expired, DataStoreRefRecord? record = null)
		{
			await Partition.EnsureHydrationAsync(default);
			Store.Upsert(Key, new(DataStoreRefRecord.Serialize(record ?? Record(1)), true, expired ? DateTime.UtcNow.AddDays(-8) : DateTime.UtcNow), deferMerge: true);
			Assert.IsTrue(await Store.DrainAsync());
		}

		internal async Task ReplayAppendAsync()
		{
			DataStoreSegmentId segment = DataStoreSegmentId.NewId();
			Entries.Add((segment, Key, Appends[0]));
			await Partition.IncrementallyHydrateAsync(segment, default);
			Assert.IsTrue(await Store.DrainAsync());
			using BlockPartitionStore.ReadLease read = Store.CaptureRead(Key)!;
			Assert.IsTrue(read.LastLogWriteTimeUtc > DateTime.UtcNow.AddMinutes(-1));
		}

		private async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> ReplayEntriesAsync()
		{
			await Task.CompletedTask;
			foreach ((DataStoreSegmentId segment, DataStorePartitionKey key, byte[] payload) in Entries)
			{
				yield return (segment, key, payload);
				if (AfterReplayEntry != null)
				{
					await AfterReplayEntry();
				}
			}
		}

		public async ValueTask DisposeAsync()
		{
			await Refreshes.StopAsync(default);
			Partition.Dispose();
			Storage.Sweep();
			await Provider.DisposeAsync();
			if (Directory.Exists(Root))
			{
				Directory.Delete(Root, true);
			}
			if (Directory.Exists(Root + "-temp"))
			{
				Directory.Delete(Root + "-temp", true);
			}
		}
	}
}
