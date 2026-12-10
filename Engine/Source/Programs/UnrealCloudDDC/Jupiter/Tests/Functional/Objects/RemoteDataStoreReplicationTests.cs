// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.AspNet;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using Serilog;

namespace Jupiter.FunctionalTests.Replication;

[TestClass]
[DoNotParallelize]
public class RemoteDataStoreReplicationTests : FunctionalTestBase
{
	private const string Source = "http://source/";
	private const string Name = "remote-replication";
	private const string Prefix = "ab";
	private static readonly NamespaceId s_namespace = new NamespaceId("remote-replication");
	private static readonly KeyspaceId s_pool = new KeyspaceId("shared-pool");
	private static readonly DataStorePartitionKey s_first = DataStoreRefRecord.GetPartitionKey(RefId.FromName("first"));
	private static readonly DataStorePartitionKey s_second = DataStoreRefRecord.GetPartitionKey(RefId.FromName("second"));
	private readonly InMemoryDataStoreObjectStore _objects = new InMemoryDataStoreObjectStore();
	private readonly List<string> _roots = new List<string>();
	private readonly ConcurrentQueue<DataStoreMergeEntry> _merges = new ConcurrentQueue<DataStoreMergeEntry>();
	private readonly ConcurrentQueue<bool> _changed = new ConcurrentQueue<bool>();
	private readonly ConcurrentQueue<string> _requests = new ConcurrentQueue<string>();
	private readonly ConcurrentQueue<string> _temporaryFiles = new ConcurrentQueue<string>();
	private readonly Mock<ILeaderElection> _leadership = new Mock<ILeaderElection>();
	private readonly Mock<IReferenceResolver> _resolver = new Mock<IReferenceResolver>(MockBehavior.Strict);
	private readonly Mock<IReplicationLog> _legacy = new Mock<IReplicationLog>();
	private IHost? _api;
	private IHost? _worker;
	private Func<int, CancellationToken, Task<HttpResponseMessage?>>? _beforeMerge;
	private Func<HttpRequestMessage, CancellationToken, Task>? _beforeTableMerge;
	private Func<int, HttpResponseMessage, CancellationToken, Task>? _afterMerge;
	private bool _isLeader = true;
	private bool _blobCheckpoints;
	private int _mergeCount;
	private int _applyBeforeFailure;
	private TimeSpan _mergeTimeout = TimeSpan.FromSeconds(100);
	private readonly ConcurrentQueue<int> _batchCounts = new();
	private readonly ConcurrentQueue<int> _batchBytes = new();

	[TestCleanup]
	public async Task CleanupAsync()
	{
		try
		{
			await StopWorkerAsync();
		}
		finally
		{
			try
			{
				await CleanupHostsAsync();
			}
			finally
			{
				foreach (string root in _roots)
				{
					if (Directory.Exists(root))
					{
						Directory.Delete(root, true);
					}
				}
			}
		}
	}

	[TestMethod]
	[DataRow(0, false)]
	[DataRow(1, false)]
	[DataRow(64, false)]
	[DataRow(65, false)]
	[DataRow(129, false)]
	[DataRow(9, true)]
	public async Task ImportBatchesAreBoundedAndPreserveEveryRecordAsync(int count, bool largeRecords)
	{
		await StartPairAsync();
		TableType type = largeRecords ? TableType.Ref : TableType.Cid;
		byte[] payload;
		if (largeRecords)
		{
			CbWriter writer = new();
			writer.BeginObject();
			writer.WriteBinary("data", new byte[64000]);
			writer.EndObject();
			byte[] blob = writer.ToByteArray();
			payload = DataStoreRefRecord.Serialize(new DataStoreRefRecord(BlobId.FromBlob(blob), blob));
		}
		else
		{
			payload = Entries(type)[0].Payload;
		}
		(DataStorePartitionKey Key, byte[] Payload)[] entries = Enumerable.Range(0, count)
			.Select(index => (DataStoreRefRecord.GetPartitionKey(RefId.FromName("batch-" + index)), payload)).ToArray();
		byte[] bytes = SegmentBytes(entries);
		DataStoreSegmentReplicationLogEvent segment = Segment(type, bytes);
		List<DataStoreMergeOutcome> outcomes = new();
		Assert.IsTrue(await _worker!.Services.GetRequiredService<DataStoreMergeImporter>().ImportAsync(Source, segment, async (file, token) =>
		{
			await File.WriteAllBytesAsync(file.FullName, bytes, token);
			return true;
		}, outcomes.Add, default));
		AssertNativeRequests(entries, _merges.ToArray());
		Assert.IsTrue(_batchCounts.All(size => size is > 0 and <= 64));
		Assert.IsTrue(_batchBytes.All(size => size <= 256 * 1024));
		Assert.AreEqual(largeRecords ? 3 : (count + 63) / 64, _mergeCount);
		CollectionAssert.AreEqual(Enumerable.Repeat(DataStoreMergeOutcome.Inserted, count).ToArray(), outcomes);
		Assert.IsTrue(await HasReceiptAsync(segment));
		IDataStoreTableService tables = _api!.Services.GetRequiredService<IDataStoreTableService>();
		foreach ((DataStorePartitionKey key, byte[] expected) in entries)
		{
			DataStorePartitionValue? stored = largeRecords
				? await tables.GetLocalTableByType<DataStoreRefRecord>().ReadWithoutRefreshAsync(segment.Keyspace, Prefix, key, default)
				: await tables.GetLocalTableByType<DataStoreCidRecord>().ReadWithoutRefreshAsync(segment.Keyspace, Prefix, key, default);
			Assert.IsTrue(stored.HasValue);
			CollectionAssert.AreEqual(expected, stored.Value.GetFirstRow());
		}
	}

	[TestMethod]
	public async Task TimedOutBatchesShrinkAndCompleteEvenWhenReplaysAreSlowAsync()
	{
		_mergeTimeout = TimeSpan.FromSeconds(1);
		await StartPairAsync();
		(DataStorePartitionKey Key, byte[] Payload)[] entries = Entries(TableType.Cid);
		byte[] bytes = SegmentBytes(entries);
		DataStoreSegmentReplicationLogEvent segment = Segment(TableType.Cid, bytes);
		_afterMerge = async (_, _, token) =>
		{
			Assert.IsFalse(await HasReceiptAsync(segment));
			if (_batchCounts.Last() > 1)
			{
				await Task.Delay(Timeout.Infinite, token);
			}
		};
		List<DataStoreMergeOutcome> outcomes = new();
		Assert.IsTrue(await ImportAsync(segment, bytes, outcomes.Add));
		CollectionAssert.AreEqual(new[] { 3, 2, 1, 1, 1 }, _batchCounts.ToArray());
		AssertNativeRequests(entries.Concat(entries[..2]).Concat(entries).ToArray(), _merges.ToArray());
		CollectionAssert.AreEqual(new[] { DataStoreMergeOutcome.NoOp, DataStoreMergeOutcome.NoOp, DataStoreMergeOutcome.NoOp }, outcomes);
		Assert.IsTrue(await HasReceiptAsync(segment));
		await AssertFinalStateAsync(TableType.Cid, entries);
	}

