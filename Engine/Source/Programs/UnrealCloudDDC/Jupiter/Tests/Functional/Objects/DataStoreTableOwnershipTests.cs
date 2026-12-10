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
using System.Net.Http.Headers;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using Moq.Contrib.HttpClient;
using Serilog;

namespace Jupiter.FunctionalTests.Replication;

[TestClass]
[DoNotParallelize]
public class DataStoreTableOwnershipTests : FunctionalTestBase
{
	private static readonly TableType[] s_applicationTables = { TableType.Ref, TableType.Blob, TableType.Cid };
	private readonly List<string> _roots = new List<string>();
	private readonly ConcurrentQueue<string> _requests = new ConcurrentQueue<string>();
	private readonly Mock<ILogger<DataStoreTableLogService>> _tableLogLogger = new Mock<ILogger<DataStoreTableLogService>>();
	private Func<HttpRequestMessage, HttpResponseMessage>? _onRequest;
	private Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>>? _onRequestAsync;

	[TestCleanup]
	public async Task CleanupAsync()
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

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ReceiptOnlyLifecycleAndRestartAsync(bool freshDisk)
	{
		InMemoryDataStoreObjectStore objects = new InMemoryDataStoreObjectStore();
		string root = NewRoot();
		KeyspaceId keyspace = new KeyspaceId("ownership-test");
		const string Prefix = "ab";
		DataStorePartitionKey key = new DataStorePartitionKey(new byte[20]);
		foreach (TableType type in s_applicationTables)
		{
			DataStoreSegmentId segment = DataStoreSegmentId.NewId();
			objects.Seed($"Objects/{type}/{keyspace}/{Prefix}/{segment}.bulk", new byte[] { 1, 2, 3 });
			// Old application-table files must also be ignored on a worker switched to remote ownership.
			string directory = Path.Combine(root, type.ToString(), keyspace.ToString(), Prefix);
			Directory.CreateDirectory(directory);
			await File.WriteAllBytesAsync(Path.Combine(directory, segment + ".bulk"), new byte[] { 1, 2, 3 });
		}
		DataStoreSegmentId receiptSegment = DataStoreSegmentId.NewId();
		objects.Seed($"Objects/ImportReceipt/{keyspace}/{Prefix}/{receiptSegment}.bulk",
			DataStoreSegmentTestData.CreateRecordSegmentBytes(key, DataStoreImportReceipt.Serialize(new DataStoreImportReceipt())));
		IHost host = await StartHostAsync(objects, root, s_applicationTables);
		IDataStoreTableService tables = host.Services.GetRequiredService<IDataStoreTableService>();
		DataStoreTableLogService logs = (DataStoreTableLogService)host.Services.GetRequiredService<IDataStoreTableLogService>();
		DataStoreSpeculativeHydrationService hydration = host.Services.GetRequiredService<DataStoreSpeculativeHydrationService>();
		await hydration.PostReadyCompletion;
		Assert.IsTrue(tables.IsPrefixHydrated(TableType.ImportReceipt, keyspace, Prefix));
		Assert.IsNotNull(await tables.GetLocalTableByType<DataStoreImportReceipt>().ReadWithoutRefreshAsync(keyspace, Prefix, key, default));
		long remoteSelections = 0;
		using MeterListener selectionListener = new MeterListener();
		selectionListener.InstrumentPublished = (instrument, listener) =>
		{
			if (instrument.Name == "datastore.speculative_hydration.selected")
			{
				listener.EnableMeasurementEvents(instrument);
			}
		};
		selectionListener.SetMeasurementEventCallback<long>((_, value, tags, _) =>
		{
			foreach (KeyValuePair<string, object?> tag in tags)
			{
				if (tag.Key == "datastore.table_type" && tag.Value is "Ref" or "Blob" or "Cid")
				{
					Interlocked.Add(ref remoteSelections, value);
				}
			}
		});
		selectionListener.Start();
		foreach (TableType type in s_applicationTables)
		{
			Assert.ThrowsExactly<NotSupportedException>(() => logs.GetLogFor(keyspace, type, Prefix));
			await Assert.ThrowsExactlyAsync<NotSupportedException>(() => tables.HydratePrefixAsync(type, keyspace, Prefix, default));
			Assert.IsFalse(hydration.SelectPhases(type, keyspace, Prefix).PreReady);
			Assert.IsFalse(await hydration.HydratePreReadyAsync(type, keyspace, Prefix, default));
			hydration.QueuePostReady(type, keyspace, Prefix);
			Assert.AreEqual(0L, Volatile.Read(ref remoteSelections), "Remote candidates must not be queued, even after post-ready workers have completed.");
			await host.Services.GetRequiredService<ICloudEventPublisher>().PublishMessageAsync(new DataStoreNewSegmentMessage(keyspace, type, Prefix, DataStoreSegmentId.NewId()));
			// GetLogFor rejects remote ownership before the async-void handler's first await, so a missing guard logs synchronously.
			_tableLogLogger.Verify(logger => logger.Log(LogLevel.Error, It.IsAny<EventId>(), It.IsAny<It.IsAnyType>(),
				It.IsAny<Exception?>(), It.IsAny<Func<It.IsAnyType, Exception?, string>>()), Times.Never);
			AssertLocalReceiptState(host, objects);
		}
		Assert.ThrowsExactly<NotSupportedException>(() => tables.GetLocalTableByType<DataStoreRefRecord>());
		Assert.ThrowsExactly<NotSupportedException>(() => tables.GetLocalTableByType<DataStoreBlobRecord>());
		Assert.ThrowsExactly<NotSupportedException>(() => tables.GetLocalTableByType<DataStoreCidRecord>());

		const string NotificationPrefix = "notified";
		DataStoreSegmentId notification = DataStoreSegmentId.NewId();
		objects.Seed($"Objects/ImportReceipt/{keyspace}/{NotificationPrefix}/{notification}.bulk",
			DataStoreSegmentTestData.CreateRecordSegmentBytes(key, DataStoreImportReceipt.Serialize(new DataStoreImportReceipt())));
		await host.Services.GetRequiredService<ICloudEventPublisher>().PublishMessageAsync(new DataStoreNewSegmentMessage(keyspace, TableType.ImportReceipt, NotificationPrefix, notification));
		Assert.IsTrue(await TestWait.UntilAsync(() => tables.IsPrefixHydrated(TableType.ImportReceipt, keyspace, NotificationPrefix), TimeSpan.FromSeconds(10)));
		Assert.IsNotNull(await tables.GetLocalTableByType<DataStoreImportReceipt>().ReadWithoutRefreshAsync(keyspace, NotificationPrefix, key, default));

		const string WrittenPrefix = "written";
		await tables.GetLocalTableByType<DataStoreImportReceipt>().InsertAsync(keyspace, WrittenPrefix, key, new DataStoreImportReceipt(), true, default);
		using (CancellationTokenSource flushDeadline = new CancellationTokenSource(TimeSpan.FromSeconds(10)))
		{
			while (!await logs.OnPollAsync(new DataStoreTableLogServicePollingState(), flushDeadline.Token).WaitAsync(flushDeadline.Token))
			{
				await Task.Delay(10, flushDeadline.Token);
			}
		}
		await logs.ReconcilePrefixesAsync(default);
		await host.Services.GetRequiredService<DataStoreRetentionService>().OnPollAsync(new object(), default);
		await host.Services.GetRequiredService<DataStoreRebuildService>().OnRunAsync(default);
		Assert.IsTrue(objects.StoredPaths.Any(path => path.StartsWith($"Objects/ImportReceipt/{keyspace}/{WrittenPrefix}/", StringComparison.Ordinal)));
		AssertLocalReceiptState(host, objects);
		AssertLocalMetrics();
		await CleanupHostsAsync();
		Assert.IsTrue(objects.FetchedPaths.All(path => path.StartsWith("Objects/ImportReceipt/", StringComparison.Ordinal)));

		IHost restarted = await StartHostAsync(objects, freshDisk ? NewRoot() : root, s_applicationTables);
		Assert.IsNotNull(await restarted.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreImportReceipt>()
			.ReadWithoutRefreshAsync(keyspace, WrittenPrefix, key, default));
		AssertLocalReceiptState(restarted, objects);
		Assert.AreEqual(0, _requests.Count);
	}

