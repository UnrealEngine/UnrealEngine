// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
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
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.FunctionalTests.Replication;

[TestClass]
[DoNotParallelize]
public class ReplicatorCheckpointTests : FunctionalTestBase
{
	private readonly string _root = Path.Combine(Path.GetTempPath(), "replicator-checkpoints-" + Guid.NewGuid().ToString("N"));
	private static readonly NamespaceId Namespace = new("test-checkpoints");
	private static readonly ReplicationStateKey Key = new(Namespace, "replicator", ReplicatorVersion.DataStore, "source");

	private async Task<IHost> CreateHostAsync(AgedObjectStore objects, Mock<IReplicationLog> legacy, bool datastore = true, bool scylla = true, ReplicatorVersion? startupReplicator = null, bool? blobCheckpoints = null)
	{
		Dictionary<string, string?> settings = new()
		{
			["UnrealCloudDDC:ReferencesDbImplementation"] = "Memory",
			["UnrealCloudDDC:ContentIdStoreImplementation"] = "Memory",
			["UnrealCloudDDC:BlobIndexImplementation"] = "Memory",
			["UnrealCloudDDC:StorageImplementations:0"] = "Memory",
			["UnrealCloudDDC:ReplicationLogWriterImplementation"] = scylla ? "Scylla" : "Memory",
			["UnrealCloudDDC:DataStoreImplementation"] = "Filesystem",
			["UnrealCloudDDC:EventImplementation"] = "Local",
			["DataStore:Enabled"] = datastore.ToString(),
			["DataStore:RootDir"] = _root,
			["DataStore:DehydrationEnabled"] = "true",
			["Redis:Enabled"] = "false",
		};
		if (blobCheckpoints.HasValue)
		{
			settings["DataStore:BlobReplicationCheckpointsEnabled"] = blobCheckpoints.Value.ToString();
		}
		if (startupReplicator.HasValue)
		{
			settings["Replication:Replicators:0:Version"] = startupReplicator.Value.ToString();
			settings["Replication:Replicators:0:ReplicatorName"] = Key.Name;
			settings["Replication:Replicators:0:NamespaceToReplicate"] = Namespace.ToString();
			settings["Replication:Replicators:0:SourceSite"] = Key.Source;
			settings["Cluster:Peers:0:Name"] = Key.Source;
			settings["Cluster:Peers:0:Endpoints:0:Url"] = "http://localhost";
		}
		IConfigurationRoot configuration = new ConfigurationBuilder().AddJsonFile("appsettings.Testing.json", true).AddInMemoryCollection(settings).Build();
		IHost host = TrackHost(new HostBuilder().ConfigureWebHost(web => web.UseTestServer().UseConfiguration(configuration)
			.UseEnvironment("Testing").UseStartup<JupiterStartup>().ConfigureTestServices(services =>
			{
				services.AddSingleton<IDataStoreObjectStore>(objects);
				services.AddSingleton(legacy.Object);
				services.AddSingleton<ILeaderElection>(new LeaderElectionStub(true));
			})).Build());
		await host.StartAsync();
		return host;
	}

	[TestCleanup]
	public async Task CleanupAsync()
	{
		await CleanupHostsAsync();
		if (Directory.Exists(_root))
		{
			Directory.Delete(_root, true);
		}
	}

	[TestMethod]
	[DataRow(ReplicatorVersion.DataStore)]
	[DataRow(ReplicatorVersion.Blobs)]
	public async Task MigrationAndExplicitResetSurviveRestartAsync(ReplicatorVersion version)
	{
		AgedObjectStore objects = new();
		Mock<IReplicationLog> legacy = new();
		legacy.Setup(log => log.GetReplicatorStateAsync(Namespace, Key.Name)).ReturnsAsync(new ReplicatorState { LastBucket = "old" });
		IHost host = await CreateHostAsync(objects, legacy, blobCheckpoints: version == ReplicatorVersion.Blobs);
		ReplicatorStateStore store = host.Services.GetRequiredService<ReplicatorStateStore>();
		ReplicationStateKey key = Key with { Version = version };
		Assert.AreEqual("old", (await store.ReadAsync(key))!.LastBucket);
		Assert.AreEqual("old", (await store.ReadAsync(key))!.LastBucket);
		Assert.IsTrue(await store.WriteAsync(key, "next", new ReplicatorState { LastBucket = "old" }));
		Assert.IsFalse(await store.WriteAsync(key, "stale", new ReplicatorState { LastBucket = "old" }));
		Assert.AreEqual("next", (await store.ReadAsync(key))!.LastBucket);
		Assert.IsTrue(await store.WriteAsync(key, null));
		await CleanupHostsAsync();
		legacy.Verify(log => log.GetReplicatorStateAsync(Namespace, Key.Name), Times.Once);
		legacy.Verify(log => log.UpdateReplicatorStateAsync(It.IsAny<NamespaceId>(), It.IsAny<string>(), It.IsAny<ReplicatorState>()), Times.Never);
		legacy.Invocations.Clear();
		Directory.Delete(_root, true);
		host = await CreateHostAsync(objects, legacy, blobCheckpoints: version == ReplicatorVersion.Blobs);
		store = host.Services.GetRequiredService<ReplicatorStateStore>();
		ReplicatorState? reset = await store.ReadAsync(key);
		Assert.IsNotNull(reset);
		Assert.IsNull(reset.LastBucket);
		legacy.Verify(log => log.GetReplicatorStateAsync(It.IsAny<NamespaceId>(), It.IsAny<string>()), Times.Never);
	}