	[TestMethod]
	public async Task TimeoutAfterAnAcknowledgedSubBatchPreservesItsOutcomesAsync()
	{
		_mergeTimeout = TimeSpan.FromSeconds(1);
		await StartPairAsync();
		(DataStorePartitionKey Key, byte[] Payload)[] entries = Entries(TableType.Cid);
		byte[] bytes = SegmentBytes(entries);
		DataStoreSegmentReplicationLogEvent segment = Segment(TableType.Cid, bytes);
		_afterMerge = (number, _, token) => number == 2 ? Task.CompletedTask : Task.Delay(Timeout.Infinite, token);
		List<DataStoreMergeOutcome> outcomes = new();
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => ImportAsync(segment, bytes, outcomes.Add));
		CollectionAssert.AreEqual(new[] { 3, 2, 1 }, _batchCounts.ToArray());
		CollectionAssert.AreEqual(new[] { DataStoreMergeOutcome.NoOp, DataStoreMergeOutcome.NoOp }, outcomes);
		Assert.IsFalse(await HasReceiptAsync(segment));
		Assert.IsTrue(_temporaryFiles.All(path => !File.Exists(path)));
		_afterMerge = null;
		Assert.IsTrue(await ImportAsync(segment, bytes));
		Assert.IsTrue(await HasReceiptAsync(segment));
		await AssertFinalStateAsync(TableType.Cid, entries);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task LeadershipLossStopsTimeoutRetriesAndNewSubBatchesAsync(bool afterTimeout)
	{
		_mergeTimeout = TimeSpan.FromSeconds(1);
		await StartPairAsync();
		byte[] bytes = SegmentBytes(Entries(TableType.Cid));
		DataStoreSegmentReplicationLogEvent segment = Segment(TableType.Cid, bytes);
		_afterMerge = async (number, _, token) =>
		{
			if (number == 1)
			{
				if (afterTimeout)
				{
					_isLeader = false;
				}
				await Task.Delay(Timeout.Infinite, token);
			}
			_isLeader = false;
		};
		List<DataStoreMergeOutcome> outcomes = new();
		await Assert.ThrowsAsync<OperationCanceledException>(() => ImportAsync(segment, bytes, outcomes.Add));
		CollectionAssert.AreEqual(afterTimeout ? new[] { 3 } : new[] { 3, 2 }, _batchCounts.ToArray());
		CollectionAssert.AreEqual(afterTimeout ? Array.Empty<DataStoreMergeOutcome>() : new[] { DataStoreMergeOutcome.NoOp, DataStoreMergeOutcome.NoOp }, outcomes);
		Assert.IsFalse(await HasReceiptAsync(segment));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task StoppingDuringAcknowledgementReportsWholeBatchAsync(bool cancelCaller)
	{
		await StartPairAsync();
		byte[] payload = Entries(TableType.Cid)[0].Payload;
		(DataStorePartitionKey Key, byte[] Payload)[] entries = Enumerable.Range(0, 65)
			.Select(index => (DataStoreRefRecord.GetPartitionKey(RefId.FromName("acknowledged-" + index)), payload)).ToArray();
		byte[] bytes = SegmentBytes(entries);
		DataStoreSegmentReplicationLogEvent segment = Segment(TableType.Cid, bytes);
		List<DataStoreMergeOutcome> outcomes = new();
		using CancellationTokenSource cancellation = new();
		await Assert.ThrowsAsync<OperationCanceledException>(() => ImportAsync(segment, bytes, outcome =>
		{
			outcomes.Add(outcome);
			if (cancelCaller)
			{
				cancellation.Cancel();
			}
			else
			{
				_isLeader = false;
			}
		}, cancellation.Token));
		CollectionAssert.AreEqual(Enumerable.Repeat(DataStoreMergeOutcome.Inserted, 64).ToArray(), outcomes);
		AssertNativeRequests(entries[..64], _merges.ToArray());
		Assert.IsFalse(await HasReceiptAsync(segment));
	}

	[TestMethod]
	[DataRow(TableType.Ref, 0)]
	[DataRow(TableType.Ref, 1)]
	[DataRow(TableType.Ref, 2)]
	[DataRow(TableType.Cid, 0)]
	[DataRow(TableType.Cid, 1)]
	[DataRow(TableType.Cid, 2)]
	public async Task FailedImportsReplayAfterRestartWithoutPrematureReceiptsAsync(TableType type, int failure)
	{
		await StartPairAsync();
		(DataStorePartitionKey Key, byte[] Payload)[] entries = Entries(type);
		byte[] bytes = SegmentBytes(entries);
		DataStoreSegmentReplicationLogEvent segment = Segment(type, bytes);
		using SourceHandler source = new SourceHandler(segment, bytes);
		TaskCompletionSource reached = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		bool loseFinalResponse = failure == 2;
		int failBefore = 1;
		_applyBeforeFailure = failure == 1 ? 1 : 0;
		if (loseFinalResponse)
		{
			_afterMerge = async (number, _, token) =>
			{
				if (number == 1)
				{
					reached.TrySetResult();
					await release.Task.WaitAsync(token);
					throw new HttpRequestException("Lost acknowledgement after the API applied the final record.");
				}
			};
		}
		else
		{
			_beforeMerge = async (number, token) =>
			{
				if (number != failBefore)
				{
					return null;
				}
				reached.TrySetResult();
				await release.Task.WaitAsync(token);
				return new HttpResponseMessage(HttpStatusCode.ServiceUnavailable);
			};
		}
		using (DataStoreReplicator replicator = Replicator(source, type))
		{
			Task<bool> pending = replicator.TriggerNewReplicationsAsync();
			try
			{
				await reached.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.IsFalse(await HasReceiptAsync(segment));
				Assert.IsFalse(pending.IsCompleted);
			}
			finally
			{
				release.TrySetResult();
			}
			Assert.IsFalse(await pending.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.IsNotNull(replicator.State.LastBucket, "The observational checkpoint may advance past an unreceipted segment.");
		}
		Assert.IsFalse(await HasReceiptAsync(segment));
		Assert.AreEqual(1, _mergeCount, "A failed batch must not be retried inside the remote table.");
		Assert.AreEqual(3, _merges.Count);
		await RestartWorkerAsync();
		Assert.IsFalse(await HasReceiptAsync(segment));
		_beforeMerge = null;
		_afterMerge = null;
		int requestsBeforeRetry = _merges.Count;
		int resultsBeforeRetry = _changed.Count;
		using (DataStoreReplicator retry = Replicator(source, type))
		{
			Assert.IsTrue(await retry.TriggerNewReplicationsAsync());
		}
		Assert.IsTrue(await HasReceiptAsync(segment));
		AssertNativeRequests(entries, _merges.Skip(requestsBeforeRetry).ToArray());
		CollectionAssert.AreEqual(loseFinalResponse ? new[] { false, false, false } : new[] { failure == 0, true, type == TableType.Ref }, _changed.Skip(resultsBeforeRetry).ToArray());
		await AssertFinalStateAsync(type, entries);
		await RestartWorkerAsync();
		Assert.IsTrue(await HasReceiptAsync(segment));
		int completedRequests = _merges.Count;
		using (DataStoreReplicator completed = Replicator(source, type))
		{
			Assert.IsFalse(await completed.TriggerNewReplicationsAsync());
		}
		Assert.AreEqual(completedRequests, _merges.Count);
		Assert.AreEqual(2, source.Downloads, "A durable receipt must skip re-downloading a completed segment.");
		AssertReceiptOnlyWorker();
		_resolver.VerifyNoOtherCalls();
	}

	[TestMethod]
	[DataRow(false, 1)]
	[DataRow(false, 2)]
	[DataRow(true, 1)]
	[DataRow(true, 2)]
	public async Task CancellationOrLeadershipLossLeavesRemoteImportsRetryableAsync(bool loseLeadership, int stopAfter)
	{
		await StartPairAsync();
		(DataStorePartitionKey Key, byte[] Payload)[] nativeEntries = Entries(TableType.Ref);
		(DataStorePartitionKey Key, byte[] Payload)[] entries = Enumerable.Repeat(nativeEntries[0], 62).Concat(nativeEntries).ToArray();
		byte[] bytes = SegmentBytes(entries);
		DataStoreSegmentReplicationLogEvent segment = Segment(TableType.Ref, bytes);
		TaskCompletionSource applied = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		_afterMerge = async (number, _, token) =>
		{
			if (number == stopAfter)
			{
				applied.TrySetResult();
				await release.Task.WaitAsync(token);
			}
		};
		using CancellationTokenSource cancellation = new CancellationTokenSource(TimeSpan.FromSeconds(15));
		List<DataStoreMergeOutcome> outcomes = new();
		Task<bool> pending = ImportAsync(segment, bytes, outcomes.Add, cancellation.Token);
		try
		{
			await applied.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.IsFalse(await HasReceiptAsync(segment));
			if (loseLeadership)
			{
				_isLeader = false;
			}
			else
			{
				await cancellation.CancelAsync();
			}
		}
		finally
		{
			release.TrySetResult();
		}
		await Assert.ThrowsAsync<OperationCanceledException>(() => pending);
		Assert.IsFalse(await HasReceiptAsync(segment));
		Assert.AreEqual(Math.Min(stopAfter * 64, entries.Length), _merges.Count);
		DataStoreMergeOutcome[] acknowledged = new[] { DataStoreMergeOutcome.Inserted }
			.Concat(Enumerable.Repeat(DataStoreMergeOutcome.NoOp, 62))
			.Concat(new[] { DataStoreMergeOutcome.Inserted, DataStoreMergeOutcome.Updated }).ToArray();
		int acknowledgedCount = loseLeadership ? Math.Min(stopAfter * 64, entries.Length) : (stopAfter - 1) * 64;
		CollectionAssert.AreEqual(acknowledged[..acknowledgedCount], outcomes);
		Assert.IsTrue(_temporaryFiles.All(path => !File.Exists(path)));
		await RestartWorkerAsync();
		_isLeader = true;
		_afterMerge = null;
		Assert.IsTrue(await ImportAsync(segment, bytes));
		Assert.IsTrue(await HasReceiptAsync(segment));
		await AssertFinalStateAsync(TableType.Ref, nativeEntries);
		Assert.IsTrue(_temporaryFiles.All(path => !File.Exists(path)));
		AssertReceiptOnlyWorker();
	}

	[TestMethod]
	public async Task LostBatchAcknowledgementCannotOverwriteANewerLocalMutationAsync()
	{
		await StartPairAsync();
		(DataStorePartitionKey Key, byte[] Payload)[] entries = Entries(TableType.Ref);
		byte[] bytes = SegmentBytes(entries);
		DataStoreSegmentReplicationLogEvent segment = Segment(TableType.Ref, bytes);
		_afterMerge = (_, _, _) => throw new HttpRequestException("Lost batch acknowledgement.");
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => ImportAsync(segment, bytes));
		Assert.IsFalse(await HasReceiptAsync(segment));
		DataStoreRefRecord.Deserialize(entries[1].Payload, out DataStoreRefRecord newer);
		newer.Metadata = newer.Metadata with { MutationId = new CbObjectId(new byte[] { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4 }) };
		DataStoreTable<DataStoreRefRecord> table = _api!.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreRefRecord>();
		Assert.AreEqual(DataStoreMergeOutcome.Updated, await table.MergeAsync(segment.Keyspace, Prefix, s_first, newer, default));
		_afterMerge = null;
		Assert.IsTrue(await ImportAsync(segment, bytes));
		Assert.IsTrue(await HasReceiptAsync(segment));
		CollectionAssert.AreEqual(new[] { false, false, false }, _changed.TakeLast(3).ToArray());
		DataStorePartitionValue? actual = await table.ReadWithoutRefreshAsync(segment.Keyspace, Prefix, s_first, default);
		Assert.IsTrue(actual.HasValue);
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(newer), actual.Value.GetFirstRow());
	}