	private static void AssertLocalMetrics()
	{
		List<string> measuredTables = new List<string>();
		using MeterListener listener = new MeterListener();
		listener.InstrumentPublished = (instrument, current) =>
		{
			if (instrument.Name is "datastore.partition.engine" or "datastore.rebuild.pending_segments")
			{
				current.EnableMeasurementEvents(instrument);
			}
		};
		void RecordTags(ReadOnlySpan<KeyValuePair<string, object?>> tags)
		{
			foreach (KeyValuePair<string, object?> tag in tags)
			{
				if (tag.Key == "datastore.table_type")
				{
					measuredTables.Add((string)tag.Value!);
				}
			}
		}
		listener.SetMeasurementEventCallback<int>((_, _, tags, _) => RecordTags(tags));
		listener.SetMeasurementEventCallback<long>((_, _, tags, _) => RecordTags(tags));
		listener.Start();
		listener.RecordObservableInstruments();
		Assert.IsTrue(measuredTables.Count >= 2);
		Assert.IsTrue(measuredTables.All(type => type == TableType.ImportReceipt.ToString()));
	}

	private static void AssertLocalReceiptState(IHost host, InMemoryDataStoreObjectStore objects)
	{
		IDataStoreTableService tables = host.Services.GetRequiredService<IDataStoreTableService>();
		CollectionAssert.AreEquivalent(new[] { TableType.ImportReceipt }, tables.GetLocalTableTypes().ToArray());
		Assert.IsTrue(host.Services.GetRequiredService<IDataStoreTableLogService>().GetAllLogs().All(log => log.Type == TableType.ImportReceipt));
		Assert.IsTrue(objects.FetchedPaths.All(path => path.StartsWith("Objects/ImportReceipt/", StringComparison.Ordinal)));
		Assert.IsTrue(tables.GetPendingRebuilds().All(work => work.Type == TableType.ImportReceipt));
		Assert.IsTrue(tables.GetPendingMaintenance().All(work => work.Type == TableType.ImportReceipt));
		Assert.AreEqual(0, host.Services.GetRequiredService<BlockPayloadStorage>().Statistics.Files);
	}

