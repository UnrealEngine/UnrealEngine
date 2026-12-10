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

namespace Jupiter.FunctionalTests.Replication;

[TestClass]
[DoNotParallelize]
public partial class DataStoreReplicationIsolationTests : FunctionalTestBase
{
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(15);
	private static readonly DataStorePartitionKey s_key = DataStoreRefRecord.GetPartitionKey(RefId.FromName("isolation"));
	private readonly string _root = Path.Combine(Path.GetTempPath(), "replication-isolation-" + Guid.NewGuid().ToString("N"));
	private readonly InMemoryDataStoreObjectStore _objects = new();
	private IHost? _host;

	private async Task StartAsync(bool sharedPool = false, Mock<IReplicationLog>? legacy = null)
	{
		_host = TrackHost(CreateHost(sharedPool, legacy));
		await _host.StartAsync();
	}

	private IHost CreateHost(bool sharedPool = false, Mock<IReplicationLog>? legacy = null, Dictionary<string, string?>? extraSettings = null)
	{
		Dictionary<string, string?> settings = new()
		{
			["UnrealCloudDDC:DataStoreImplementation"] = "Filesystem",
			["UnrealCloudDDC:EventImplementation"] = "Local",
			["UnrealCloudDDC:ReplicationLogWriterImplementation"] = legacy == null ? "Memory" : "Scylla",
			["DataStore:Enabled"] = "false", ["DataStore:RootDir"] = _root,
			["DataStore:RefMergeWritesEnabled"] = "true", ["Redis:Enabled"] = "false",
			["Namespaces:Policies:first:StoragePool"] = "first-pool",
			["Namespaces:Policies:second:StoragePool"] = sharedPool ? "first-pool" : "second-pool",
			["Namespaces:Policies:regional:StoragePool"] = "first-pool",
		};
		if (extraSettings != null)
		{
			foreach ((string key, string? value) in extraSettings)
			{
				settings[key] = value;
			}
		}
		IConfigurationRoot configuration = new ConfigurationBuilder().AddJsonFile("appsettings.Testing.json", true).AddInMemoryCollection(settings).Build();
		return new HostBuilder().ConfigureWebHost(web => web.UseTestServer().UseConfiguration(configuration)
			.UseEnvironment("Testing").UseStartup<JupiterStartup>().ConfigureTestServices(services =>
			{
				services.AddSingleton<IDataStoreObjectStore>(_objects);
				if (legacy != null)
				{
					services.AddSingleton(legacy.Object);
				}
				services.AddSingleton<ILeaderElection>(new LeaderElectionStub(true));
			})).Build();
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

	private DataStoreReplicator Create(SourceHandler source, DataStoreReplicationMode mode = DataStoreReplicationMode.Merge, int budget = 4, string[]? tables = null, List<string>? namespaces = null, string singular = "", ReplicatorStateStore? stateStore = null, int? ceiling = null)
		=> ActivatorUtilities.CreateInstance<DataStoreReplicator>(_host!.Services, new ReplicatorSettings
		{
			Version = ReplicatorVersion.DataStore, ReplicatorName = "isolation", ConnectionString = "http://source/",
			NamespaceToReplicate = singular, NamespacesToReplicate = namespaces ?? (singular.Length == 0 ? new() { "second", "first" } : null),
			DataStoreTableTypes = tables ?? new[] { "Ref", "Cid" }, DataStoreReplicationMode = mode, MaxParallelReplications = budget, DataStoreMaxParallelReplicationsPerJob = ceiling,
		}, new ClusterSettings(), new ClientFactory(source), stateStore ?? _host!.Services.GetRequiredService<ReplicatorStateStore>());

	private ReplicationService Service(DataStoreReplicator replicator, ReplicationSettings? settings = null, ILeaderElection? leader = null)
	{
		ReplicationService service = new(
			Mock.Of<IOptionsMonitor<ReplicationSettings>>(options => options.CurrentValue == (settings ?? new ReplicationSettings { Enabled = true })),
			Mock.Of<IOptionsMonitor<ClusterSettings>>(options => options.CurrentValue == new ClusterSettings()), _host!.Services,
			leader ?? Mock.Of<ILeaderElection>(election => election.IsThisInstanceLeader()), NullLogger<ReplicationService>.Instance);
		service.State.Replicators.Add(replicator);
		return service;
	}

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge, false, false)]
	[DataRow(DataStoreReplicationMode.Seed, false, false)]
	[DataRow(DataStoreReplicationMode.Merge, true, false)]
	[DataRow(DataStoreReplicationMode.Seed, true, false)]
	[DataRow(DataStoreReplicationMode.Merge, false, true)]
	[DataRow(DataStoreReplicationMode.Seed, false, true)]
	[DataRow(DataStoreReplicationMode.Merge, true, true)]
	[DataRow(DataStoreReplicationMode.Seed, true, true)]
	public async Task SelectorsFilterNamespacesBeforeSelectingWholeCidPoolsAsync(DataStoreReplicationMode mode, bool cidOnly, bool shared)
	{
		await StartAsync();
		using SourceHandler source = new();
		string[] included = { "fortnite.sddc", "ue.ddc" };
		string[] excluded = { "fortnite.user-builds", "fortnite.temp-builds", "ue.user-builds", "ue.temp-builds" };
		NamespaceSettings policies = _host!.Services.GetRequiredService<IOptionsMonitor<NamespaceSettings>>().CurrentValue;
		policies.Policies.Clear();
		foreach (string ns in included.Concat(excluded))
		{
			string pool = included.Contains(ns) || shared ? "selected-pool" : "excluded-pool";
			policies.Policies.Add(ns, new() { StoragePool = pool });
			source.NamespacePools.Add(ns, pool);
		}
		// Only excluded source Ref records reference this mapping; selected Ref records are empty objects.
		foreach (string ns in excluded)
		{
			source.RefPayloads.Add(ns, CbObject.Build(writer => writer.WriteBinaryAttachment("attachment", BlobId.FromBlob(new byte[] { 1 }).AsIoHash())));
		}
		using DataStoreReplicator owner = Create(source, mode, tables: cidOnly ? new[] { "Cid" } : new[] { "Ref", "Cid" },
			namespaces: new() { "*", "!*.user-builds", "!*.temp-builds" });
		await using ReplicationService service = Service(owner);
		Assert.HasCount(cidOnly ? 1 : 3, owner.Jobs.ToArray());
		Assert.IsTrue(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
		Assert.AreEqual(1, source.Inventories[("selected-pool", TableType.Cid)]);
		Assert.AreEqual(cidOnly ? 1 : 3, source.Downloads);
		Assert.IsFalse(source.Inventories.Keys.Any(key => key.Keyspace == "excluded-pool"));
		Assert.IsFalse(source.DownloadedKeyspaces.Contains("excluded-pool"));
		foreach (string ns in included)
		{
			Assert.AreEqual(1, source.Discoveries[(ns, TableType.Cid)]);
			Assert.AreEqual(!cidOnly, source.Discoveries.ContainsKey((ns, TableType.Ref)));
			await AssertStoredAsync(mode, TableType.Ref, ns, !cidOnly);
			Assert.IsNotNull(service.GetReplicators(new NamespaceId(ns)).Single().State.LastBucket);
		}
		foreach (string ns in excluded)
		{
			Assert.IsFalse(source.Discoveries.Keys.Any(key => key.Namespace == ns));
			Assert.IsFalse(source.Inventories.Keys.Any(key => key.Keyspace == ns));
			Assert.IsFalse(source.DownloadedKeyspaces.Contains(ns));
			Assert.HasCount(0, service.GetReplicators(new NamespaceId(ns)).ToArray());
			ReplicationStateKey stateKey = new(new NamespaceId(ns), "isolation", ReplicatorVersion.DataStore, "http://source/");
			Assert.IsNull(await _host.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreImportReceipt>()
				.ReadWithoutRefreshAsync(KeyspaceId.FromNamespace(stateKey.Namespace), stateKey.Prefix, stateKey.Key, default));
			await AssertStoredAsync(mode, TableType.Ref, ns, expected: false);
		}
		await AssertStoredAsync(mode, TableType.Cid, "selected-pool", expected: true);
		await AssertStoredAsync(mode, TableType.Cid, "excluded-pool", expected: false);
		int downloads = source.Downloads;
		Assert.IsFalse(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
		Assert.AreEqual(downloads, source.Downloads, "Selected pools retain Seed existence checks and Merge receipts.");
	}

	private async Task AssertStoredAsync(DataStoreReplicationMode mode, TableType type, string keyspace, bool expected)
	{
		if (mode == DataStoreReplicationMode.Seed)
		{
			List<DataStoreFile> files = new();
			await foreach (DataStoreFile file in _objects.EnumerateFilesAsync(new KeyspaceId(keyspace), $"Objects/{type}/{keyspace}/ab/", default))
			{
				files.Add(file);
			}
			Assert.HasCount(expected ? 1 : 0, files);
			if (expected)
			{
				Assert.AreEqual((long)SegmentBytes(type, 1).Length, files[0].Size);
				if (type == TableType.Cid)
				{
					FileInfo downloaded = new(Path.Combine(_root, "assert-seeded-cid"));
					Assert.IsTrue(await _objects.GetFileAsync(new KeyspaceId(keyspace), $"Objects/{type}/{keyspace}/ab/{files[0].Path}", downloaded, default));
					CollectionAssert.AreEqual(SegmentBytes(type, 1), await File.ReadAllBytesAsync(downloaded.FullName));
				}
			}
			return;
		}
		IDataStoreTableService tables = _host!.Services.GetRequiredService<IDataStoreTableService>();
		DataStorePartitionValue? value = type == TableType.Ref
			? await tables.GetLocalTableByType<DataStoreRefRecord>().ReadWithoutRefreshAsync(new KeyspaceId(keyspace), "ab", s_key, default)
			: await tables.GetLocalTableByType<DataStoreCidRecord>().ReadWithoutRefreshAsync(new KeyspaceId(keyspace), "ab", CidKey(1), default);
		Assert.AreEqual(expected, value.HasValue);
		if (expected && type == TableType.Cid)
		{
			value!.Value.AsObject(out DataStoreCidRecord record);
			Assert.AreEqual(1, record.Weight);
		}
	}

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge, false)]
	[DataRow(DataStoreReplicationMode.Seed, false)]
	[DataRow(DataStoreReplicationMode.Merge, true)]
	[DataRow(DataStoreReplicationMode.Seed, true)]
	public async Task RestartSelectionRetainsSharedPoolUntilItsLastIncludedMemberIsRemovedAsync(DataStoreReplicationMode mode, bool cidOnly)
	{
		await StartAsync(sharedPool: true);
		NamespaceSettings policies = _host!.Services.GetRequiredService<IOptionsMonitor<NamespaceSettings>>().CurrentValue;
		policies.Policies.Clear();
		policies.Policies.Add("first", new() { StoragePool = "first-pool" });
		policies.Policies.Add("second", new() { StoragePool = "first-pool" });
		using SourceHandler source = new() { SharedPool = true };
		string[] tables = cidOnly ? new[] { "Cid" } : new[] { "Ref", "Cid" };
		string? checkpoint;
		using (DataStoreReplicator literal = Create(source, mode, tables: tables))
		{
			Assert.IsTrue(await literal.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
			checkpoint = literal.NamespaceViews.Single(view => view.Info.NamespaceToReplicate == new NamespaceId("second")).State.LastBucket;
			Assert.IsNotNull(checkpoint);
			ReplicationStateKey stateKey = new(new NamespaceId("second"), "isolation", ReplicatorVersion.DataStore, "http://source/");
			DataStorePartitionValue? persisted = await _host.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreImportReceipt>()
				.ReadWithoutRefreshAsync(KeyspaceId.FromNamespace(stateKey.Namespace), stateKey.Prefix, stateKey.Key, default);
			Assert.IsTrue(persisted.HasValue);
			persisted.Value.AsObject(out DataStoreImportReceipt receipt);
			Assert.IsTrue(receipt.IsCheckpoint);
			Assert.AreEqual(checkpoint, receipt.LastBucket);
		}
		int downloads = source.Downloads;
		using (DataStoreReplicator equivalent = Create(source, mode, tables: tables, namespaces: new() { "f*", "s*" }))
		{
			Assert.IsFalse(await equivalent.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
			Assert.AreEqual(checkpoint, equivalent.NamespaceViews.Single(view => view.Info.NamespaceToReplicate == new NamespaceId("second")).State.LastBucket);
			Assert.AreEqual(downloads, source.Downloads);
		}
		int firstDiscoveries = source.Discoveries.Where(pair => pair.Key.Namespace == "first").Sum(pair => pair.Value);
		using (DataStoreReplicator oneRemoved = Create(source, mode, tables: tables, namespaces: new() { "f*", "s*", "!first" }))
		{
			Assert.HasCount(1, oneRemoved.Jobs.Where(job => job.Type == TableType.Cid).ToArray());
			Assert.IsFalse(await oneRemoved.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
			Assert.AreEqual(downloads, source.Downloads, "Changing the shared pool owner must retain receipts/existence behavior.");
			Assert.AreEqual(firstDiscoveries, source.Discoveries.Where(pair => pair.Key.Namespace == "first").Sum(pair => pair.Value));
		}
		policies.Policies.Add("third", new() { StoragePool = "third-pool" });
		source.NamespacePools.Add("third", "third-pool");
		int poolInventories = source.Inventories[("first-pool", TableType.Cid)];
		source.Advance();
		using (DataStoreReplicator lastRemoved = Create(source, mode, tables: tables, namespaces: new() { "f*", "s*", "t*", "!first", "!second" }))
		{
			Assert.IsFalse(lastRemoved.Jobs.Any(job => job.Keyspace == new KeyspaceId("first-pool")));
			Assert.IsTrue(await lastRemoved.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
			Assert.AreEqual(poolInventories, source.Inventories[("first-pool", TableType.Cid)]);
			Assert.AreEqual(checkpoint, (await _host.Services.GetRequiredService<ReplicatorStateStore>().ReadAsync(new(new NamespaceId("second"), "isolation", ReplicatorVersion.DataStore, "http://source/")))!.LastBucket);
		}
		await AssertStoredAsync(mode, TableType.Cid, "first-pool", expected: true);
	}

	[TestMethod]
	public async Task NamedPolicyChangesRequireReplicatorRestartAsync()
	{
		await StartAsync();
		using SourceHandler source = new();
		NamespaceSettings policies = _host!.Services.GetRequiredService<IOptionsMonitor<NamespaceSettings>>().CurrentValue;
		policies.Policies.Clear();
		policies.Policies.Add("first", new() { StoragePool = "first-pool" });
		policies.Policies.Add("second", new() { StoragePool = "second-pool" });
		List<string> selectors = new() { "*" };
		using (DataStoreReplicator initial = Create(source, tables: new[] { "Ref" }, namespaces: selectors))
		{
			Assert.HasCount(2, initial.NamespaceViews.ToArray());
			policies.Policies.Add("third", new() { StoragePool = "third-pool" });
			Assert.IsTrue(await initial.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
			Assert.HasCount(2, initial.NamespaceViews.ToArray());
			Assert.IsFalse(source.Discoveries.ContainsKey(("third", TableType.Ref)));
			Assert.IsTrue(source.Discoveries.ContainsKey(("first", TableType.Ref)));
		}
		using DataStoreReplicator restarted = Create(source, tables: new[] { "Ref" }, namespaces: selectors);
		CollectionAssert.AreEqual(new[] { "first", "second", "third" }, restarted.NamespaceViews.Select(view => view.Info.NamespaceToReplicate.ToString()).ToArray());
		Assert.IsTrue(await restarted.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
		Assert.AreEqual(2, source.Discoveries[("first", TableType.Ref)]);
		Assert.AreEqual(1, source.Discoveries[("third", TableType.Ref)]);
		await AssertStoredAsync(DataStoreReplicationMode.Merge, TableType.Ref, "first", expected: true);
	}

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge, TableType.Cid, "prefixes", false, false)]
	[DataRow(DataStoreReplicationMode.Merge, TableType.Cid, "segments", true, false)]
	[DataRow(DataStoreReplicationMode.Merge, TableType.Cid, "download", false, false)]
	[DataRow(DataStoreReplicationMode.Merge, TableType.Ref, "download", true, false)]
	[DataRow(DataStoreReplicationMode.Seed, TableType.Cid, "prefixes", true, false)]
	[DataRow(DataStoreReplicationMode.Seed, TableType.Cid, "segments", false, false)]
	[DataRow(DataStoreReplicationMode.Seed, TableType.Cid, "download", true, false)]
	[DataRow(DataStoreReplicationMode.Seed, TableType.Ref, "download", false, false)]
	[DataRow(DataStoreReplicationMode.Merge, TableType.Cid, "download", false, true)]
	[DataRow(DataStoreReplicationMode.Seed, TableType.Cid, "download", false, true)]
	[DataRow(DataStoreReplicationMode.Merge, TableType.Ref, "download", true, true)]
	[DataRow(DataStoreReplicationMode.Seed, TableType.Ref, "download", true, true)]
	public async Task RepeatedPassesImportNewDataWhileAnotherNamespaceTableIsBlockedAsync(DataStoreReplicationMode mode, TableType slowType, string stage, bool reverse, bool shared)
	{
		await StartAsync(shared);
		using SourceHandler source = new() { SharedPool = shared };
		source.Gate("first", slowType, stage);
		using DataStoreReplicator owner = Create(source, mode, tables: reverse ? new[] { "Cid", "Ref" } : new[] { "Ref", "Cid" });
		await using ReplicationService service = Service(owner);
		DataStoreReplicationJob slow = owner.Jobs.Single(job => job.Owner.Info.NamespaceToReplicate == new NamespaceId("first") && job.Type == slowType);
		DataStoreReplicationJob[] fast = owner.Jobs.Where(job => job != slow).ToArray();
		try
		{
			await service.OnPollAsync(service.State, default).WaitAsync(s_timeout);
			await source.Entered.Task.WaitAsync(s_timeout);
			await Task.WhenAll(fast.Select(job => job.Task)).WaitAsync(s_timeout);
			Assert.IsFalse(slow.Task.IsCompleted);
			Task<bool> slowPass = slow.Task;
			source.Advance();
			await service.OnPollAsync(service.State, default).WaitAsync(s_timeout);
			Assert.AreSame(slowPass, slow.Task, "Polling must not overlap a running pass.");
			await Task.WhenAll(fast.Select(job => job.Task)).WaitAsync(s_timeout);
			foreach (DataStoreReplicationJob job in fast)
			{
				string ns = job.Owner.Info.NamespaceToReplicate.ToString();
				Assert.AreEqual(2, source.Discoveries[(ns, job.Type)]);
				Assert.IsTrue(await job.Task, "The second pass must import a newly advertised segment before the slow pass ends.");
				if (job.Type == TableType.Ref && mode == DataStoreReplicationMode.Merge)
				{
					DataStorePartitionValue? value = await _host!.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreRefRecord>()
						.ReadWithoutRefreshAsync(new KeyspaceId(ns), "ab", s_key, default);
					Assert.IsTrue(value.HasValue);
					value.Value.AsObject(out DataStoreRefRecord record);
					Assert.AreEqual((byte)2, record.Metadata.MutationId.ToByteArray()[^1]);
				}
				if (job.Type == TableType.Cid && mode == DataStoreReplicationMode.Merge)
				{
					DataStorePartitionValue? value = await _host!.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreCidRecord>()
						.ReadWithoutRefreshAsync(job.Keyspace, "ab", CidKey(2), default);
					Assert.IsTrue(value.HasValue);
					value.Value.AsObject(out DataStoreCidRecord record);
					Assert.AreEqual(2, record.Weight);
				}
			}
			Assert.IsFalse(slow.Task.IsCompleted);
			Assert.IsFalse(source.Discoveries.Keys.Any(key => key.Namespace == "regional"));
			Assert.HasCount(0, service.GetReplicators(new NamespaceId("regional")).ToArray());
			Assert.HasCount(1, service.GetReplicators(new NamespaceId("second")).ToArray());
		}
		finally
		{
			source.Release.TrySetResult();
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	[TestMethod]
	[DataRow(64, 4)]
	[DataRow(5, 4)]
	[DataRow(4, 4)]
	[DataRow(3, 2)]
	[DataRow(2, 2)]
	[DataRow(1, 1)]
	public async Task WorkersAreReservedDeterministicallyAcrossAllJobsAsync(int budget, int count)
	{
		await StartAsync();
		using SourceHandler source = new();
		string[] tables = count == 1 ? new[] { "Ref", "ref", "Blob" } : new[] { "Cid", "Ref", "Cid", "ImportReceipt" };
		using DataStoreReplicator owner = Create(source, budget: budget, tables: tables, namespaces: count <= 2 ? new() { "first" } : null);
		DataStoreReplicationJob[] jobs = owner.Jobs.ToArray();
		Assert.HasCount(count, jobs);
		Assert.AreEqual(budget, jobs.Sum(job => job.Workers));
		for (int index = 0; index < jobs.Length; index++)
		{
			Assert.AreEqual(budget / count + (index < budget % count ? 1 : 0), jobs[index].Workers);
		}
		source.BlockAllInventories = true;
		try
		{
			Task<bool> run = owner.TriggerNewReplicationsAsync();
			await source.AllInventoriesEntered(jobs.Sum(job => Math.Min(job.Workers, SourceHandler.Partitions))).WaitAsync(s_timeout);
			Assert.IsTrue(source.ActiveInventories <= budget);
			Assert.AreEqual(jobs.Sum(job => Math.Min(job.Workers, SourceHandler.Partitions)), source.ActiveInventories);
			source.Release.TrySetResult();
			await run.WaitAsync(s_timeout);
		}
		finally
		{
			source.Release.TrySetResult();
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	[TestMethod]
	public async Task SourceSiteSkipsMatchingPeersWithoutEndpointsAsync()
	{
		await StartAsync();
		using SourceHandler source = new();
		ClusterSettings cluster = new();
		cluster.Peers.Add(new PeerSettings { Name = "source" });
		cluster.Peers.Add(new PeerSettings { Name = "source", Endpoints = new() { new() { Url = new Uri("http://source/") } } });
		using DataStoreReplicator owner = ActivatorUtilities.CreateInstance<DataStoreReplicator>(_host!.Services,
			new ReplicatorSettings { Version = ReplicatorVersion.DataStore, ReplicatorName = "isolation", SourceSite = "source", NamespaceToReplicate = "first", DataStoreTableTypes = new[] { "Ref" } },
			cluster, new ClientFactory(source));
		Assert.IsTrue(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
		Assert.AreEqual(1, source.Discoveries[("first", TableType.Ref)]);
	}

	[TestMethod]
	public async Task ResetDiscardsSummariesCompletedWhileWaitingForCheckpointWriteAsync()
	{
		await StartAsync();
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		int writes = 0;
		using ReplicatorStateStore store = CreateStateStore(async (_, _, record, _) =>
		{
			if (record.LastBucket != null && Interlocked.Increment(ref writes) == 1)
			{
				entered.SetResult();
				await release.Task;
			}
		});
		using SourceHandler source = new();
		using DataStoreReplicator owner = Create(source, tables: new[] { "Ref" }, singular: "first", stateStore: store);
		Task<bool> first = owner.TriggerNewReplicationsAsync();
		Task reset = Task.CompletedTask;
		Task<bool> second = Task.FromResult(false);
		try
		{
			await entered.Task.WaitAsync(s_timeout);
			reset = owner.DeleteStateAsync();
			Assert.IsFalse(reset.IsCompleted);
			source.Advance();
			second = owner.TriggerNewReplicationsAsync();
			Assert.IsTrue(await owner.Jobs.Single().Task.WaitAsync(s_timeout));
			release.SetResult();
			await Task.WhenAll(first, second, reset).WaitAsync(s_timeout);
			Assert.IsNull(owner.State.LastBucket);
			Assert.IsNull((await store.ReadAsync(new(new NamespaceId("first"), "isolation", ReplicatorVersion.DataStore, "http://source/")))!.LastBucket);
		}
		finally
		{
			release.TrySetResult();
			await Task.WhenAll(first, second, reset).WaitAsync(s_timeout);
		}
	}

	[TestMethod]
	public async Task UnchangedInventoryObservesAnExternalCheckpointResetAsync()
	{
		await StartAsync();
		using SourceHandler source = new();
		using DataStoreReplicator owner = Create(source, tables: new[] { "Ref" }, singular: "first");
		Assert.IsTrue(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
		Assert.IsNotNull(owner.State.LastBucket);
		ReplicatorStateStore store = _host!.Services.GetRequiredService<ReplicatorStateStore>();
		ReplicationStateKey key = new(new NamespaceId("first"), "isolation", ReplicatorVersion.DataStore, "http://source/");
		await store.WriteAsync(key, null);
		Assert.IsFalse(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
		Assert.IsNull(owner.State.LastBucket);
		Assert.IsNull((await store.ReadAsync(key))!.LastBucket);
	}

	[TestMethod]
	public async Task DisposeDrainsAdmittedResetsAndRejectsNewOnesAsync()
	{
		await StartAsync();
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		using ReplicatorStateStore store = CreateStateStore(async (_, _, _, _) =>
		{
			entered.TrySetResult();
			await release.Task;
		});
		using SourceHandler source = new();
		using DataStoreReplicator owner = Create(source, tables: new[] { "Ref" }, singular: "first", stateStore: store);
		List<Task> resets = new() { owner.DeleteStateAsync() };
		Task disposing = Task.CompletedTask;
		try
		{
			await entered.Task.WaitAsync(s_timeout);
			disposing = Task.Run(owner.Dispose);
			using CancellationTokenSource deadline = new(s_timeout);
			while (true)
			{
				deadline.Token.ThrowIfCancellationRequested();
				Task attempt = owner.DeleteStateAsync();
				if (attempt.IsCompleted)
				{
					await Assert.ThrowsExactlyAsync<ObjectDisposedException>(() => attempt);
					break;
				}
				resets.Add(attempt);
				await Task.Yield();
			}
			Assert.IsFalse(disposing.IsCompleted, "Disposal must wait for the admitted reset's checkpoint write.");
		}
		finally
		{
			release.TrySetResult();
			await Task.WhenAll(resets.Append(disposing)).WaitAsync(s_timeout);
		}
	}

	private ReplicatorStateStore CreateStateStore(Func<KeyspaceId, string, DataStoreImportReceipt, CancellationToken, Task> onWritten)
	{
		DataStoreTable<DataStoreImportReceipt> receipts = new(_host!.Services, TableType.ImportReceipt, onWritten);
		Mock<IDataStoreTableService> tables = new();
		tables.Setup(service => service.GetLocalTableByType<DataStoreImportReceipt>()).Returns(receipts);
		IServiceProvider provider = Mock.Of<IServiceProvider>(services => services.GetService(typeof(IDataStoreTableService)) == tables.Object);
		return new ReplicatorStateStore(provider, _host.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>(),
			_host.Services.GetRequiredService<IOptionsMonitor<UnrealCloudDDCSettings>>());
	}

	[TestMethod]
	[DataRow(false, "first")]
	[DataRow(true, "first")]
	[DataRow(true, "second")]
	public async Task NamespaceResetInvalidatesOnlyItsOwnInFlightRoundAsync(bool shared, string resetNamespace)
	{
		await StartAsync(shared);
		using SourceHandler source = new() { SharedPool = shared };
		source.Gate("first", TableType.Cid, "download");
		using DataStoreReplicator owner = Create(source);
		await using ReplicationService service = Service(owner);
		IReplicator first = service.GetReplicators(new NamespaceId(resetNamespace)).Single();
		IReplicator second = service.GetReplicators(new NamespaceId(resetNamespace == "first" ? "second" : "first")).Single();
		Task<bool> run = owner.TriggerNewReplicationsAsync();
		try
		{
			await source.Entered.Task.WaitAsync(s_timeout);
			first.SetReplicationOffset(7);
			first.Dispose(); // A projected view must not destroy the owner's running work.
			source.Release.TrySetResult();
			await run.WaitAsync(s_timeout);
			Assert.AreEqual("7", first.State.LastBucket);
			Assert.IsNotNull(second.State.LastBucket);
			string? retained = second.State.LastBucket;
			await first.DeleteStateAsync();
			Assert.IsNull(first.State.LastBucket);
			Assert.AreEqual(retained, second.State.LastBucket);
			Assert.AreEqual("isolation", first.Info.ReplicatorName);
		}
		finally
		{
			source.Release.TrySetResult();
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	[TestMethod]
	public async Task RestartPreservesSingularCheckpointAndReceiptsAndExcludesRemovedNamespacesAsync()
	{
		await StartAsync();
		using SourceHandler source = new();
		string? checkpoint;
		using (DataStoreReplicator singular = Create(source, singular: "first"))
		{
			Assert.IsTrue(await singular.TriggerNewReplicationsAsync());
			checkpoint = singular.State.LastBucket;
		}
		int downloads = source.Downloads;
		using (DataStoreReplicator list = Create(source, namespaces: new() { "FIRST", "first" }))
		{
			Assert.IsFalse(await list.TriggerNewReplicationsAsync());
			Assert.AreEqual(checkpoint, list.State.LastBucket);
			Assert.AreEqual(downloads, source.Downloads);
		}
		using (DataStoreReplicator expanded = Create(source, namespaces: new() { "second", "first" }))
		{
			Assert.IsTrue(await expanded.TriggerNewReplicationsAsync());
		}
		int firstDiscoveries = source.Discoveries.Where(pair => pair.Key.Namespace == "first").Sum(pair => pair.Value);
		using (DataStoreReplicator removed = Create(source, namespaces: new() { "second" }))
		{
			Assert.IsFalse(await removed.TriggerNewReplicationsAsync());
			Assert.AreEqual(firstDiscoveries, source.Discoveries.Where(pair => pair.Key.Namespace == "first").Sum(pair => pair.Value));
		}
	}

	[TestMethod]
	[DataRow(false, DataStoreReplicationMode.Merge)]
	[DataRow(true, DataStoreReplicationMode.Merge)]
	[DataRow(false, DataStoreReplicationMode.Seed)]
	[DataRow(true, DataStoreReplicationMode.Seed)]
	public async Task SharedPoolsInventoryAndTransferCidSegmentsOnceAsync(bool shared, DataStoreReplicationMode mode)
	{
		await StartAsync(shared);
		long completions = 0;
		using MeterListener listener = new();
		listener.InstrumentPublished = (instrument, meterListener) =>
		{
			if (instrument.Name == "datastore-replication.completed")
			{
				meterListener.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<long>((_, value, _, _) => Interlocked.Add(ref completions, value));
		listener.Start();
		using SourceHandler source = new() { SharedPool = shared };
		using DataStoreReplicator owner = Create(source, mode);
		Assert.IsTrue(await owner.TriggerNewReplicationsAsync());
		Assert.AreEqual(1, source.Discoveries[("first", TableType.Cid)]);
		Assert.AreEqual(1, source.Discoveries[("second", TableType.Cid)]);
		Assert.AreEqual(1, source.Inventories[("first-pool", TableType.Cid)]);
		Assert.AreEqual(shared ? 3 : 4, source.Downloads, "Both Seed and Merge transfer each physical CID segment once.");
		Assert.AreEqual((long)source.Downloads, completions, "Shared CID work must not publish a completion for every namespace.");
		Assert.IsFalse(source.Discoveries.Keys.Any(key => key.Namespace == "regional"));
		Assert.IsTrue(owner.NamespaceViews.All(view => view.State.LastBucket != null));
		int downloads = source.Downloads;
		Assert.IsFalse(await owner.TriggerNewReplicationsAsync());
		Assert.AreEqual(downloads, source.Downloads, "Seed existence checks and Merge receipts still skip completed segments.");
		Assert.AreEqual((long)downloads, completions);
		if (mode == DataStoreReplicationMode.Merge)
		{
			DataStorePartitionValue? value = await _host!.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreCidRecord>()
				.ReadWithoutRefreshAsync(new KeyspaceId("first-pool"), "ab", CidKey(1), default);
			Assert.IsTrue(value.HasValue);
			value.Value.AsObject(out DataStoreCidRecord record);
			Assert.AreEqual(1, record.Weight);
		}
		else
		{
			List<DataStoreFile> files = new();
			await foreach (DataStoreFile file in _objects.EnumerateFilesAsync(new KeyspaceId("first-pool"), "Objects/Cid/first-pool/ab/", default))
			{
				files.Add(file);
			}
			Assert.HasCount(1, files);
			Assert.AreEqual((long)SegmentBytes(TableType.Cid, 1).Length, files[0].Size);
		}
	}

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge)]
	[DataRow(DataStoreReplicationMode.Seed)]
	public async Task SharedCidOnlyPassCompletesEveryNamespaceAndSurvivesOwnerRemovalAsync(DataStoreReplicationMode mode)
	{
		await StartAsync(sharedPool: true);
		using SourceHandler source = new() { SharedPool = true };
		string? checkpoint;
		using (DataStoreReplicator owner = Create(source, mode, budget: 1, tables: new[] { "Cid" }))
		{
			Assert.IsTrue(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
			Assert.AreEqual(1, source.Downloads);
			Assert.IsTrue(owner.NamespaceViews.All(view => view.State.LastBucket != null));
			checkpoint = owner.NamespaceViews.Single(view => view.Info.NamespaceToReplicate == new NamespaceId("second")).State.LastBucket;
		}
		using DataStoreReplicator remaining = Create(source, mode, budget: 1, tables: new[] { "Cid" }, singular: "second");
		Assert.IsFalse(await remaining.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
		Assert.AreEqual(checkpoint, remaining.State.LastBucket);
		Assert.AreEqual(1, source.Downloads);
		source.Advance();
		Assert.IsTrue(await remaining.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
		Assert.AreEqual(2, source.Downloads);
	}

	[TestMethod]
	[DataRow(3)]
	[DataRow(5)]
	public async Task SharedPoolReservesWorkersAcrossPhysicalJobsAsync(int budget)
	{
		await StartAsync(sharedPool: true);
		using SourceHandler source = new() { SharedPool = true, BlockAllInventories = true };
		using DataStoreReplicator owner = Create(source, budget: budget);
		try
		{
			Task<bool> run = owner.TriggerNewReplicationsAsync();
			await source.AllInventoriesEntered(budget).WaitAsync(s_timeout);
			Assert.AreEqual(budget, source.ActiveInventories);
			DataStoreReplicationJob[] jobs = owner.Jobs.ToArray();
			Assert.HasCount(3, jobs);
			for (int index = 0; index < jobs.Length; index++)
			{
				Assert.AreEqual(budget / jobs.Length + (index < budget % jobs.Length ? 1 : 0), jobs[index].Workers);
			}
			source.Release.TrySetResult();
			await run.WaitAsync(s_timeout);
			Assert.AreEqual(SourceHandler.Partitions, source.Inventories[("first-pool", TableType.Cid)]);
		}
		finally
		{
			source.Release.TrySetResult();
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	[TestMethod]
	public async Task DistinctPoolsRequireTheirOwnWorkerBudgetAsync()
	{
		await StartAsync();
		using SourceHandler source = new();
		Assert.ThrowsExactly<ArgumentException>(() => Create(source, budget: 3));
	}

	[TestMethod]
	public async Task InvalidResolvedBudgetFailsStartupInsteadOfOmittingReplicatorAsync()
	{
		Dictionary<string, string?> settings = new()
		{
			["Replication:Enabled"] = "true",
			["Replication:Replicators:0:Version"] = "DataStore",
			["Replication:Replicators:0:ReplicatorName"] = "invalid-pool-budget",
			["Replication:Replicators:0:ConnectionString"] = "http://source/",
			["Replication:Replicators:0:NamespacesToReplicate:0"] = "first",
			["Replication:Replicators:0:NamespacesToReplicate:1"] = "second",
			["Replication:Replicators:0:MaxParallelReplications"] = "3",
		};
		IHost host = CreateHost(extraSettings: settings);
		try
		{
			OptionsValidationException exception = await Assert.ThrowsExactlyAsync<OptionsValidationException>(() => host.StartAsync());
			StringAssert.Contains(exception.Message, "invalid-pool-budget", StringComparison.Ordinal);
			StringAssert.Contains(exception.Message, "4 replication jobs", StringComparison.Ordinal);
		}
		finally
		{
			// Options rejection precedes hosted-service initialization; dispose without stopping an unstarted host.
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

	[TestMethod]
	public async Task SharedCidGaugesAreEmittedOnlyByThePhysicalOwnerAsync()
	{
		await StartAsync(sharedPool: true);
		ConcurrentDictionary<(string Instrument, string Namespace, string Table), double> values = new();
		using MeterListener listener = new();
		listener.InstrumentPublished = (instrument, meterListener) =>
		{
			if (instrument.Name.StartsWith("datastore-replication.", StringComparison.Ordinal))
			{
				meterListener.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<double>((instrument, value, tags, _) =>
		{
			string ns = "";
			string table = "";
			foreach (KeyValuePair<string, object?> tag in tags)
			{
				if (tag.Key == "namespace")
				{
					ns = tag.Value!.ToString()!;
				}
				if (tag.Key == "datastore.table_type")
				{
					table = tag.Value!.ToString()!;
				}
			}
			values[(instrument.Name, ns, table)] = value;
		});
		listener.Start();
		using SourceHandler source = new() { SharedPool = true };
		source.Gate("first", TableType.Cid, "download");
		using DataStoreReplicator owner = Create(source);
		Task<bool> run = owner.TriggerNewReplicationsAsync();
		try
		{
			await source.Entered.Task.WaitAsync(s_timeout);
			await Task.WhenAll(owner.Jobs.Where(job => job.Type == TableType.Ref).Select(job => job.Task)).WaitAsync(s_timeout);
			listener.RecordObservableInstruments();
			Assert.AreEqual(1, values[("datastore-replication.pass.running", "first", "Cid")]);
			Assert.IsFalse(values.Keys.Any(key => key.Namespace == "second" && key.Table == "Cid"), "A non-owner must not emit false idle/coverage values for the shared CID job.");
			Assert.IsTrue(values.ContainsKey(("datastore-replication.pass.completed-age", "second", "Ref")));
			Assert.IsTrue(owner.NamespaceViews.All(view => view.Info.CountOfRunningReplications == 1));
			source.Release.TrySetResult();
			await run.WaitAsync(s_timeout);
			values.Clear();
			listener.RecordObservableInstruments();
			Assert.AreEqual(0, values[("datastore-replication.pass.running", "first", "Cid")]);
			Assert.IsTrue(values.ContainsKey(("datastore-replication.pass.completed-age", "first", "Cid")));
			Assert.IsFalse(values.Keys.Any(key => key.Namespace == "second" && key.Table == "Cid"));
		}
		finally
		{
			source.Release.TrySetResult();
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	[TestMethod]
	[DataRow("first")]
	[DataRow("second")]
	public async Task SharedPoolValidatesEveryNamespaceWithoutAdvancingMismatchedCheckpointAsync(string mismatched)
	{
		await StartAsync(sharedPool: true);
		using SourceHandler source = new() { SharedPool = true, Failure = "pool", FailedNamespace = mismatched };
		using DataStoreReplicator owner = Create(source);
		Assert.IsTrue(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
		Assert.AreEqual(1, source.Discoveries[("first", TableType.Cid)]);
		Assert.AreEqual(1, source.Discoveries[("second", TableType.Cid)]);
		Assert.AreEqual(1, source.Inventories[("first-pool", TableType.Cid)]);
		Assert.IsFalse(source.DownloadedKeyspaces.Contains("wrong-pool"));
		foreach (IReplicator view in owner.NamespaceViews)
		{
			Assert.AreEqual(view.Info.NamespaceToReplicate.ToString() == mismatched, view.State.LastBucket == null);
		}
	}

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge, false, false, false)]
	[DataRow(DataStoreReplicationMode.Seed, false, false, false)]
	[DataRow(DataStoreReplicationMode.Merge, true, false, false)]
	[DataRow(DataStoreReplicationMode.Seed, true, false, false)]
	[DataRow(DataStoreReplicationMode.Merge, false, true, false)]
	[DataRow(DataStoreReplicationMode.Seed, false, true, false)]
	[DataRow(DataStoreReplicationMode.Merge, true, true, false)]
	[DataRow(DataStoreReplicationMode.Seed, true, true, false)]
	[DataRow(DataStoreReplicationMode.Merge, false, false, true)]
	[DataRow(DataStoreReplicationMode.Seed, false, false, true)]
	[DataRow(DataStoreReplicationMode.Merge, true, false, true)]
	[DataRow(DataStoreReplicationMode.Seed, true, false, true)]
	[DataRow(DataStoreReplicationMode.Merge, false, true, true)]
	[DataRow(DataStoreReplicationMode.Seed, false, true, true)]
	[DataRow(DataStoreReplicationMode.Merge, true, true, true)]
	[DataRow(DataStoreReplicationMode.Seed, true, true, true)]
	public async Task DisableOrLeadershipLossCancelsAndDrainsBeforeRestartAsync(DataStoreReplicationMode mode, bool leadershipLoss, bool shared, bool lending)
	{
		await StartAsync(shared);
		using SourceHandler source = new() { IgnoreCancellation = true, SharedPool = shared };
		source.Gate("first", TableType.Ref, "download");
		using DataStoreReplicator owner = Create(source, mode, ceiling: lending ? 2 : null);
		ReplicationSettings settings = new() { Enabled = true };
		TestLeaderElection leader = new();
		await using ReplicationService service = Service(owner, settings, leader);
		try
		{
			await service.OnPollAsync(service.State, default);
			await source.Entered.Task.WaitAsync(s_timeout);
			if (leadershipLoss)
			{
				leader.SetLeader(false);
				leader.SetLeader(true);
			}
			else
			{
				settings.Enabled = false;
				await service.OnPollAsync(service.State, default);
			}
			await source.CancellationObserved.Task.WaitAsync(s_timeout);
			Task drain = owner.StopReplicatingAsync();
			DataStoreReplicationJob slow = owner.Jobs.Single(job => job.Namespace == new NamespaceId("first") && job.Type == TableType.Ref);
			Task<bool> previous = slow.Task;
			Assert.IsFalse(drain.IsCompleted);
			foreach (DataStoreReplicationJob job in owner.Jobs.Where(job => job != slow))
			{
				try
				{
					await job.Task.WaitAsync(s_timeout);
				}
				catch (OperationCanceledException)
				{
				}
			}
			DataStoreReplicationJob independent = owner.Jobs.Single(job => job.Namespace == slow.Namespace && job.Type == TableType.Cid);
			Task<bool> precedingCid = independent.Task;
			source.Advance();
			settings.Enabled = true;
			await service.OnPollAsync(service.State, default);
			await service.OnPollAsync(service.State, default);
			Assert.AreSame(previous, slow.Task);
			Assert.AreNotSame(precedingCid, independent.Task, "A draining Ref pass must not block a new CID pass in the same namespace.");
			await Task.WhenAll(owner.Jobs.Where(job => job != slow).Select(job => job.Task)).WaitAsync(s_timeout);
			Assert.IsFalse(previous.IsCompleted);
			source.Release.TrySetResult();
			await drain.WaitAsync(s_timeout);
			Assert.IsTrue(owner.Jobs.All(job => job.Task.IsCompleted));
			Assert.IsTrue(owner.Jobs.All(job => job.Owner.Info.CountOfRunningReplications == 0));
			source.Release.TrySetResult();
			settings.Enabled = true;
			Assert.IsTrue(await owner.TriggerNewReplicationsAsync());
		}
		finally
		{
			source.Release.TrySetResult();
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ServicePublishesCompletedRoundsWithoutAnotherPollAsync(bool shared)
	{
		await StartAsync(sharedPool: shared);
		Dictionary<KeyspaceId, TaskCompletionSource> written = new()
		{
			[new KeyspaceId("first")] = new(TaskCreationOptions.RunContinuationsAsynchronously),
			[new KeyspaceId("second")] = new(TaskCreationOptions.RunContinuationsAsynchronously),
		};
		using ReplicatorStateStore store = CreateStateStore((keyspace, _, record, _) =>
		{
			if (record.LastBucket != null)
			{
				written[keyspace].TrySetResult();
			}
			return Task.CompletedTask;
		});
		using SourceHandler source = new() { SharedPool = shared };
		using DataStoreReplicator owner = Create(source, stateStore: store);
		await using ReplicationService service = Service(owner);
		// Finish initial loading before dispatch so it cannot publish a later pass's summary incidentally.
		foreach (DataStoreNamespaceReplicator context in owner.Jobs.SelectMany(job => job.Namespaces).Distinct())
		{
			await context.FlushCheckpointAsync().WaitAsync(s_timeout);
		}
		await service.OnPollAsync(service.State, default);
		await Task.WhenAll(owner.Jobs.Select(job => job.Task)).WaitAsync(s_timeout);
		await Task.WhenAll(written.Values.Select(completion => completion.Task)).WaitAsync(s_timeout);
		foreach (IReplicator view in owner.NamespaceViews)
		{
			ReplicatorState? persisted = await store.ReadAsync(new(view.Info.NamespaceToReplicate, "isolation", ReplicatorVersion.DataStore, "http://source/"));
			Assert.IsNotNull(persisted?.LastBucket);
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task BlockedOrFailedCheckpointDoesNotBlockImportsAndRetriesLaterAsync(bool fail)
	{
		Mock<IReplicationLog> legacy = new();
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		legacy.Setup(log => log.GetReplicatorStateAsync(new NamespaceId("first"), "isolation")).Returns(async () =>
		{
			entered.TrySetResult();
			await release.Task;
			if (fail)
			{
				throw new IOException("checkpoint unavailable");
			}
			return new ReplicatorState();
		});
		await StartAsync(legacy: legacy);
		using SourceHandler source = new();
		using DataStoreReplicator owner = Create(source);
		await using ReplicationService service = Service(owner);
		try
		{
			await service.OnPollAsync(service.State, default);
			await entered.Task.WaitAsync(s_timeout);
			await Task.WhenAll(owner.Jobs.Select(job => job.Task)).WaitAsync(s_timeout);
			source.Advance();
			await service.OnPollAsync(service.State, default);
			await Task.WhenAll(owner.Jobs.Select(job => job.Task)).WaitAsync(s_timeout);
			Assert.IsTrue(owner.Jobs.All(job => job.Task.Result));
			legacy.Verify(log => log.GetReplicatorStateAsync(new NamespaceId("first"), "isolation"), Times.Once);
			release.TrySetResult();
			legacy.Setup(log => log.GetReplicatorStateAsync(new NamespaceId("first"), "isolation")).ReturnsAsync(new ReplicatorState());
			await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout);
			Assert.IsNotNull(service.GetReplicators(new NamespaceId("first")).Single().State.LastBucket);
		}
		finally
		{
			release.TrySetResult();
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	[TestMethod]
	public async Task FailedJobStillPublishesOtherNamespacesCompletedCheckpointsAsync()
	{
		await StartAsync();
		using SourceHandler source = new() { Failure = "discovery" };
		using DataStoreReplicator owner = Create(source);
		HttpRequestException exception = await Assert.ThrowsExactlyAsync<HttpRequestException>(() => owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
		Assert.AreEqual(HttpStatusCode.NotFound, exception.StatusCode);
		Assert.IsNull(owner.NamespaceViews.Single(view => view.Info.NamespaceToReplicate == new NamespaceId("first")).State.LastBucket);
		IReplicator second = owner.NamespaceViews.Single(view => view.Info.NamespaceToReplicate == new NamespaceId("second"));
		Assert.IsNotNull(second.State.LastBucket);
		ReplicatorStateStore store = _host!.Services.GetRequiredService<ReplicatorStateStore>();
		ReplicatorState? persisted = await store.ReadAsync(new(new NamespaceId("second"), "isolation", ReplicatorVersion.DataStore, "http://source/"));
		Assert.AreEqual(second.State.LastBucket, persisted?.LastBucket);
	}

	[TestMethod]
	[DataRow("discovery", TableType.Ref)]
	[DataRow("pool", TableType.Cid)]
	[DataRow("inventory", TableType.Ref)]
	public async Task InvalidScopeOrMissingSourceDoesNotBlockOtherJobsAsync(string failure, TableType failedType)
	{
		await StartAsync();
		using SourceHandler source = new() { Failure = failure };
		using DataStoreReplicator owner = Create(source);
		await using ReplicationService service = Service(owner);
		DataStoreReplicationJob failed = owner.Jobs.Single(job => job.Namespace == new NamespaceId("first") && job.Type == failedType);
		await service.OnPollAsync(service.State, default);
		if (failure == "discovery")
		{
			HttpRequestException exception = await Assert.ThrowsExactlyAsync<HttpRequestException>(async () => await failed.Task.WaitAsync(s_timeout));
			Assert.AreEqual(HttpStatusCode.NotFound, exception.StatusCode);
		}
		else if (failure == "pool")
		{
			await Assert.ThrowsExactlyAsync<InvalidDataException>(async () => await failed.Task.WaitAsync(s_timeout));
		}
		else
		{
			Assert.IsFalse(await failed.Task.WaitAsync(s_timeout));
		}
		await Task.WhenAll(owner.Jobs.Where(job => job != failed).Select(job => job.Task)).WaitAsync(s_timeout);
		Assert.IsTrue(owner.Jobs.Where(job => job != failed).All(job => job.Task.Result));
		Assert.IsFalse(source.DownloadedKeyspaces.Contains("regional"));
		int firstPassDownloads = source.Downloads;
		source.Advance();
		await service.OnPollAsync(service.State, default);
		await Task.WhenAll(owner.Jobs.Where(job => job != failed).Select(job => job.Task)).WaitAsync(s_timeout);
		Assert.IsTrue(source.Downloads > firstPassDownloads);
	}

	private sealed class SourceHandler : HttpMessageHandler
	{
		internal const int Partitions = 20;
		private readonly ConcurrentDictionary<(string Keyspace, TableType Type, int Round), DataStoreSegmentReplicationLogEvent> _segments = new();
		private readonly ConcurrentDictionary<DataStoreSegmentId, byte[]> _bytes = new();
		private readonly TaskCompletionSource _inventoryChanged = new(TaskCreationOptions.RunContinuationsAsynchronously);
		private int _round = 1;
		private int _downloads;
		private int _activeInventories;
		private int _maximumInventories;
		private int _expectedInventories;
		private (string Namespace, TableType Type, string Stage)? _gate;
		internal bool SharedPool { get; init; }
		internal Dictionary<string, string> NamespacePools { get; } = new();
		internal Dictionary<string, CbObject> RefPayloads { get; } = new();
		internal string? Failure { get; init; }
		internal string FailedNamespace { get; init; } = "first";
		internal ConcurrentBag<string> DownloadedKeyspaces { get; } = new();
		internal bool BlockAllInventories { get; set; }
		internal bool IgnoreCancellation { get; init; }
		internal TaskCompletionSource Entered { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		internal TaskCompletionSource CancellationObserved { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		internal TaskCompletionSource Release { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		internal ConcurrentDictionary<(string Namespace, TableType Type), int> Discoveries { get; } = new();
		internal ConcurrentDictionary<(string Keyspace, TableType Type), int> Inventories { get; } = new();
		internal int Downloads => Volatile.Read(ref _downloads);
		internal int ActiveInventories => Volatile.Read(ref _activeInventories);
		internal int MaximumActiveInventories => Volatile.Read(ref _maximumInventories);
		internal void Gate(string ns, TableType type, string stage) => _gate = (ns, type, stage);
		internal void Advance() => Interlocked.Increment(ref _round);

		internal Task AllInventoriesEntered(int expected)
		{
			Volatile.Write(ref _expectedInventories, expected);
			if (ActiveInventories >= expected)
			{
				_inventoryChanged.TrySetResult();
			}
			return _inventoryChanged.Task;
		}

		protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
		{
			string[] path = request.RequestUri!.AbsolutePath.Split('/', StringSplitOptions.RemoveEmptyEntries);
			TableType type = Enum.Parse<TableType>(path[4]);
			string stage = path[^1] is "prefixes" or "segments" ? path[^1] : "download";
			string ns = stage == "prefixes" ? request.RequestUri.Query.Split('=')[1] : path[5].Replace("-pool", "", StringComparison.Ordinal);
			if (_gate == (ns, type, stage))
			{
				await using CancellationTokenRegistration registration = cancellationToken.Register(() => CancellationObserved.TrySetResult());
				Entered.TrySetResult();
				await Release.Task.WaitAsync(IgnoreCancellation ? CancellationToken.None : cancellationToken);
			}
			if (stage == "prefixes")
			{
				if (Failure == "discovery" && ns == "first" && type == TableType.Ref)
				{
					return new HttpResponseMessage(HttpStatusCode.NotFound);
				}
				Discoveries.AddOrUpdate((ns, type), 1, (_, count) => count + 1);
				string keyspaceName = ns;
				if (type == TableType.Cid)
				{
					if (Failure == "pool" && ns == FailedNamespace)
					{
						keyspaceName = "wrong-pool";
					}
					else
					{
						keyspaceName = NamespacePools.GetValueOrDefault(ns, SharedPool ? "first-pool" : ns + "-pool");
					}
				}
				KeyspaceId keyspace = new(keyspaceName);
				List<DataStoreReplicationPartition> partitions = Enumerable.Range(0, BlockAllInventories ? Partitions : 1)
					.Select(index => new DataStoreReplicationPartition(keyspace, index == 0 ? "ab" : index.ToString(System.Globalization.CultureInfo.InvariantCulture))).ToList();
				return Json(new DataStoreReplicationPartitions(partitions));
			}
			if (stage == "segments")
			{
				Inventories.AddOrUpdate((path[5], type), 1, (_, count) => count + 1);
				if (BlockAllInventories)
				{
					int active = Interlocked.Increment(ref _activeInventories);
					int maximum;
					do
					{
						maximum = Volatile.Read(ref _maximumInventories);
					}
					while (active > maximum && Interlocked.CompareExchange(ref _maximumInventories, active, maximum) != maximum);
					if (active >= Volatile.Read(ref _expectedInventories) && Volatile.Read(ref _expectedInventories) > 0)
					{
						_inventoryChanged.TrySetResult();
					}
					try
					{
						await Release.Task.WaitAsync(cancellationToken);
					}
					finally
					{
						Interlocked.Decrement(ref _activeInventories);
					}
					return Json(new DataStoreSegmentReplicationLogEvents(new()));
				}
				int round = Volatile.Read(ref _round);
				DataStoreSegmentReplicationLogEvent segment = _segments.GetOrAdd((path[5], type, round), key =>
				{
					byte[] bytes = SegmentBytes(type, round, RefPayloads.GetValueOrDefault(key.Keyspace));
					DataStoreSegmentId id = DataStoreSegmentId.NewId();
					_bytes[id] = bytes;
					return new(new KeyspaceId(key.Keyspace), type, "ab", id, bytes.Length);
				});
				if (Failure == "inventory" && path[5] == "first" && type == TableType.Ref)
				{
					segment = new(new KeyspaceId("regional"), type, "ab", segment.SegmentId, segment.Size);
				}
				return Json(new DataStoreSegmentReplicationLogEvents(new() { segment }));
			}
			DownloadedKeyspaces.Add(path[5]);
			Interlocked.Increment(ref _downloads);
			return new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(_bytes[DataStoreSegmentId.Parse(path[^1])]) };
		}

		private static HttpResponseMessage Json<T>(T value) => new(HttpStatusCode.OK) { Content = JsonContent.Create(value) };
	}

	private static DataStorePartitionKey CidKey(int version) => DataStoreCidRecord.GetPartitionKey(ContentId.FromBlobIdentifier(BlobId.FromBlob(new byte[] { (byte)version })));

	private static byte[] SegmentBytes(TableType type, int version, CbObject? refPayload = null)
	{
		byte[] mutation = new byte[12];
		mutation[^1] = (byte)version;
		byte[] blob = (refPayload ?? CbObject.Empty).GetView().ToArray();
		byte[] payload = type == TableType.Ref
			? DataStoreRefRecord.Serialize(new DataStoreRefRecord(BlobId.FromBlob(blob), blob) { Metadata = new(new CbObjectId(mutation), DateTime.UtcNow.Ticks, false, true) })
			: DataStoreCidRecord.Serialize(new DataStoreCidRecord(BlobId.FromBlob(new byte[] { (byte)version })) { Weight = version });
		using MemoryStream stream = new();
		new CbObjectStreamHeader().WriteToStream(stream);
		using BinaryWriter writer = new(stream);
		writer.Write((type == TableType.Ref ? s_key : CidKey(version)).ToByteArray());
		writer.Write(payload.Length);
		writer.Write(payload);
		return stream.ToArray();
	}

	private sealed class TestLeaderElection : ILeaderElection
	{
		private bool _leader = true;
		public bool IsThisInstanceLeader() => _leader;
		public event EventHandler<OnLeaderChangedEventArgs>? OnLeaderChanged;
		public void SetLeader(bool leader)
		{
			_leader = leader;
			OnLeaderChanged?.Invoke(this, new OnLeaderChangedEventArgs(leader, "test"));
		}
	}

	private sealed class ClientFactory : IHttpClientFactory
	{
		private readonly HttpMessageHandler _handler;
		internal TimeSpan Timeout { get; init; } = TimeSpan.FromSeconds(100);
		public ClientFactory(HttpMessageHandler handler) => _handler = handler;
		public HttpClient CreateClient(string name) => new(_handler, disposeHandler: false) { BaseAddress = new Uri("http://source/"), Timeout = Timeout };
	}
}