	[TestMethod]
	public async Task TruncatedSegmentAfterAFullBatchDoesNotGetAReceiptAsync()
	{
		await StartPairAsync();
		(DataStorePartitionKey Key, byte[] Payload)[] nativeEntries = Entries(TableType.Cid);
		(DataStorePartitionKey Key, byte[] Payload)[] entries = Enumerable.Repeat(nativeEntries[0], 64).Append(nativeEntries[1]).ToArray();
		byte[] bytes = SegmentBytes(entries);
		byte[] truncated = bytes[..^1];
		DataStoreSegmentReplicationLogEvent segment = Segment(TableType.Cid, truncated);
		await Assert.ThrowsExactlyAsync<EndOfStreamException>(() => ImportAsync(segment, truncated));
		Assert.AreEqual(64, _merges.Count);
		Assert.IsFalse(await HasReceiptAsync(segment));
		Assert.IsTrue(_temporaryFiles.All(path => !File.Exists(path)));
		DataStoreSegmentReplicationLogEvent repaired = new(segment.Keyspace, segment.Type, segment.Prefix, segment.SegmentId, bytes.Length);
		Assert.IsTrue(await ImportAsync(repaired, bytes));
		Assert.IsTrue(await HasReceiptAsync(repaired));
		AssertNativeRequests(entries, _merges.Skip(64).ToArray());
		CollectionAssert.AreEqual(Enumerable.Repeat(false, 64).Append(true).ToArray(), _changed.Skip(64).ToArray());
		await AssertFinalStateAsync(TableType.Cid, nativeEntries[..2]);
	}