	[TestMethod]
	public async Task LocalRefResolvesRemoteCidAndRefreshesBlobInStoragePoolAsync()
	{
		NamespaceId ns = new NamespaceId("ownership-test");
		KeyspaceId pool = KeyspaceId.FromStoragePool("separate-pool");
		BlobId blob = BlobId.FromBlob(new byte[] { 1 });
		ContentId cid = ContentId.FromBlobIdentifier(BlobId.FromBlob(new byte[] { 2 }));
		_onRequest = request =>
		{
			if (request.Method == HttpMethod.Get)
			{
				Assert.AreEqual($"/api/v2/datastore/cid/{pool}/{Convert.ToHexStringLower(cid.HashData.AsSpan(0, 1))}/{Convert.ToHexStringLower(DataStoreCidRecord.GetPartitionKey(cid).ToByteArray())}", request.RequestUri!.AbsolutePath);
				StringAssert.Contains(request.RequestUri.Query, "consistentRead=True", StringComparison.Ordinal);
				StringAssert.Contains(request.RequestUri.Query, "includePayload=True", StringComparison.Ordinal);
				byte[] payload = DataStoreCidRecord.Serialize(new DataStoreCidRecord(blob));
				ByteArrayContent content = new ByteArrayContent(CbSerializer.Serialize(new DataStoreRecordResponse { Payload = payload, SerializedLength = payload.Length, IsFinalized = true }).GetView().ToArray());
				content.Headers.ContentType = new MediaTypeHeaderValue("application/x-ue-cb");
				return new HttpResponseMessage(HttpStatusCode.OK) { Content = content };
			}
			Assert.AreEqual(HttpMethod.Post, request.Method);
			Assert.AreEqual($"/api/v2/datastore/blob/{pool}/{DataStoreBlobIndex.CalculatePrefix(blob)}/{Convert.ToHexStringLower(DataStoreBlobRecord.GetPartitionKey(blob).ToByteArray())}/refresh", request.RequestUri!.AbsolutePath);
			Assert.AreEqual(string.Empty, request.RequestUri.Query);
			return new HttpResponseMessage(HttpStatusCode.NoContent);
		};
		IHost host = await StartHostAsync(new InMemoryDataStoreObjectStore(), NewRoot(), new[] { TableType.Blob, TableType.Cid });
		IBlobService blobService = host.Services.GetRequiredService<IBlobService>();
		await blobService.PutObjectAsync(ns, new byte[] { 1 }, blob);
		CbWriter writer = new CbWriter();
		writer.BeginObject();
		writer.WriteBinaryAttachment("dependency", cid.AsIoHash());
		writer.EndObject();
		byte[] payload = writer.ToByteArray();
		IDataStoreTableService tables = host.Services.GetRequiredService<IDataStoreTableService>();
		await tables.GetTableByType<DataStoreRefRecord>().InsertAsync(KeyspaceId.FromNamespace(ns), "bucket", new DataStorePartitionKey(new byte[20]),
			new DataStoreRefRecord(BlobId.FromBlob(payload), payload), true, default);

		CollectionAssert.AreEquivalent(new[] { TableType.Ref, TableType.ImportReceipt }, tables.GetLocalTableTypes().ToArray());
		Assert.IsTrue(host.Services.GetRequiredService<IDataStoreTableLogService>().GetAllLogs().All(log => log.Type == TableType.Ref));
		Assert.AreEqual(2, _requests.Count);
		Assert.AreEqual(1, _requests.Count(path => path.StartsWith("GET /api/v2/datastore/cid/", StringComparison.Ordinal)));
		Assert.AreEqual(1, _requests.Count(path => path.StartsWith("POST /api/v2/datastore/blob/", StringComparison.Ordinal)));
	}