	[TestMethod]
	[DataRow(ReplicatorVersion.Blobs)]
	[DataRow(ReplicatorVersion.DataStore)]
	public async Task StartupReconcilesRemoteCheckpointBeforeLegacyMigrationAsync(ReplicatorVersion version)
	{
		AgedObjectStore objects = new();
		Mock<IReplicationLog> legacy = new();
		legacy.Setup(log => log.GetReplicatorStateAsync(Namespace, Key.Name)).ReturnsAsync(new ReplicatorState { LastBucket = "obsolete" });
		IHost host = await CreateHostAsync(objects, legacy, blobCheckpoints: version == ReplicatorVersion.Blobs);
		ReplicationStateKey key = Key with { Version = version };
		string checkpoint = DateTime.UtcNow.AddDays(-10).ToReplicationBucket().ToReplicationBucketIdentifier();
		await host.Services.GetRequiredService<ReplicatorStateStore>().WriteAsync(key, checkpoint);
		await host.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(KeyspaceId.FromNamespace(Namespace), TableType.ImportReceipt, key.Prefix).FlushAsync();
		await CleanupHostsAsync();
		Directory.Delete(_root, true);

		host = await CreateHostAsync(objects, legacy, startupReplicator: version, blobCheckpoints: version == ReplicatorVersion.Blobs);
		Assert.AreEqual(Key.Name, host.Services.GetRequiredService<ReplicationService>().GetReplicators(Namespace).Single().Info.ReplicatorName);
		Assert.AreEqual(checkpoint, (await host.Services.GetRequiredService<ReplicatorStateStore>().ReadAsync(key))!.LastBucket);
		legacy.Verify(log => log.GetReplicatorStateAsync(It.IsAny<NamespaceId>(), It.IsAny<string>()), Times.Never);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	public async Task BlobExpiredBucketAfterProgressPreservesAdministrativeRewindAsync(int rewindMode)
	{
		IHost host = await CreateHostAsync(new(), new(), scylla: false, blobCheckpoints: true);
		ReplicatorStateStore store = host.Services.GetRequiredService<ReplicatorStateStore>();
		ReplicationStateKey key = Key with { Version = ReplicatorVersion.Blobs };
		string initial = DateTime.UtcNow.AddDays(-10).ToReplicationBucket().ToReplicationBucketIdentifier();
		string completed = initial.FromReplicationBucketIdentifier().AddMinutes(5).ToReplicationBucketIdentifier();
		string rewound = initial.FromReplicationBucketIdentifier().AddDays(-1).ToReplicationBucketIdentifier();
		await store.WriteAsync(key, initial);
		int requests = 0;
		BlobsReplicator? activeReplicator = null;
		using CallbackHandler handler = new(async token =>
		{
			if (++requests == 1)
			{
				return new HttpResponseMessage(HttpStatusCode.OK) { Content = new StringContent("{\"events\":[]}") };
			}
			Assert.AreEqual(completed, (await store.ReadAsync(key, token))!.LastBucket);
			if (rewindMode == 1)
			{
				await store.WriteAsync(key, rewound, token: token);
			}
			else if (rewindMode == 2)
			{
				activeReplicator!.SetRefState(rewound);
			}
			return new HttpResponseMessage(HttpStatusCode.BadRequest) { Content = new StringContent("{\"type\":\"" + ProblemTypes.NoDataFound + "\"}") };
		});
		using BlobsReplicator replicator = CreateBlobReplicator(host, handler);
		activeReplicator = replicator;
		DateTime before = DateTime.UtcNow.AddDays(-7).ToReplicationBucket();
		Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
		string? saved = (await store.ReadAsync(key))!.LastBucket;
		if (rewindMode != 0)
		{
			Assert.AreEqual(rewound, saved);
		}
		else
		{
			Assert.IsNotNull(saved);
			Assert.IsTrue(saved.FromReplicationBucketIdentifier() >= before);
			Assert.IsTrue(saved.FromReplicationBucketIdentifier() <= DateTime.UtcNow.AddDays(-7).ToReplicationBucket());
		}
		Assert.AreEqual(saved, replicator.Info.State.LastBucket);
		Assert.AreEqual(2, requests);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MissingLegacyStateIsInitializedOnceAsync(bool datastore)
	{
		Mock<IReplicationLog> legacy = new();
		IHost host = await CreateHostAsync(new(), legacy, datastore: datastore);
		ReplicatorStateStore store = host.Services.GetRequiredService<ReplicatorStateStore>();
		Assert.IsNull((await store.ReadAsync(Key))!.LastBucket);
		legacy.Setup(log => log.GetReplicatorStateAsync(Namespace, Key.Name)).ReturnsAsync(new ReplicatorState { LastBucket = "obsolete" });
		Assert.IsNull((await store.ReadAsync(Key))!.LastBucket);
		legacy.Verify(log => log.GetReplicatorStateAsync(Namespace, Key.Name), Times.Once);
	}

	[TestMethod]
	[DataRow(false, null)]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, null)]
	[DataRow(true, false)]
	public async Task BlobStateUsesLegacyBackendWithoutEnabledOptInAsync(bool datastore, bool? blobCheckpoints)
	{
		Mock<IReplicationLog> legacy = new();
		legacy.Setup(log => log.GetReplicatorStateAsync(Namespace, Key.Name)).ReturnsAsync(new ReplicatorState { LastBucket = "old" });
		IHost host = await CreateHostAsync(new(), legacy, datastore: datastore, blobCheckpoints: blobCheckpoints);
		ReplicatorStateStore store = host.Services.GetRequiredService<ReplicatorStateStore>();
		ReplicationStateKey key = Key with { Version = ReplicatorVersion.Blobs };
		Assert.AreEqual("old", (await store.ReadAsync(key))!.LastBucket);
		Assert.IsTrue(await store.WriteAsync(key, "next", new ReplicatorState { LastBucket = "old" }));
		legacy.Verify(log => log.UpdateReplicatorStateAsync(Namespace, Key.Name, It.Is<ReplicatorState>(state => state.LastBucket == "next")), Times.Once);
	}