	[TestMethod]
	[DataRow(TableType.Ref)]
	[DataRow(TableType.Cid)]
	public async Task SeedCheckpointDoesNotSuppressRemoteMergeAsync(TableType type)
	{
		await StartPairAsync();
		(DataStorePartitionKey Key, byte[] Payload)[] entries = Entries(type);
		if (type == TableType.Cid)
		{
			entries = entries[..2];
		}
		byte[] bytes = SegmentBytes(entries);
		DataStoreSegmentReplicationLogEvent segment = Segment(type, bytes);
		using SourceHandler source = new SourceHandler(segment, bytes);
		string? checkpoint;
		using (DataStoreReplicator seed = Replicator(source, type, DataStoreReplicationMode.Seed))
		{
			Assert.IsTrue(await seed.TriggerNewReplicationsAsync());
			checkpoint = seed.State.LastBucket;
			Assert.IsNotNull(checkpoint);
		}
		Assert.IsFalse(await HasReceiptAsync(segment));
		Assert.AreEqual(0, _requests.Count);
		string path = $"Objects/{type}/{segment.Keyspace}/{Prefix}/{segment.SegmentId}.bulk";
		Assert.IsTrue(_objects.Contains(path));
		string downloaded = Path.Combine(_roots[0], "seed-check.bulk");
		Assert.IsTrue(await _objects.GetFileAsync(segment.Keyspace, path, new FileInfo(downloaded), default));
		CollectionAssert.AreEqual(bytes, await File.ReadAllBytesAsync(downloaded));
		await RestartWorkerAsync();
		using (DataStoreReplicator seed = Replicator(source, type, DataStoreReplicationMode.Seed))
		{
			Assert.IsFalse(await seed.TriggerNewReplicationsAsync());
			Assert.AreEqual(checkpoint, seed.State.LastBucket);
		}
		Assert.AreEqual(1, source.Downloads);
		Assert.AreEqual(0, _requests.Count);
		using (DataStoreReplicator merge = Replicator(source, type))
		{
			Assert.IsTrue(await merge.TriggerNewReplicationsAsync());
			Assert.AreEqual(checkpoint, merge.State.LastBucket);
		}
		Assert.AreEqual(2, source.Downloads);
		AssertNativeRequests(entries, _merges.ToArray());
		Assert.IsTrue(await HasReceiptAsync(segment));
		await AssertFinalStateAsync(type, entries);
		await RestartWorkerAsync();
		Assert.IsTrue(await HasReceiptAsync(segment));
		using DataStoreReplicator completed = Replicator(source, type);
		Assert.IsFalse(await completed.TriggerNewReplicationsAsync());
		Assert.AreEqual(2, source.Downloads);
		AssertReceiptOnlyWorker();
	}

	[TestMethod]
	[DataRow(TableType.Ref)]
	[DataRow(TableType.Cid)]
	public async Task SeedCanCopyUnsupportedRecordsWithoutCompletingMergeAsync(TableType type)
	{
		await StartPairAsync();
		byte[] bytes = DataStoreSegmentTestData.CreateRecordSegmentBytes(s_first, new byte[] { 255, 255, 255, 255 });
		DataStoreSegmentReplicationLogEvent segment = Segment(type, bytes);
		using SourceHandler source = new SourceHandler(segment, bytes);
		using (DataStoreReplicator seed = Replicator(source, type, DataStoreReplicationMode.Seed))
		{
			Assert.IsTrue(await seed.TriggerNewReplicationsAsync());
		}
		Assert.IsTrue(_objects.Contains($"Objects/{type}/{segment.Keyspace}/{Prefix}/{segment.SegmentId}.bulk"));
		Assert.IsFalse(await HasReceiptAsync(segment));
		await RestartWorkerAsync();
		using DataStoreReplicator merge = Replicator(source, type);
		Assert.IsFalse(await merge.TriggerNewReplicationsAsync());
		Assert.IsFalse(await HasReceiptAsync(segment));
		Assert.IsFalse(await merge.TriggerNewReplicationsAsync());
		Assert.IsFalse(await HasReceiptAsync(segment));
		Assert.AreEqual(3, source.Downloads);
		Assert.AreEqual(0, _merges.Count, "The existing native import validator rejects unknown records before forwarding.");
		AssertReceiptOnlyWorker();
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task BlobReplicationUsesRemoteIndexAndSelectedCheckpointBackendAsync(bool blobCheckpoints)
	{
		_blobCheckpoints = blobCheckpoints;
		ReplicatorState? legacyState = null;
		_legacy.Setup(log => log.GetReplicatorStateAsync(s_namespace, Name)).ReturnsAsync(() => legacyState);
		_legacy.Setup(log => log.UpdateReplicatorStateAsync(s_namespace, Name, It.IsAny<ReplicatorState>()))
			.Callback<NamespaceId, string, ReplicatorState>((_, _, state) => legacyState = state).Returns(Task.CompletedTask);
		await StartPairAsync();
		byte[] bytes = new byte[] { 9, 8, 7, 6 };
		BlobId blob = BlobId.FromBlob(bytes);
		DateTime bucketTime = DateTime.UtcNow.AddMinutes(-15).ToReplicationBucket();
		string bucket = bucketTime.ToReplicationBucketIdentifier();
		ReplicationStateKey key = new ReplicationStateKey(s_namespace, Name, ReplicatorVersion.Blobs, Source);
		ReplicatorStateStore stateStore = _worker!.Services.GetRequiredService<ReplicatorStateStore>();
		await stateStore.WriteAsync(key, bucketTime.AddMinutes(-5).ToReplicationBucketIdentifier());
		int downloads = 0;
		using CallbackHandler handler = new CallbackHandler(request =>
		{
			if (request.RequestUri!.AbsolutePath == $"/api/v1/blobs/{s_namespace}/{blob}")
			{
				downloads++;
				return new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(bytes) };
			}
			List<BlobReplicationLogEvent> events = request.RequestUri.AbsolutePath.EndsWith("/" + bucket, StringComparison.Ordinal)
				? new List<BlobReplicationLogEvent> { new BlobReplicationLogEvent(s_namespace, blob, Guid.NewGuid(), bucket, bucketTime, BlobReplicationLogEvent.OpType.Added, null) }
				: new List<BlobReplicationLogEvent>();
			return new HttpResponseMessage(HttpStatusCode.OK) { Content = JsonContent.Create(new BlobReplicationLogEvents(events)) };
		});
		using BlobsReplicator replicator = ActivatorUtilities.CreateInstance<BlobsReplicator>(_worker.Services,
			new ReplicatorSettings { ConnectionString = Source, NamespaceToReplicate = s_namespace.ToString(), ReplicatorName = Name, Version = ReplicatorVersion.Blobs, MaxParallelReplications = 1 },
			new ClusterSettings(), new ClientFactory(handler));
		Assert.IsTrue(await replicator.TriggerNewReplicationsAsync());
		Assert.AreEqual(1, downloads);
		Assert.IsTrue(_requests.Any(request => request.StartsWith("GET /api/v2/datastore/blob/shared-pool/", StringComparison.Ordinal)));
		Assert.IsTrue(_requests.Any(request => request.StartsWith("PUT /api/v2/datastore/blob/shared-pool/", StringComparison.Ordinal)));
		await using BlobContents stored = await _worker.Services.GetRequiredService<IBlobService>().GetObjectAsync(s_namespace, blob);
		using MemoryStream copy = new MemoryStream();
		await stored.Stream.CopyToAsync(copy);
		CollectionAssert.AreEqual(bytes, copy.ToArray());
		string? completedBucket = (await stateStore.ReadAsync(key))!.LastBucket;
		Assert.IsNotNull(completedBucket);
		Assert.IsTrue(completedBucket.FromReplicationBucketIdentifier() >= bucketTime, "The checkpoint must advance past the seeded bucket and cover the downloaded blob.");
		Assert.AreEqual(blobCheckpoints, _worker.Services.GetRequiredService<IDataStoreTableLogService>().GetAllLogs().Any(log => DataStoreImportReceipt.IsCheckpointPartition(log.Type, log.Prefix)));
		_legacy.Verify(log => log.UpdateReplicatorStateAsync(s_namespace, Name, It.IsAny<ReplicatorState>()), blobCheckpoints ? Times.Never() : Times.AtLeastOnce());
		AssertReceiptOnlyWorker();
	}