	[TestMethod]
	[DataRow(TableType.Ref)]
	[DataRow(TableType.Cid)]
	public async Task SeedCopiesRawSegmentsAndKeepsCheckpointsLocalAsync(TableType type)
	{
		InMemoryDataStoreObjectStore objects = new InMemoryDataStoreObjectStore();
		IHost host = await StartHostAsync(objects, NewRoot(), s_applicationTables);
		KeyspaceId keyspace = new KeyspaceId(type == TableType.Ref ? "ownership-test" : "separate-pool");
		byte[] bytes = DataStoreSegmentTestData.CreateRecordSegmentBytes(new DataStorePartitionKey(new byte[20]), new byte[] { 4, 3, 2, 1 });
		DataStoreSegmentReplicationLogEvent segment = new DataStoreSegmentReplicationLogEvent(keyspace, type, "ab", DataStoreSegmentId.NewId(), bytes.LongLength);
		string segmentUrl = $"http://localhost/api/v1/replication-log/datastore/{type}/{keyspace}/ab/{segment.SegmentId}";
		Mock<HttpMessageHandler> handler = new Mock<HttpMessageHandler>();
		handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{type}/prefixes?namespace=ownership-test")
			.ReturnsResponse(JsonSerializer.Serialize(new DataStoreReplicationPartitions(new List<DataStoreReplicationPartition> { new DataStoreReplicationPartition(keyspace, "ab") })), "application/json");
		handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{type}/{keyspace}/ab/segments")
			.ReturnsResponse(JsonSerializer.Serialize(new DataStoreSegmentReplicationLogEvents(new List<DataStoreSegmentReplicationLogEvent> { segment })), "application/json");
		handler.SetupRequest(segmentUrl).ReturnsResponse(bytes, "application/octet-stream");
		using DataStoreReplicator replicator = ActivatorUtilities.CreateInstance<DataStoreReplicator>(host.Services, new ReplicatorSettings
		{
			ConnectionString = "http://localhost", NamespaceToReplicate = "ownership-test", ReplicatorName = "remote-seed",
			Version = ReplicatorVersion.DataStore, DataStoreReplicationMode = DataStoreReplicationMode.Seed,
			DataStoreTableTypes = new[] { type.ToString() }, MaxParallelReplications = 2,
		}, new ClusterSettings(), handler.CreateClientFactory());
		Assert.IsTrue(await replicator.TriggerNewReplicationsAsync());
		Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
		handler.VerifyRequest(segmentUrl, Times.Once());
		Assert.IsTrue(objects.Contains($"Objects/{type}/{keyspace}/ab/{segment.SegmentId}.bulk"));
		AssertLocalReceiptState(host, objects);
		IDataStoreTableLog[] logs = host.Services.GetRequiredService<IDataStoreTableLogService>().GetAllLogs().ToArray();
		ReplicationStateKey stateKey = new ReplicationStateKey(new NamespaceId("ownership-test"), "remote-seed", ReplicatorVersion.DataStore, "http://localhost/");
		DataStorePartitionValue checkpoint = (await host.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreImportReceipt>()
			.ReadWithoutRefreshAsync(new KeyspaceId("ownership-test"), stateKey.Prefix, stateKey.Key, default))!.Value;
		checkpoint.AsObject(out DataStoreImportReceipt expectedCheckpoint);
		Assert.IsTrue(expectedCheckpoint.IsCheckpoint);
		Assert.IsTrue(logs.Length > 0);
		Assert.IsTrue(logs.All(log => DataStoreImportReceipt.IsCheckpointPartition(log.Type, log.Prefix)), "Seed must create checkpoints without completion receipts.");
		foreach (IDataStoreTableLog log in logs)
		{
			await log.FlushAsync();
		}
		await CleanupHostsAsync();
		IHost restarted = await StartHostAsync(objects, NewRoot(), s_applicationTables);
		AssertLocalReceiptState(restarted, objects);
		DataStoreTable<DataStoreImportReceipt> receipts = restarted.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreImportReceipt>();
		DataStorePartitionValue recovered = (await receipts.ReadWithoutRefreshAsync(new KeyspaceId("ownership-test"), stateKey.Prefix, stateKey.Key, default))!.Value;
		recovered.AsObject(out DataStoreImportReceipt actualCheckpoint);
		Assert.AreEqual(expectedCheckpoint, actualCheckpoint);
		Assert.IsTrue(receipts.GetPrefixesForNamespaceAsync(new KeyspaceId("ownership-test"), default).All(prefix => prefix.StartsWith(DataStoreImportReceipt.CheckpointPrefix, StringComparison.Ordinal)));
		Assert.IsTrue(restarted.Services.GetRequiredService<IDataStoreTableLogService>().GetAllLogs().Any());
		Assert.AreEqual(0, _requests.Count);
		FileInfo copiedSegment = new FileInfo(Path.Combine(NewRoot(), "copied.bulk"));
		Assert.IsTrue(await objects.GetFileAsync(keyspace, $"Objects/{type}/{keyspace}/ab/{segment.SegmentId}.bulk", copiedSegment, default));
		CollectionAssert.AreEqual(bytes, await File.ReadAllBytesAsync(copiedSegment.FullName));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CancelledRefDependencyRefreshRemainsDueAfterRestartAsync(bool background)
	{
		NamespaceId ns = new NamespaceId("ownership-test");
		KeyspaceId keyspace = KeyspaceId.FromNamespace(ns);
		BlobId blob = BlobId.FromBlob(new byte[] { 1 });
		byte[] payload = CbObject.Build(writer => writer.WriteBinaryAttachment("dependency", blob.AsIoHash())).GetView().ToArray();
		DataStoreRefRecord record = new DataStoreRefRecord(BlobId.FromBlob(payload), payload)
		{
			Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow.AddDays(-8), isFinalized: true),
		};
		DataStorePartitionKey key = new DataStorePartitionKey(new byte[20]);
		DataStoreSegmentId segment = new DataStoreSegmentId(0, (uint)(DateTimeOffset.UtcNow.AddDays(-8).ToUnixTimeSeconds() - 1_609_459_200), 0, 1);
		InMemoryDataStoreObjectStore objects = new InMemoryDataStoreObjectStore();
		objects.Seed($"Objects/Ref/{keyspace}/bucket/{segment}.bulk", DataStoreSegmentTestData.CreateRecordSegmentBytes(key, DataStoreRefRecord.Serialize(record)));
		TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource cancelled = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		CancellationToken observed = default;
		_onRequestAsync = async (request, token) =>
		{
			Assert.AreEqual(HttpMethod.Post, request.Method);
			StringAssert.EndsWith(request.RequestUri!.AbsolutePath, "/refresh", StringComparison.Ordinal);
			observed = token;
			entered.TrySetResult();
			try
			{
				await release.Task.WaitAsync(token);
				return new HttpResponseMessage(HttpStatusCode.NoContent);
			}
			catch (OperationCanceledException) when (token.IsCancellationRequested)
			{
				cancelled.TrySetResult();
				throw;
			}
		};
		IHost host = await StartHostAsync(objects, NewRoot(), new[] { TableType.Blob }, background);
		await host.Services.GetRequiredService<IBlobService>().PutObjectAsync(ns, new byte[] { 1 }, blob);
		IDataStoreTable<DataStoreRefRecord> refs = host.Services.GetRequiredService<IDataStoreTableService>().GetTableByType<DataStoreRefRecord>();
		using CancellationTokenSource requestCancellation = new CancellationTokenSource();
		Task operation = background
			? refs.FindAsync(keyspace, "bucket", key, cancellationToken: requestCancellation.Token)
			: refs.EnsureRefreshAsync(keyspace, "bucket", key, true, requestCancellation.Token);
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			if (background)
			{
				await operation.WaitAsync(TimeSpan.FromSeconds(10));
				await requestCancellation.CancelAsync();
				Assert.IsFalse(observed.IsCancellationRequested, "Accepted background work must outlive the initiating request.");
				using CancellationTokenSource deadline = new CancellationTokenSource();
				await deadline.CancelAsync();
				DataStoreRefreshService refreshes = host.Services.GetRequiredService<DataStoreRefreshService>();
				await Assert.ThrowsAsync<OperationCanceledException>(() => refreshes.DrainAsync(deadline.Token).WaitAsync(TimeSpan.FromSeconds(10)));
				Assert.AreEqual(0, refreshes.PendingCount);
			}
			else
			{
				Assert.IsFalse(operation.IsCompleted);
				await requestCancellation.CancelAsync();
				await Assert.ThrowsAsync<OperationCanceledException>(() => operation.WaitAsync(TimeSpan.FromSeconds(10)));
			}
			Assert.IsTrue(cancelled.Task.IsCompletedSuccessfully);
			Assert.IsTrue(observed.IsCancellationRequested);
			Assert.AreEqual(1, _requests.Count);
		}
		finally
		{
			release.TrySetCanceled();
		}
		await CleanupHostsAsync();
		_onRequestAsync = (_, _) => Task.FromResult(new HttpResponseMessage(HttpStatusCode.NoContent));
		IHost restarted = await StartHostAsync(objects, NewRoot(), new[] { TableType.Blob });
		await restarted.Services.GetRequiredService<IBlobService>().PutObjectAsync(ns, new byte[] { 1 }, blob);
		IDataStoreTable<DataStoreRefRecord> restartedRefs = restarted.Services.GetRequiredService<IDataStoreTableService>().GetTableByType<DataStoreRefRecord>();
		await restartedRefs.EnsureRefreshAsync(keyspace, "bucket", key, true, default);
		Assert.AreEqual(2, _requests.Count, "Restart must retry the dependency refresh canceled before shutdown.");
	}

	[TestMethod]
	[DataRow("remote")]
	[DataRow("cancel")]
	[DataRow("incomplete")]
	public async Task FailedRefInsertKeepsRefAbsentAfterRestartAsync(string failure)
	{
		NamespaceId ns = new NamespaceId("ownership-test");
		KeyspaceId keyspace = KeyspaceId.FromNamespace(ns);
		BlobId blob = BlobId.FromBlob(new byte[] { 1 });
		byte[] payload = CbObject.Build(writer => writer.WriteBinaryAttachment("dependency", blob.AsIoHash())).GetView().ToArray();
		DataStoreRefRecord record = new DataStoreRefRecord(BlobId.FromBlob(payload), payload)
		{
			Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isFinalized: true),
		};
		DataStorePartitionKey key = new DataStorePartitionKey(new byte[20]);
		InMemoryDataStoreObjectStore objects = new InMemoryDataStoreObjectStore();
		string root = NewRoot();
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		_onRequestAsync = async (request, _) =>
		{
			Assert.AreEqual(HttpMethod.Post, request.Method);
			StringAssert.EndsWith(request.RequestUri!.AbsolutePath, "/refresh", StringComparison.Ordinal);
			await Task.Yield();
			if (failure == "cancel")
			{
				await cancellation.CancelAsync();
				return new HttpResponseMessage(HttpStatusCode.NoContent);
			}
			if (failure == "incomplete")
			{
				return new HttpResponseMessage(HttpStatusCode.ServiceUnavailable)
				{
					Content = new StringContent("{\"type\":\"incomplete_state\",\"status\":503}", System.Text.Encoding.UTF8, "application/problem+json"),
				};
			}
			return new HttpResponseMessage(HttpStatusCode.ServiceUnavailable);
		};
		IHost host = await StartHostAsync(objects, root, new[] { TableType.Blob });
		await host.Services.GetRequiredService<IBlobService>().PutObjectAsync(ns, new byte[] { 1 }, blob);
		DataStoreTable<DataStoreRefRecord> refs = host.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreRefRecord>();
		if (failure == "cancel")
		{
			await Assert.ThrowsAsync<OperationCanceledException>(() => refs.InsertAsync(keyspace, "bucket", key, record, true, cancellation.Token));
		}
		else if (failure == "incomplete")
		{
			await Assert.ThrowsExactlyAsync<PartitionStateIncompleteException>(() => refs.InsertAsync(keyspace, "bucket", key, record, true, cancellation.Token));
		}
		else
		{
			await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => refs.InsertAsync(keyspace, "bucket", key, record, true, cancellation.Token));
		}
		Assert.AreEqual(1, _requests.Count);
		Assert.IsNull(await refs.ReadWithoutRefreshAsync(keyspace, "bucket", key, default));
		await host.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Ref, "bucket").FlushAsync();
		await CleanupHostsAsync();

		_onRequestAsync = (_, _) => Task.FromResult(new HttpResponseMessage(HttpStatusCode.NoContent));
		IHost restarted = await StartHostAsync(objects, root, new[] { TableType.Blob });
		DataStoreTable<DataStoreRefRecord> restartedRefs = restarted.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreRefRecord>();
		Assert.IsNull(await restartedRefs.ReadWithoutRefreshAsync(keyspace, "bucket", key, default));
		Assert.AreEqual(1, _requests.Count);
		await restarted.Services.GetRequiredService<IBlobService>().PutObjectAsync(ns, new byte[] { 1 }, blob);
		await restartedRefs.InsertAsync(keyspace, "bucket", key, record, true, default);
		Assert.AreEqual(2, _requests.Count, "Retry must complete the previously unfinished remote dependency work.");
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(record), (await restartedRefs.ReadWithoutRefreshAsync(keyspace, "bucket", key, default))!.Value.GetFirstRow());
	}

	private string NewRoot()
	{
		string root = Path.Combine(Path.GetTempPath(), "jupiter-ownership-" + Guid.NewGuid().ToString("N"));
		_roots.Add(root);
		return root;
	}

	private async Task<IHost> StartHostAsync(InMemoryDataStoreObjectStore objects, string root, TableType[] remote, bool background = false)
	{
		Dictionary<string, string?> settings = new Dictionary<string, string?>
		{
			["UnrealCloudDDC:ReferencesDbImplementation"] = "DataStore",
			["UnrealCloudDDC:ContentIdStoreImplementation"] = "DataStore",
			["UnrealCloudDDC:BlobIndexImplementation"] = "Memory",
			["UnrealCloudDDC:ReplicationLogWriterImplementation"] = "Memory",
			["UnrealCloudDDC:StorageImplementations:0"] = "Memory",
			["UnrealCloudDDC:EventImplementation"] = "Local",
			["UnrealCloudDDC:DataStoreImplementation"] = "Filesystem",
			["DataStore:Enabled"] = "true", ["DataStore:RootDir"] = root,
			["DataStore:RemoteEndpoint"] = "http://datastore/", ["DataStore:RefMergeWritesEnabled"] = "true",
			["DataStore:BackgroundReadRefreshEnabled"] = background.ToString(),
			["DataStore:BlockPartitions:Enabled"] = "true",
			["DataStore:BlockPartitions:PayloadPaging:Enabled"] = "true",
			["DataStore:BlockPartitions:PayloadPaging:RootDir"] = Path.Combine(root, "payloads"),
			["DataStore:SpeculativeHydration:PreReady:Mode"] = "All",
			["DataStore:SpeculativeHydration:PostReady:Mode"] = "All",
			["DataStore:RebuildCron"] = "0 0 30 2 *",
			["PayloadBuffering:FilesystemTempPayloadRoot"] = Path.Combine(root, "temp"),
			["Redis:Enabled"] = "false", ["CacheRef:Enabled"] = "false",
			["S3:BucketName"] = "tests-ownership", ["S3:SiteBucketsPerStoragePool:default:test"] = "tests-ownership",
		};
		for (int index = 0; index < remote.Length; index++)
		{
			settings[$"DataStore:RemoteTables:{index}"] = remote[index].ToString();
		}
		IConfiguration configuration = new ConfigurationBuilder().AddJsonFile("appsettings.Testing.json").AddInMemoryCollection(settings).Build();
		Serilog.Core.Logger logger = new LoggerConfiguration().ReadFrom.Configuration(configuration).CreateLogger();
		IHost host = TrackHost(new HostBuilder().ConfigureWebHost(web => web.UseTestServer()
			.UseConfiguration(configuration).UseEnvironment("Testing")
			.ConfigureServices(services => services.AddSerilog(logger, dispose: true))
			.UseStartup<JupiterStartup>().ConfigureTestServices(services =>
			{
				services.AddSingleton<IDataStoreObjectStore>(objects);
				services.AddSingleton(_tableLogLogger.Object);
				services.AddHttpClient("DataStore").ConfigurePrimaryHttpMessageHandler(() => new Handler((request, token) =>
				{
					_requests.Enqueue(request.Method + " " + request.RequestUri!.AbsolutePath);
					return _onRequestAsync?.Invoke(request, token) ?? Task.FromResult(_onRequest?.Invoke(request) ?? throw new AssertFailedException("Unexpected remote table request."));
				}));
				services.AddSingleton<ILeaderElection>(new LeaderElectionStub(true));
				services.AddSingleton(Mock.Of<INamespacePolicyResolver>(r => r.GetPoliciesForNs(It.IsAny<NamespaceId>()) == new NamespacePolicy { StoragePool = "separate-pool" }));
			})).Build());
		await host.StartAsync();
		return host;
	}

	private sealed class Handler : HttpMessageHandler
	{
		private readonly Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>> _send;
		public Handler(Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>> send) => _send = send;
		protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) => _send(request, cancellationToken);
	}
}
