// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Net.Http.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.AspNet;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.FunctionalTests.Replication;
using Jupiter.Implementation;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using Serilog;

namespace Jupiter.FunctionalTests.Objects;

[TestClass]
[DoNotParallelize]
public class RemoteDataStoreWorkerTests : FunctionalTestBase
{
	private static readonly NamespaceId s_namespace = new NamespaceId("remote-worker");
	private static readonly KeyspaceId s_pool = new KeyspaceId("worker-pool");
	private static readonly DataStorePartitionKey s_key = new DataStorePartitionKey(new byte[20]);
	private readonly InMemoryDataStoreObjectStore _objects = new InMemoryDataStoreObjectStore();
	private readonly List<string> _roots = new List<string>();
	private readonly ConcurrentQueue<byte[]> _requests = new ConcurrentQueue<byte[]>();
	private readonly ExecutionLogger _executionLogger = new ExecutionLogger();
	private readonly Mock<ILeaderElection> _leader = new Mock<ILeaderElection>();
	private Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>>? _remote;
	private DataStoreSegmentReplicationLogEvent? _segment;
	private byte[] _segmentBytes = Array.Empty<byte>();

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
	public async Task StartupAndLivenessSurviveRemoteOutageAsync()
	{
		bool available = false;
		_remote = (_, _) => Task.FromResult(new HttpResponseMessage(available ? HttpStatusCode.NoContent : HttpStatusCode.ServiceUnavailable));
		IHost host = await StartWorkerAsync();
		Assert.HasCount(0, _requests);
		string ownership = _executionLogger.Messages.Single();
		StringAssert.Contains(ownership, "local [ImportReceipt]", StringComparison.Ordinal);
		StringAssert.Contains(ownership, "remote [Blob, Ref, Cid]", StringComparison.Ordinal);
		StringAssert.Contains(ownership, "http://destination/", StringComparison.Ordinal);
		IDataStoreTable<DataStoreCidRecord> table = host.Services.GetRequiredService<IDataStoreTableService>().GetTableByType<DataStoreCidRecord>();
		DataStoreCidRecord record = new DataStoreCidRecord(BlobId.FromBlob(new byte[] { 1 }));
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => table.InsertAsync(s_pool, "ab", s_key, record, true, default));
		Assert.HasCount(1, _requests, "An ambiguous write must not be retried automatically.");
		using HttpClient health = host.GetTestClient();
		using HttpResponseMessage liveness = await health.GetAsync(new Uri("/health/liveness", UriKind.Relative));
		using HttpResponseMessage readiness = await health.GetAsync(new Uri("/health/readiness", UriKind.Relative));
		Assert.AreEqual(HttpStatusCode.OK, liveness.StatusCode);
		Assert.AreEqual(HttpStatusCode.OK, readiness.StatusCode);
		Assert.HasCount(1, _requests, "Health probes must not depend on the remote table endpoint.");
		available = true;
		await table.InsertAsync(s_pool, "ab", s_key, record, true, default);
		Assert.HasCount(2, _requests);
		AssertReceiptOnlyWorker(host);
	}

	[TestMethod]
	public async Task FailedRemoteImportRetriesOnLaterPollAsync()
	{
		PrepareSegment();
		bool available = false;
		_remote = async (request, token) =>
		{
			Assert.AreEqual(HttpMethod.Post, request.Method);
			Assert.AreEqual($"/api/v2/datastore/cid/{s_pool}/ab/merge", request.RequestUri!.AbsolutePath);
			DataStoreMergeRequest merge = CbSerializer.Deserialize<DataStoreMergeRequest>(await request.Content!.ReadAsByteArrayAsync(token));
			Assert.HasCount(1, merge.Records);
			Assert.AreEqual(Convert.ToHexStringLower(s_key.ToByteArray()), merge.Records[0].Key);
			DataStoreCidRecord.Deserialize(merge.Records[0].Payload.Span, out DataStoreCidRecord record);
			Assert.AreEqual(new DataStoreCidRecord(BlobId.FromBlob(new byte[] { 2 })), record);
			return available ? MergeResponse() : new HttpResponseMessage(HttpStatusCode.ServiceUnavailable);
		};
		IHost host = await StartWorkerAsync();
		ReplicationService service = EnableReplication(host);
		IReplicator replicator = service.State.Replicators.Single();
		await service.OnPollAsync(service.State, default);
		await WaitUntilAsync(() => replicator.Info.LastRun != DateTime.MinValue);
		Assert.HasCount(1, _requests);
		Assert.IsFalse(await HasReceiptAsync(host));
		available = true;
		await WaitUntilAsync(async () =>
		{
			if (await HasReceiptAsync(host))
			{
				return true;
			}
			await service.OnPollAsync(service.State, default);
			return false;
		});
		Assert.HasCount(2, _requests);
		byte[][] attempts = _requests.ToArray();
		CollectionAssert.AreEqual(attempts[0], attempts[1], "A later sweep must replay the identical native mutation.");
		AssertReceiptOnlyWorker(host);
	}

	[TestMethod]
	public async Task HostShutdownCancelsHostedRemoteImportWithoutReceiptAsync()
	{
		PrepareSegment();
		TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource cancelled = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		_remote = async (_, token) =>
		{
			entered.TrySetResult();
			try
			{
				await release.Task.WaitAsync(token);
				throw new AssertFailedException("The import should only finish through cancellation.");
			}
			catch (OperationCanceledException) when (token.IsCancellationRequested)
			{
				cancelled.TrySetResult();
				throw;
			}
		};
		IHost host = await StartWorkerAsync();
		ReplicationService service = EnableReplication(host);
		await service.OnPollAsync(service.State, default);
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.IsFalse(await HasReceiptAsync(host));
			await host.StopAsync().WaitAsync(TimeSpan.FromSeconds(10));
			Assert.IsTrue(cancelled.Task.IsCompletedSuccessfully);
		}
		finally
		{
			release.TrySetCanceled();
		}

		Assert.HasCount(1, _requests);
		IHost restarted = await StartWorkerAsync();
		Assert.IsFalse(await HasReceiptAsync(restarted));
		AssertReceiptOnlyWorker(restarted);
	}

	private void PrepareSegment()
	{
		_segmentBytes = DataStoreSegmentTestData.CreateRecordSegmentBytes(s_key, DataStoreCidRecord.Serialize(new DataStoreCidRecord(BlobId.FromBlob(new byte[] { 2 }))));
		_segment = new DataStoreSegmentReplicationLogEvent(s_pool, TableType.Cid, "ab", DataStoreSegmentId.NewId(), _segmentBytes.Length);
	}

	private ReplicationService EnableReplication(IHost host)
	{
		host.Services.GetRequiredService<IOptionsMonitor<ReplicationSettings>>().CurrentValue.Enabled = true;
		_leader.Setup(value => value.IsThisInstanceLeader()).Returns(true);
		return host.Services.GetRequiredService<ReplicationService>();
	}

	private async Task<bool> HasReceiptAsync(IHost host)
	{
		DataStorePartitionKey receipt = DataStoreImportReceipt.CreateKey("http://source/", "Cid", s_pool.ToString(), "ab", _segment!.SegmentId.ToString());
		return await host.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreImportReceipt>()
			.ReadWithoutRefreshAsync(s_pool, receipt.ToString()[..2], receipt, default) != null;
	}

	private static void AssertReceiptOnlyWorker(IHost host)
	{
		IDataStoreTableService tables = host.Services.GetRequiredService<IDataStoreTableService>();
		CollectionAssert.AreEquivalent(new[] { TableType.ImportReceipt }, tables.GetLocalTableTypes().ToArray());
		Assert.IsTrue(host.Services.GetRequiredService<IDataStoreTableLogService>().GetAllLogs().All(log => log.Type == TableType.ImportReceipt));
		string root = host.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue.RootDir;
		foreach (TableType type in new[] { TableType.Ref, TableType.Blob, TableType.Cid })
		{
			Assert.IsFalse(Directory.Exists(Path.Combine(root, type.ToString())));
		}
	}

	private async Task<IHost> StartWorkerAsync()
	{
		string root = Path.Combine(Path.GetTempPath(), "remote-worker-" + Guid.NewGuid().ToString("N"));
		_roots.Add(root);
		Dictionary<string, string?> settings = new Dictionary<string, string?>
		{
			["UnrealCloudDDC:ReferencesDbImplementation"] = "DataStore", ["UnrealCloudDDC:ContentIdStoreImplementation"] = "DataStore",
			["UnrealCloudDDC:BlobIndexImplementation"] = "DataStore", ["UnrealCloudDDC:ReplicationLogWriterImplementation"] = "Memory",
			["UnrealCloudDDC:StorageImplementations:0"] = "Memory", ["UnrealCloudDDC:EventImplementation"] = "Local",
			["UnrealCloudDDC:DataStoreImplementation"] = "Filesystem", ["DataStore:Enabled"] = "true", ["DataStore:RootDir"] = root,
			["DataStore:RemoteTables:0"] = "Ref", ["DataStore:RemoteTables:1"] = "Blob", ["DataStore:RemoteTables:2"] = "Cid",
			["DataStore:RemoteEndpoint"] = "http://destination/", ["DataStore:RefMergeWritesEnabled"] = "true",
			["DataStore:RebuildCron"] = "0 0 30 2 *", ["PayloadBuffering:FilesystemTempPayloadRoot"] = Path.Combine(root, "temp"),
			["Redis:Enabled"] = "false", ["CacheRef:Enabled"] = "false", ["S3:BucketName"] = "remote-worker",
			["S3:SiteBucketsPerStoragePool:worker-pool:test"] = "remote-worker",
			// Keep the timer disabled and drive explicit scheduler polls, including its real stop hook.
			["Replication:Enabled"] = "false",
		};
		if (_segment != null)
		{
			settings["Replication:Replicators:0:Version"] = "DataStore";
			settings["Replication:Replicators:0:ReplicatorName"] = "remote-worker";
			settings["Replication:Replicators:0:NamespaceToReplicate"] = s_namespace.ToString();
			settings["Replication:Replicators:0:ConnectionString"] = "http://source/";
			settings["Replication:Replicators:0:DataStoreTableTypes:0"] = "Cid";
			settings["Replication:Replicators:0:MaxParallelReplications"] = "1";
		}
		IConfiguration configuration = new ConfigurationBuilder().AddJsonFile("appsettings.Testing.json").AddInMemoryCollection(settings).Build();
		IHost host = TrackHost(new HostBuilder().ConfigureWebHost(web => web.UseTestServer().UseConfiguration(configuration).UseEnvironment("Testing")
			.UseStartup<JupiterStartup>().ConfigureTestServices(services =>
			{
				services.AddSerilog((_, logger) => logger.ReadFrom.Configuration(configuration));
				services.AddSingleton<ILogger<DataStoreTableService>>(_executionLogger);
				services.AddSingleton<IDataStoreObjectStore>(_objects);
				services.AddSingleton(_leader.Object);
				services.AddSingleton(Mock.Of<IServiceCredentials>());
				services.AddSingleton(Mock.Of<INamespacePolicyResolver>(resolver => resolver.GetPoliciesForNs(It.IsAny<NamespaceId>()) == new NamespacePolicy { StoragePool = "worker-pool" }));
				services.AddHttpClient(Options.DefaultName).ConfigurePrimaryHttpMessageHandler(() => new Handler(SourceAsync));
				services.AddHttpClient("DataStore").ConfigurePrimaryHttpMessageHandler(() => new Handler(async (request, token) =>
				{
					Assert.AreEqual("destination", request.RequestUri!.Host);
					_requests.Enqueue(await request.Content!.ReadAsByteArrayAsync(token));
					return await _remote!(request, token);
				}));
			})).Build());
		await host.StartAsync();
		return host;
	}

	private Task<HttpResponseMessage> SourceAsync(HttpRequestMessage request, CancellationToken token)
	{
		Assert.AreEqual("source", request.RequestUri!.Host);
		string path = request.RequestUri.AbsolutePath;
		HttpContent content;
		if (path == "/api/v1/replication-log/datastore/Cid/prefixes")
		{
			content = JsonContent.Create(new DataStoreReplicationPartitions(new List<DataStoreReplicationPartition> { new DataStoreReplicationPartition(s_pool, "ab") }));
		}
		else if (path == $"/api/v1/replication-log/datastore/Cid/{s_pool}/ab/segments")
		{
			content = JsonContent.Create(new DataStoreSegmentReplicationLogEvents(new List<DataStoreSegmentReplicationLogEvent> { _segment! }));
		}
		else
		{
			Assert.AreEqual($"/api/v1/replication-log/datastore/Cid/{s_pool}/ab/{_segment!.SegmentId}", path);
			content = new ByteArrayContent(_segmentBytes);
		}
		return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = content });
	}

	private static HttpResponseMessage MergeResponse()
	{
		ByteArrayContent content = new ByteArrayContent(CbSerializer.Serialize(new DataStoreMergeResponse { Changed = new[] { false } }).GetView().ToArray());
		content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
		return new HttpResponseMessage(HttpStatusCode.OK) { Content = content };
	}

	private static Task WaitUntilAsync(Func<bool> condition) => WaitUntilAsync(() => Task.FromResult(condition()));

	private static async Task WaitUntilAsync(Func<Task<bool>> condition)
	{
		using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
		while (!await condition().WaitAsync(timeout.Token))
		{
			await Task.Delay(10, timeout.Token);
		}
	}

	private sealed class Handler : HttpMessageHandler
	{
		private readonly Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>> _send;
		public Handler(Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>> send) => _send = send;
		protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) => _send(request, cancellationToken);
	}

	private sealed class ExecutionLogger : ILogger<DataStoreTableService>
	{
		public ConcurrentQueue<string> Messages { get; } = new ConcurrentQueue<string>();
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			=> Messages.Enqueue(formatter(state, exception));
	}
}