	[TestMethod]
	[DataRow(TableType.Ref)]
	[DataRow(TableType.Cid)]
	public async Task SlowRemoteMergeDoesNotDelayAnotherTableSecondPassAsync(TableType slowType)
	{
		await StartPairAsync();
		TimeSpan timeout = TimeSpan.FromSeconds(15);
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		_beforeTableMerge = async (request, token) =>
		{
			if (request.RequestUri!.AbsolutePath.Contains($"/{slowType}/", StringComparison.OrdinalIgnoreCase))
			{
				entered.TrySetResult();
				await release.Task.WaitAsync(token);
			}
		};
		TableType fastType = slowType == TableType.Ref ? TableType.Cid : TableType.Ref;
		byte[] slowBytes = SegmentBytes(Entries(slowType)), fastBytes = SegmentBytes(Entries(fastType));
		DataStoreSegmentReplicationLogEvent slowSegment = Segment(slowType, slowBytes);
		using SourceHandler source = new(slowSegment, slowBytes);
		source.SetSegment(Segment(fastType, fastBytes), fastBytes);
		using DataStoreReplicator owner = ActivatorUtilities.CreateInstance<DataStoreReplicator>(_worker!.Services,
			new ReplicatorSettings { ConnectionString = Source, NamespaceToReplicate = s_namespace.ToString(), ReplicatorName = Name,
				Version = ReplicatorVersion.DataStore, MaxParallelReplications = 2 }, new ClusterSettings(), new ClientFactory(source));
		await using ReplicationService service = new(
			Mock.Of<IOptionsMonitor<ReplicationSettings>>(options => options.CurrentValue == new ReplicationSettings { Enabled = true }),
			Mock.Of<IOptionsMonitor<ClusterSettings>>(options => options.CurrentValue == new ClusterSettings()), _worker.Services,
			_leadership.Object, NullLogger<ReplicationService>.Instance);
		service.State.Replicators.Add(owner);
		DataStoreReplicationJob fast = owner.Jobs.Single(job => job.Type == fastType);
		DataStoreReplicationJob slow = owner.Jobs.Single(job => job.Type == slowType);
		DataStorePartitionKey addedKey = DataStoreRefRecord.GetPartitionKey(RefId.FromName("second-pass"));
		byte[] addedPayload = Entries(fastType)[1].Payload;
		IDataStoreTableService tables = _api!.Services.GetRequiredService<IDataStoreTableService>();
		Task<DataStorePartitionValue?> ReadAddedAsync() => fastType == TableType.Ref
			? tables.GetLocalTableByType<DataStoreRefRecord>().ReadWithoutRefreshAsync(KeyspaceId.FromNamespace(s_namespace), Prefix, addedKey, default)
			: tables.GetLocalTableByType<DataStoreCidRecord>().ReadWithoutRefreshAsync(s_pool, Prefix, addedKey, default);
		try
		{
			await service.OnPollAsync(service.State, default);
			await entered.Task.WaitAsync(timeout);
			Assert.IsTrue(await fast.Task.WaitAsync(timeout));
			Assert.IsFalse(slow.Task.IsCompleted);
			Assert.IsNull(await ReadAddedAsync());
			byte[] nextBytes = SegmentBytes(new[] { (addedKey, addedPayload) });
			DataStoreSegmentReplicationLogEvent next = Segment(fastType, nextBytes);
			source.SetSegment(next, nextBytes);
			await service.OnPollAsync(service.State, default);
			Assert.IsTrue(await fast.Task.WaitAsync(timeout));
			Assert.IsTrue(await HasReceiptAsync(next));
			DataStorePartitionValue? added = await ReadAddedAsync();
			Assert.IsTrue(added.HasValue);
			CollectionAssert.AreEqual(addedPayload, added.Value.GetFirstRow());
			Assert.IsFalse(await HasReceiptAsync(slowSegment));
			Assert.IsFalse(slow.Task.IsCompleted);
			release.TrySetResult();
			Assert.IsTrue(await slow.Task.WaitAsync(timeout));
			Assert.IsTrue(await HasReceiptAsync(slowSegment));
		}
		finally
		{
			release.TrySetResult();
			await owner.StopReplicatingAsync().WaitAsync(timeout);
		}
	}