	[TestMethod]
	public async Task CheckpointRetentionKeepsLatestCursorAndExpiresOrdinaryReceiptsAsync()
	{
		AgedObjectStore objects = new();
		Mock<IReplicationLog> legacy = new();
		IHost host = await CreateHostAsync(objects, legacy, scylla: false);
		ReplicatorStateStore store = host.Services.GetRequiredService<ReplicatorStateStore>();
		KeyspaceId keyspace = KeyspaceId.FromNamespace(Namespace);
		IDataStoreTableLogService logs = host.Services.GetRequiredService<IDataStoreTableLogService>();
		IDataStoreTableLog checkpointLog = logs.GetLogFor(keyspace, TableType.ImportReceipt, Key.Prefix);
		await store.WriteAsync(Key, "old");
		await checkpointLog.FlushAsync();
		await store.WriteAsync(Key, "latest");
		await checkpointLog.FlushAsync();
		DataStoreTable<DataStoreImportReceipt> receipts = host.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreImportReceipt>();
		await receipts.InsertAsync(keyspace, "ab", Key.Key, new(), true, default);
		IDataStoreTableLog completionLog = logs.GetLogFor(keyspace, TableType.ImportReceipt, "ab");
		await completionLog.FlushAsync();
		foreach (string file in Directory.GetFiles(_root, "*.bulk", SearchOption.AllDirectories))
		{
			File.SetLastWriteTimeUtc(file, DateTime.UtcNow.AddDays(-90));
		}
		objects.Aged = true;
		Assert.AreEqual(1, await checkpointLog.RunGarbageCollectionAsync(default));
		Assert.AreEqual(1, await completionLog.RunGarbageCollectionAsync(default));
		string remote = $"Objects/ImportReceipt/{keyspace}/{Key.Prefix}/";
		Assert.AreEqual(1, (await objects.EnumerateFilesAsync(keyspace, remote, default).ToListAsync()).Count);
		Assert.AreEqual(0, (await objects.EnumerateFilesAsync(keyspace, $"Objects/ImportReceipt/{keyspace}/ab/", default).ToListAsync()).Count);
		// An old surviving checkpoint must also be eligible for reconciliation back to the object store.
		await objects.DeleteFilesAsync(keyspace, remote, default);
		await checkpointLog.ReconcileLogEntriesAsync();
		Assert.AreEqual(1, (await objects.EnumerateFilesAsync(keyspace, remote, default).ToListAsync()).Count);
		await CleanupHostsAsync();
		Directory.Delete(_root, true);
		host = await CreateHostAsync(objects, legacy, scylla: false);
		Assert.AreEqual("latest", (await host.Services.GetRequiredService<ReplicatorStateStore>().ReadAsync(Key))!.LastBucket);
		legacy.Verify(log => log.GetReplicatorStateAsync(It.IsAny<NamespaceId>(), It.IsAny<string>()), Times.Never);
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task BlobFailureOrAdminRewindCannotAdvanceCheckpointAsync(bool rewind, bool expired)
	{
		Mock<IReplicationLog> legacy = new();
		IHost host = await CreateHostAsync(new(), legacy, scylla: false, blobCheckpoints: true);
		ReplicatorStateStore store = host.Services.GetRequiredService<ReplicatorStateStore>();
		ReplicationStateKey key = Key with { Version = ReplicatorVersion.Blobs };
		string initial = DateTime.UtcNow.AddMinutes(-30).ToReplicationBucket().ToReplicationBucketIdentifier();
		string rewound = DateTime.UtcNow.AddMinutes(-60).ToReplicationBucket().ToReplicationBucketIdentifier();
		await store.WriteAsync(key, initial);
		using CallbackHandler handler = new(async token =>
		{
			if (rewind)
			{
				await store.WriteAsync(key, rewound, token: token);
				return expired
					? new HttpResponseMessage(HttpStatusCode.BadRequest) { Content = new StringContent("{\"type\":\"" + ProblemTypes.NoDataFound + "\"}") }
					: new HttpResponseMessage(HttpStatusCode.OK) { Content = new StringContent("{\"events\":[]}") };
			}
			return new HttpResponseMessage(HttpStatusCode.InternalServerError) { Content = new StringContent("failed") };
		});
		using BlobsReplicator replicator = CreateBlobReplicator(host, handler);
		if (rewind)
		{
			Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
			Assert.AreEqual(rewound, replicator.Info.State.LastBucket);
		}
		else
		{
			await Assert.ThrowsExactlyAsync<HttpRequestException>(() => replicator.TriggerNewReplicationsAsync());
		}
		Assert.AreEqual(rewind ? rewound : initial, (await store.ReadAsync(key))!.LastBucket);
		Assert.AreSame(replicator.State, replicator.Info.State);
		await replicator.DeleteStateAsync();
		Assert.IsNull(replicator.Info.State.LastBucket);
		Assert.IsNull((await store.ReadAsync(key))!.LastBucket);
		legacy.Verify(log => log.GetReplicatorStateAsync(It.IsAny<NamespaceId>(), It.IsAny<string>()), Times.Never);
		legacy.Verify(log => log.UpdateReplicatorStateAsync(It.IsAny<NamespaceId>(), It.IsAny<string>(), It.IsAny<ReplicatorState>()), Times.Never);
	}

	[TestMethod]
	public async Task CancelledBlobBucketDoesNotAdvanceCheckpointAsync()
	{
		IHost host = await CreateHostAsync(new(), new(), scylla: false, blobCheckpoints: true);
		ReplicatorStateStore store = host.Services.GetRequiredService<ReplicatorStateStore>();
		ReplicationStateKey key = Key with { Version = ReplicatorVersion.Blobs };
		string initial = DateTime.UtcNow.AddMinutes(-30).ToReplicationBucket().ToReplicationBucketIdentifier();
		await store.WriteAsync(key, initial);
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		using CallbackHandler handler = new(async token =>
		{
			entered.SetResult();
			await Task.Delay(Timeout.InfiniteTimeSpan, token);
			return new HttpResponseMessage(HttpStatusCode.OK);
		});
		using BlobsReplicator replicator = CreateBlobReplicator(host, handler);
		Task<bool> run = replicator.TriggerNewReplicationsAsync();
		await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
		await replicator.StopReplicatingAsync().WaitAsync(TimeSpan.FromSeconds(10));
		await Assert.ThrowsAsync<OperationCanceledException>(() => run);
		Assert.AreEqual(initial, (await store.ReadAsync(key))!.LastBucket);
		Assert.AreEqual(initial, replicator.Info.State.LastBucket);
	}

	[TestMethod]
	public async Task BlobRecentBucketsAreRevisitedAfterRestartAsync()
	{
		AgedObjectStore objects = new();
		Mock<IReplicationLog> legacy = new();
		IHost host = await CreateHostAsync(objects, legacy, scylla: false, blobCheckpoints: true);
		ReplicationStateKey key = Key with { Version = ReplicatorVersion.Blobs };
		string initial = DateTime.UtcNow.AddMinutes(-30).ToReplicationBucket().ToReplicationBucketIdentifier();
		await host.Services.GetRequiredService<ReplicatorStateStore>().WriteAsync(key, initial);
		using CallbackHandler handler = new(_ => Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = new StringContent("{\"events\":[]}") }));
		string? completed;
		using (BlobsReplicator replicator = CreateBlobReplicator(host, handler))
		{
			Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
			completed = replicator.State.LastBucket;
			Assert.IsNotNull(completed);
			Assert.IsTrue(completed.FromReplicationBucketIdentifier() <= DateTime.UtcNow.AddMinutes(-10));
			Assert.IsTrue(completed.FromReplicationBucketIdentifier() > initial.FromReplicationBucketIdentifier());
			Assert.AreEqual(completed, replicator.Info.State.LastBucket);
		}
		await CleanupHostsAsync();
		host = await CreateHostAsync(objects, legacy, scylla: false, blobCheckpoints: true);
		using BlobsReplicator restarted = CreateBlobReplicator(host, handler);
		int before = handler.Requests;
		await restarted.TriggerNewReplicationsAsync();
		string firstBucket = completed.FromReplicationBucketIdentifier().AddMinutes(5).ToReplicationBucketIdentifier();
		Assert.AreEqual($"/api/v1/replication-log/blobs/{Namespace}/{firstBucket}", handler.RequestUris[before].AbsolutePath);
		Assert.IsTrue(handler.Requests > before, "Recent buckets remain eligible after loading a durable checkpoint.");
	}

	private static BlobsReplicator CreateBlobReplicator(IHost host, HttpMessageHandler handler)
		=> ActivatorUtilities.CreateInstance<BlobsReplicator>(host.Services, new ReplicatorSettings
		{
			Version = ReplicatorVersion.Blobs, SourceSite = Key.Source,
			ReplicatorName = Key.Name, NamespaceToReplicate = Namespace.ToString(),
		}, new ClusterSettings { Peers = { new PeerSettings { Name = Key.Source, Endpoints = { new PeerEndpoints { Url = new Uri("http://localhost") } } } } },
			new ClientFactory(handler));

	private sealed class ClientFactory : IHttpClientFactory
	{
		private readonly HttpMessageHandler _handler;
		public ClientFactory(HttpMessageHandler handler) => _handler = handler;
		public HttpClient CreateClient(string name) => new(_handler, false);
	}

	private sealed class CallbackHandler : HttpMessageHandler
	{
		private readonly Func<CancellationToken, Task<HttpResponseMessage>> _callback;
		public int Requests { get; private set; }
		public List<Uri> RequestUris { get; } = new();
		public CallbackHandler(Func<CancellationToken, Task<HttpResponseMessage>> callback) => _callback = callback;
		protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
		{
			Requests++;
			RequestUris.Add(request.RequestUri!);
			return _callback(cancellationToken);
		}
	}

	private sealed class AgedObjectStore : IDataStoreObjectStore
	{
		private readonly InMemoryDataStoreObjectStore _inner = new();
		public bool Aged { get; set; }
		public Task PutFileAsync(KeyspaceId keyspace, FileInfo localPath, string remotePath, CancellationToken cancellationToken) => _inner.PutFileAsync(keyspace, localPath, remotePath, cancellationToken);
		public Task<bool> GetFileAsync(KeyspaceId keyspace, string remotePath, FileInfo localFile, CancellationToken token) => _inner.GetFileAsync(keyspace, remotePath, localFile, token);
		public IAsyncEnumerable<(KeyspaceId keyspace, string prefix)> EnumeratePrefixesAsync(TableType typeName, CancellationToken cancellationToken) => _inner.EnumeratePrefixesAsync(typeName, cancellationToken);
		public Task DeleteFilesAsync(KeyspaceId keyspace, string remotePath, CancellationToken cancellationToken) => _inner.DeleteFilesAsync(keyspace, remotePath, cancellationToken);
		public async IAsyncEnumerable<DataStoreFile> EnumerateFilesAsync(KeyspaceId keyspace, string remotePath, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			await foreach (DataStoreFile file in _inner.EnumerateFilesAsync(keyspace, remotePath, cancellationToken))
			{
				yield return Aged ? file with { LastModifiedUtc = DateTime.UtcNow.AddDays(-90) } : file;
			}
		}
	}
}