	[TestMethod]
	public async Task BorrowedRemoteImportsPreservePartialAcknowledgementsAndReplayAsync()
	{
		_mergeTimeout = TimeSpan.FromSeconds(1);
		await StartPairAsync();
		byte[] bytes = SegmentBytes(Entries(TableType.Cid));
		DataStoreSegmentReplicationLogEvent target = Segment(TableType.Cid, bytes);
		DataStoreSegmentReplicationLogEvent sibling = new(s_pool, TableType.Cid, "cd", DataStoreSegmentId.NewId(), bytes.Length);
		TaskCompletionSource siblingEntered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource releaseSibling = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource finalTimeout = new(TaskCreationOptions.RunContinuationsAsynchronously);
		using AsyncCallbackHandler source = new(async (request, token) =>
		{
			string path = request.RequestUri!.AbsolutePath;
			HttpContent content;
			if (path.EndsWith("/prefixes", StringComparison.Ordinal))
			{
				List<DataStoreReplicationPartition> partitions = path.Contains("/Cid/", StringComparison.Ordinal)
					? new() { new(s_pool, Prefix), new(s_pool, "cd") } : new();
				content = JsonContent.Create(new DataStoreReplicationPartitions(partitions));
			}
			else
			{
				DataStoreSegmentReplicationLogEvent segment = path.Contains("/cd/", StringComparison.Ordinal) ? sibling : target;
				if (path.EndsWith("/segments", StringComparison.Ordinal))
				{
					content = JsonContent.Create(new DataStoreSegmentReplicationLogEvents(new() { segment }));
				}
				else
				{
					if (segment == sibling)
					{
						siblingEntered.TrySetResult();
						await releaseSibling.Task.WaitAsync(token);
					}
					content = new ByteArrayContent(bytes);
				}
			}
			return new HttpResponseMessage(HttpStatusCode.OK) { Content = content };
		});
		using Meter meter = new(nameof(BorrowedRemoteImportsPreservePartialAcknowledgementsAndReplayAsync));
		using MeterListener listener = new();
		long acknowledged = 0;
		listener.InstrumentPublished = (instrument, observer) =>
		{
			if (instrument.Meter.Name == meter.Name && instrument.Name == "datastore-replication.merge.records")
			{
				observer.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<long>((_, value, _, _) => Interlocked.Add(ref acknowledged, value));
		listener.Start();
		_afterMerge = async (number, _, token) =>
		{
			Assert.IsFalse(await HasReceiptAsync(target));
			if (number != 2)
			{
				try
				{
					await Task.Delay(Timeout.Infinite, token);
				}
				finally
				{
					if (number == 3)
					{
						finalTimeout.TrySetResult();
					}
				}
			}
		};
		using DataStoreReplicator owner = ActivatorUtilities.CreateInstance<DataStoreReplicator>(_worker!.Services,
			new ReplicatorSettings { ConnectionString = Source, NamespaceToReplicate = s_namespace.ToString(), ReplicatorName = Name,
				Version = ReplicatorVersion.DataStore, MaxParallelReplications = 2, DataStoreMaxParallelReplicationsPerJob = 2 },
			new ClusterSettings(), new ClientFactory(source), meter);
		Task<bool> pass = owner.Jobs.Single(job => job.Type == TableType.Cid).StartAsync();
		try
		{
			await siblingEntered.Task.WaitAsync(TimeSpan.FromSeconds(15));
			await finalTimeout.Task.WaitAsync(TimeSpan.FromSeconds(15));
			Assert.IsFalse(await HasReceiptAsync(target));
			Assert.AreEqual(2L, Interlocked.Read(ref acknowledged));
			CollectionAssert.AreEqual(new[] { 3, 2, 1 }, _batchCounts.ToArray());
			_afterMerge = null;
			releaseSibling.TrySetResult();
			Assert.IsTrue(await pass.WaitAsync(TimeSpan.FromSeconds(15)));
			Assert.IsFalse(await HasReceiptAsync(target));
			Assert.IsTrue(await HasReceiptAsync(sibling));
			Assert.AreEqual(5L, Interlocked.Read(ref acknowledged));
			Assert.IsTrue(await owner.TriggerNewReplicationsAsync());
			Assert.IsTrue(await HasReceiptAsync(target));
			Assert.AreEqual(8L, Interlocked.Read(ref acknowledged));
			Assert.IsFalse(await owner.TriggerNewReplicationsAsync());
			Assert.AreEqual(8L, Interlocked.Read(ref acknowledged));
			await AssertFinalStateAsync(TableType.Cid, Entries(TableType.Cid));
		}
		finally
		{
			releaseSibling.TrySetResult();
			await owner.StopReplicatingAsync();
		}
	}

	private async Task StartPairAsync()
	{
		_leadership.Setup(election => election.IsThisInstanceLeader()).Returns(() => _isLeader);
		_api = await StartHostAsync(false);
		_worker = await StartHostAsync(true);
	}

	private async Task<IHost> StartHostAsync(bool worker)
	{
		string root = Path.Combine(Path.GetTempPath(), "remote-replication-" + Guid.NewGuid().ToString("N"));
		_roots.Add(root);
		Dictionary<string, string?> settings = new Dictionary<string, string?>
		{
			["UnrealCloudDDC:ReferencesDbImplementation"] = "DataStore",
			["UnrealCloudDDC:ContentIdStoreImplementation"] = "DataStore",
			["UnrealCloudDDC:BlobIndexImplementation"] = "DataStore",
			["UnrealCloudDDC:ReplicationLogWriterImplementation"] = "Memory",
			["UnrealCloudDDC:StorageImplementations:0"] = "Memory",
			["UnrealCloudDDC:EventImplementation"] = "Local",
			["UnrealCloudDDC:DataStoreImplementation"] = "Filesystem",
			["DataStore:Enabled"] = "true", ["DataStore:RootDir"] = root,
			["DataStore:RefMergeWritesEnabled"] = "true", ["DataStore:DehydrationEnabled"] = "true",
			["DataStore:BlockPartitions:Enabled"] = "true",
			["DataStore:BlockPartitions:PayloadPaging:Enabled"] = "true",
			["DataStore:BlockPartitions:PayloadPaging:RootDir"] = Path.Combine(root, "payloads"),
			["DataStore:BlobReplicationCheckpointsEnabled"] = _blobCheckpoints.ToString(),
			["DataStore:RemoteEndpoint"] = "http://destination/",
			["DataStore:RebuildCron"] = "0 0 30 2 *",
			["PayloadBuffering:FilesystemTempPayloadRoot"] = Path.Combine(root, "temp"),
			["Redis:Enabled"] = "false", ["CacheRef:Enabled"] = "false",
			["S3:BucketName"] = "remote-replication", ["S3:SiteBucketsPerStoragePool:shared-pool:test"] = "remote-replication",
		};
		if (worker)
		{
			settings["DataStore:RemoteTables:0"] = "Ref";
			settings["DataStore:RemoteTables:1"] = "Blob";
			settings["DataStore:RemoteTables:2"] = "Cid";
		}
		IConfiguration configuration = new ConfigurationBuilder().AddJsonFile("appsettings.Testing.json").AddInMemoryCollection(settings).Build();
		IHost host = new HostBuilder().ConfigureWebHost(web => web.UseTestServer().UseConfiguration(configuration).UseEnvironment("Testing")
			.UseStartup<JupiterStartup>().ConfigureTestServices(services =>
			{
				services.AddSerilog((_, logger) => logger.ReadFrom.Configuration(configuration));
				services.AddSingleton<IDataStoreObjectStore>(_objects);
				services.AddSingleton(_leadership.Object);
				services.AddSingleton(_resolver.Object);
				services.AddSingleton(_legacy.Object);
				services.AddSingleton(Mock.Of<IServiceCredentials>());
				services.AddSingleton(Mock.Of<INamespacePolicyResolver>(resolver => resolver.GetPoliciesForNs(It.IsAny<NamespaceId>()) == new NamespacePolicy { StoragePool = "shared-pool", UseBlobIndexForExists = true }));
				if (worker)
				{
					services.AddHttpClient("DataStore", client => client.Timeout = _mergeTimeout).ConfigurePrimaryHttpMessageHandler(() => _api!.GetTestServer().CreateHandler())
						.AddHttpMessageHandler(() => new MergeHandler(this));
				}
			})).Build();
		if (worker)
		{
			_worker = host;
		}
		else
		{
			TrackHost(host);
		}
		await host.StartAsync();
		return host;
	}

	private async Task StopWorkerAsync()
	{
		IHost? host = _worker;
		_worker = null;
		if (host != null)
		{
			try
			{
				await host.StopAsync();
			}
			finally
			{
				if (host is IAsyncDisposable asyncHost)
				{
					await asyncHost.DisposeAsync();
				}
				else
				{
					host.Dispose();
				}
			}
		}
	}

	private async Task RestartWorkerAsync()
	{
		foreach (IDataStoreTableLog log in _worker!.Services.GetRequiredService<IDataStoreTableLogService>().GetAllLogs())
		{
			await log.FlushAsync();
		}
		await StopWorkerAsync();
		_worker = await StartHostAsync(true);
		AssertReceiptOnlyWorker();
	}

	private void AssertReceiptOnlyWorker()
	{
		IDataStoreTableService tables = _worker!.Services.GetRequiredService<IDataStoreTableService>();
		CollectionAssert.AreEquivalent(new[] { TableType.ImportReceipt }, tables.GetLocalTableTypes().ToArray());
		Assert.IsTrue(_worker.Services.GetRequiredService<IDataStoreTableLogService>().GetAllLogs().All(log => log.Type == TableType.ImportReceipt));
		string root = _worker.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue.RootDir;
		foreach (TableType type in new[] { TableType.Ref, TableType.Cid, TableType.Blob })
		{
			Assert.ThrowsExactly<NotSupportedException>(() => tables.RequireLocal(type));
			Assert.IsFalse(Directory.Exists(Path.Combine(root, type.ToString())));
		}
	}

	private async Task<bool> HasReceiptAsync(DataStoreSegmentReplicationLogEvent segment)
	{
		DataStorePartitionKey key = DataStoreImportReceipt.CreateKey(Source, segment.Type.ToString(), segment.Keyspace.ToString(), segment.Prefix, segment.SegmentId.ToString());
		DataStorePartitionValue? value = await _worker!.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreImportReceipt>()
			.ReadWithoutRefreshAsync(segment.Keyspace, key.ToString()[..2], key, default);
		if (value.HasValue)
		{
			value.Value.AsObject(out DataStoreImportReceipt receipt);
			Assert.IsFalse(receipt.IsCheckpoint);
		}
		return value.HasValue;
	}

	private Task<bool> ImportAsync(DataStoreSegmentReplicationLogEvent segment, byte[] bytes, Action<DataStoreMergeOutcome>? onRecordMerged = null, CancellationToken cancellationToken = default)
		=> _worker!.Services.GetRequiredService<DataStoreMergeImporter>().ImportAsync(Source, segment, async (file, token) =>
		{
			_temporaryFiles.Enqueue(file.FullName);
			await File.WriteAllBytesAsync(file.FullName, bytes, token);
			return true;
		}, onRecordMerged, cancellationToken);

	private DataStoreReplicator Replicator(SourceHandler source, TableType type, DataStoreReplicationMode mode = DataStoreReplicationMode.Merge)
		=> ActivatorUtilities.CreateInstance<DataStoreReplicator>(_worker!.Services,
			new ReplicatorSettings { ConnectionString = Source, NamespaceToReplicate = s_namespace.ToString(), ReplicatorName = Name,
				Version = ReplicatorVersion.DataStore, DataStoreReplicationMode = mode, DataStoreTableTypes = new[] { type.ToString(), "Blob", "ImportReceipt" }, MaxParallelReplications = 1 },
			new ClusterSettings(), new ClientFactory(source));

	private static DataStoreSegmentReplicationLogEvent Segment(TableType type, byte[] bytes)
		=> new DataStoreSegmentReplicationLogEvent(type == TableType.Ref ? KeyspaceId.FromNamespace(s_namespace) : s_pool, type, Prefix, DataStoreSegmentId.NewId(), bytes.LongLength);

	private static (DataStorePartitionKey Key, byte[] Payload)[] Entries(TableType type)
	{
		if (type == TableType.Cid)
		{
			return new[]
			{
				(s_first, DataStoreCidRecord.Serialize(new DataStoreCidRecord(BlobId.FromBlob(new byte[] { 1 })) { Weight = 1 })),
				(s_second, DataStoreCidRecord.Serialize(new DataStoreCidRecord(BlobId.FromBlob(new byte[] { 2 })) { Weight = 2 })),
				(s_first, DataStoreCidRecord.Serialize(new DataStoreCidRecord(BlobId.FromBlob(new byte[] { 3 })) { Weight = 3 })),
			};
		}
		byte[] payload = CbObject.Empty.GetView().ToArray();
		DataStoreRefRecord Record(byte version, bool deleted = false)
		{
			DataStoreRefRecord record = deleted ? new DataStoreRefRecord { Blob = Array.Empty<byte>() } : new DataStoreRefRecord(BlobId.FromBlob(payload), payload);
			record.Metadata = new DataStoreMergeMetadata(new CbObjectId(new byte[] { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, version }), DateTime.UtcNow.Ticks, deleted, !deleted);
			return record;
		}
		return new[] { (s_first, DataStoreRefRecord.Serialize(Record(1))), (s_second, DataStoreRefRecord.Serialize(Record(2))), (s_first, DataStoreRefRecord.Serialize(Record(3, true))) };
	}

	private static byte[] SegmentBytes((DataStorePartitionKey Key, byte[] Payload)[] entries)
	{
		using MemoryStream stream = new MemoryStream();
		new CbObjectStreamHeader().WriteToStream(stream);
		using BinaryWriter writer = new BinaryWriter(stream);
		foreach ((DataStorePartitionKey key, byte[] payload) in entries)
		{
			writer.Write(key.ToByteArray());
			writer.Write(payload.Length);
			writer.Write(payload);
		}
		return stream.ToArray();
	}

	private static void AssertNativeRequests((DataStorePartitionKey Key, byte[] Payload)[] entries, DataStoreMergeEntry[] requests)
	{
		Assert.AreEqual(entries.Length, requests.Length);
		for (int index = 0; index < entries.Length; index++)
		{
			Assert.AreEqual(Convert.ToHexStringLower(entries[index].Key.ToByteArray()), requests[index].Key);
			CollectionAssert.AreEqual(entries[index].Payload, requests[index].Payload.ToArray());
		}
	}

	private async Task AssertFinalStateAsync(TableType type, (DataStorePartitionKey Key, byte[] Payload)[] entries)
	{
		IDataStoreTableService tables = _api!.Services.GetRequiredService<IDataStoreTableService>();
		KeyspaceId keyspace = type == TableType.Ref ? KeyspaceId.FromNamespace(s_namespace) : s_pool;
		await _api.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, type, Prefix).FlushAsync();
		Assert.IsTrue(await tables.DehydratePrefixIfIdleAsync(type, keyspace, Prefix, TimeSpan.Zero, default), "Final state must be read back from persisted segments.");
		DataStorePartitionValue? first;
		DataStorePartitionValue? second;
		if (type == TableType.Ref)
		{
			first = await tables.GetLocalTableByType<DataStoreRefRecord>().ReadWithoutRefreshAsync(keyspace, Prefix, s_first, default);
			second = await tables.GetLocalTableByType<DataStoreRefRecord>().ReadWithoutRefreshAsync(keyspace, Prefix, s_second, default);
		}
		else
		{
			first = await tables.GetLocalTableByType<DataStoreCidRecord>().ReadWithoutRefreshAsync(keyspace, Prefix, s_first, default);
			second = await tables.GetLocalTableByType<DataStoreCidRecord>().ReadWithoutRefreshAsync(keyspace, Prefix, s_second, default);
		}
		Assert.IsTrue(first.HasValue);
		Assert.IsTrue(second.HasValue);
		CollectionAssert.AreEqual(entries[type == TableType.Ref ? 2 : 0].Payload, first.Value.GetFirstRow());
		CollectionAssert.AreEqual(entries[1].Payload, second.Value.GetFirstRow());
	}

	private sealed class MergeHandler : DelegatingHandler
	{
		private readonly RemoteDataStoreReplicationTests _owner;
		public MergeHandler(RemoteDataStoreReplicationTests owner) => _owner = owner;
		protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
		{
			Assert.AreEqual("destination", request.RequestUri!.Host);
			_owner._requests.Enqueue(request.Method + " " + request.RequestUri.AbsolutePath);
			if (!request.RequestUri.AbsolutePath.EndsWith("/merge", StringComparison.Ordinal))
			{
				return await base.SendAsync(request, cancellationToken);
			}
			Assert.AreEqual(CustomMediaTypeNames.UnrealCompactBinary, request.Content!.Headers.ContentType!.MediaType);
			byte[] requestBytes = await request.Content.ReadAsByteArrayAsync(cancellationToken);
			DataStoreMergeRequest model = CbSerializer.Deserialize<DataStoreMergeRequest>(requestBytes);
			_owner._batchCounts.Enqueue(model.Records.Length);
			_owner._batchBytes.Enqueue(requestBytes.Length);
			foreach (DataStoreMergeEntry entry in model.Records)
			{
				_owner._merges.Enqueue(entry);
			}
			int number = Interlocked.Increment(ref _owner._mergeCount);
			if (_owner._beforeTableMerge != null)
			{
				await _owner._beforeTableMerge(request, cancellationToken);
			}
			HttpResponseMessage? injected = _owner._beforeMerge == null ? null : await _owner._beforeMerge(number, cancellationToken);
			if (injected != null)
			{
				try
				{
					if (_owner._applyBeforeFailure > 0)
					{
						// Model a server failure after it acknowledged only a prefix of this non-atomic batch.
						using HttpRequestMessage partial = new(request.Method, request.RequestUri);
						foreach (KeyValuePair<string, IEnumerable<string>> header in request.Headers)
						{
							partial.Headers.TryAddWithoutValidation(header.Key, header.Value);
						}
						partial.Content = new ByteArrayContent(CbSerializer.Serialize(new DataStoreMergeRequest
						{
							Records = model.Records.Take(_owner._applyBeforeFailure).ToArray(),
						}).GetView().ToArray());
						partial.Content.Headers.ContentType = request.Content.Headers.ContentType;
						using HttpResponseMessage applied = await base.SendAsync(partial, cancellationToken);
						Assert.AreEqual(HttpStatusCode.OK, applied.StatusCode);
					}
					return injected;
				}
				catch
				{
					injected.Dispose();
					throw;
				}
			}
			HttpResponseMessage response = await base.SendAsync(request, cancellationToken);
			try
			{
				Assert.AreEqual(HttpStatusCode.OK, response.StatusCode, await response.Content.ReadAsStringAsync(cancellationToken));
				DataStoreMergeResponse result = CbSerializer.Deserialize<DataStoreMergeResponse>(await response.Content.ReadAsByteArrayAsync(cancellationToken));
				foreach (bool changed in result.Changed)
				{
					_owner._changed.Enqueue(changed);
				}
				if (_owner._afterMerge != null)
				{
					await _owner._afterMerge(number, response, cancellationToken);
				}
				return response;
			}
			catch
			{
				response.Dispose();
				throw;
			}
		}
	}

	private sealed class SourceHandler : HttpMessageHandler
	{
		private readonly ConcurrentDictionary<TableType, (DataStoreSegmentReplicationLogEvent Segment, byte[] Bytes)> _tables = new();
		private int _downloads;
		public int Downloads => Volatile.Read(ref _downloads);
		public SourceHandler(DataStoreSegmentReplicationLogEvent segment, byte[] bytes) => SetSegment(segment, bytes);
		public void SetSegment(DataStoreSegmentReplicationLogEvent segment, byte[] bytes) => _tables[segment.Type] = (segment, bytes);
		protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
		{
			Assert.AreEqual("source", request.RequestUri!.Host);
			string path = request.RequestUri.AbsolutePath;
			(DataStoreSegmentReplicationLogEvent segment, byte[] bytes) = _tables[Enum.Parse<TableType>(path.Split('/')[5])];
			HttpContent content;
			if (path == $"/api/v1/replication-log/datastore/{segment.Type}/prefixes")
			{
				Assert.AreEqual("?namespace=" + s_namespace, request.RequestUri.Query);
				content = JsonContent.Create(new DataStoreReplicationPartitions(new List<DataStoreReplicationPartition> { new DataStoreReplicationPartition(segment.Keyspace, Prefix) }));
			}
			else if (path == $"/api/v1/replication-log/datastore/{segment.Type}/{segment.Keyspace}/{Prefix}/segments")
			{
				content = JsonContent.Create(new DataStoreSegmentReplicationLogEvents(new List<DataStoreSegmentReplicationLogEvent> { segment }));
			}
			else
			{
				Assert.AreEqual($"/api/v1/replication-log/datastore/{segment.Type}/{segment.Keyspace}/{Prefix}/{segment.SegmentId}", path);
				Interlocked.Increment(ref _downloads);
				content = new ByteArrayContent(bytes);
			}
			return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = content });
		}
	}

	private sealed class ClientFactory : IHttpClientFactory
	{
		private readonly HttpMessageHandler _handler;
		public ClientFactory(HttpMessageHandler handler) => _handler = handler;
		public HttpClient CreateClient(string name) => new HttpClient(_handler, disposeHandler: false);
	}

	private sealed class AsyncCallbackHandler : HttpMessageHandler
	{
		private readonly Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>> _callback;
		public AsyncCallbackHandler(Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>> callback) => _callback = callback;
		protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) => _callback(request, cancellationToken);
	}

	private sealed class CallbackHandler : HttpMessageHandler
	{
		private readonly Func<HttpRequestMessage, HttpResponseMessage> _callback;
		public CallbackHandler(Func<HttpRequestMessage, HttpResponseMessage> callback) => _callback = callback;
		protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) => Task.FromResult(_callback(request));
	}
}
