// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.AspNet;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.FunctionalTests.Replication;
using Jupiter.Implementation;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Serilog;

namespace Jupiter.FunctionalTests.References;

[TestClass]
[DoNotParallelize]
public class DataStoreNativeRefTests : FunctionalTestBase
{
	[TestMethod]
	[DataRow(false, false, false)]
	[DataRow(true, false, false)]
	[DataRow(false, true, false)]
	[DataRow(true, true, false)]
	[DataRow(false, false, true)]
	[DataRow(true, false, true)]
	[DataRow(false, true, true)]
	[DataRow(true, true, true)]
	public async Task NativeRefNeedsAndDeletionSurviveRealSegmentReplayAsync(bool paged, bool redis, bool fifo)
	{
		string? redisConnection = Environment.GetEnvironmentVariable("JUPITER_FLUSH_TEST_REDIS");
		if (redis && String.IsNullOrWhiteSpace(redisConnection))
		{
			Assert.Inconclusive("Set JUPITER_FLUSH_TEST_REDIS to a dedicated test Redis.");
		}
		NamespaceId ns = new("test-native-ref-" + Guid.NewGuid().ToString("N"));
		BucketId bucket = new("bucket");
		string root = Path.Combine(Path.GetTempPath(), "jupiter-native-ref-" + Guid.NewGuid().ToString("N"));
		Dictionary<string, string?> settings = new()
		{
			["UnrealCloudDDC:ReferencesDbImplementation"] = "DataStore",
			["UnrealCloudDDC:ContentIdStoreImplementation"] = "Memory",
			["UnrealCloudDDC:BlobIndexImplementation"] = "Memory",
			["UnrealCloudDDC:ReplicationLogWriterImplementation"] = "Memory",
			["UnrealCloudDDC:DataStoreImplementation"] = redis ? "Redis" : "Filesystem",
			["UnrealCloudDDC:EventImplementation"] = "Local",
			["UnrealCloudDDC:EnableForceSubmitRefBlobToBlobStore"] = "false",
			["DataStore:Enabled"] = "false",
			["DataStore:RefMergeWritesEnabled"] = "true",
			["DataStore:DehydrationEnabled"] = "true",
			["DataStore:RootDir"] = root,
			["DataStore:BlockPartitions:Enabled"] = paged.ToString(),
			["DataStore:BlockPartitions:PayloadPaging:UseFifoAdmission"] = fifo.ToString(),
			["DataStore:BlockPartitions:PayloadPaging:Enabled"] = paged.ToString(),
			["DataStore:BlockPartitions:PayloadPaging:RootDir"] = Path.Combine(root, "payloads"),
			["CacheRef:Enabled"] = "false",
			["Redis:Enabled"] = redis.ToString(),
			["Redis:ConnectionString"] = redisConnection,
		};
		IConfigurationRoot configuration = new ConfigurationBuilder().AddJsonFile("appsettings.Testing.json", true).AddInMemoryCollection(settings).Build();
		InMemoryDataStoreObjectStore objectStore = new InMemoryDataStoreObjectStore();
		async Task FlushAsync(IDataStoreTableLog tableLog)
		{
			await tableLog.FlushAsync();
			if (redis)
			{
				// Local notifications re-download asynchronously; wait before reading the replay files.
				Assert.IsTrue(await TestWait.UntilAsync(() => objectStore.StoredPaths.All(path => objectStore.FetchedPaths.Contains(path)), TimeSpan.FromSeconds(10)),
					"Segment notifications must finish downloading before replay is inspected.");
			}
		}
		IHost CreateHost() => TrackHost(new HostBuilder().ConfigureWebHost(web => web.UseTestServer().UseConfiguration(configuration)
			.UseEnvironment("Testing").ConfigureServices(services => services.AddSerilog((_, logger) => logger.ReadFrom.Configuration(configuration))).UseStartup<JupiterStartup>()
			.ConfigureTestServices(services =>
			{
				services.AddSingleton<IDataStoreObjectStore>(objectStore);
				services.Configure<AuthSettings>(auth => auth.Policies.Add(new AclPolicy
				{
					Claims = new List<string> { "*" },
					Actions = new List<JupiterAclAction> { JupiterAclAction.WriteObject },
					Scope = new AclScope
					{
						Namespaces = new List<AclScopeEntry> { new AclScopeEntry { Values = new List<string> { ns.ToString() } } },
						Buckets = new List<AclScopeEntry> { new AclScopeEntry { Values = new List<string> { bucket.ToString() } } }
					}
				}));
			})).Build());
		IHost host = CreateHost();
		try
		{
			await host.StartAsync();
			IServiceProvider services = host.GetTestServer().Services;
			Assert.IsFalse(services.GetRequiredService<BlockMaintenanceService>().Budget.UseFifoAdmission);
			IRefService refs = services.GetRequiredService<IRefService>();
			IReferencesStore store = services.GetRequiredService<IReferencesStore>();
			IDataStoreTableService tables = services.GetRequiredService<IDataStoreTableService>();
			RefId key = RefId.FromName("native");
			KeyspaceId keyspace = KeyspaceId.FromNamespace(ns);
			IDataStoreTableLog log = services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Ref, bucket.ToString());
			CbObject original = CbObject.Empty;
			BlobId originalHash = BlobId.FromBlob(original.GetView().ToArray());
			Assert.IsTrue((await refs.PutAsync(ns, bucket, key, originalHash, original)).IsComplete);
			DataStoreTable<DataStoreRefRecord> table = tables.GetLocalTableByType<DataStoreRefRecord>();
			DataStorePartitionKey partitionKey = DataStoreRefRecord.GetPartitionKey(key);
			await FlushAsync(log);
			DataStorePartitionValue before = (await table.FindAsync(keyspace, bucket.ToString(), partitionKey))!.Value;
			before.AsObject(out DataStoreRefRecord first);
			Assert.IsFalse(first.Metadata.IsLegacy);
			int initialEntries = await log.GetEntriesAsync().CountAsync();
			IReplicationLog replicationLog = services.GetRequiredService<IReplicationLog>();
			int initialEvents = await replicationLog.GetAsync(ns, null, null).CountAsync();
			Assert.AreEqual(1, initialEntries);
			using HttpClient client = host.GetTestServer().CreateClient();
			for (int i = 0; i < 3; i++)
			{
				using ByteArrayContent content = new ByteArrayContent(original.GetView().ToArray());
				content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
				content.Headers.Add(CommonHeaders.HashHeaderName, originalHash.ToString());
				using HttpResponseMessage response = await client.PutAsync(new Uri($"api/v1/refs/{ns}/{bucket}/{key}.uecb", UriKind.Relative), content);
				Assert.AreEqual(HttpStatusCode.OK, response.StatusCode, await response.Content.ReadAsStringAsync());
			}
			await FlushAsync(log);
			Assert.AreEqual(initialEntries, await log.GetEntriesAsync().CountAsync(), "Native Put plus finalize must suppress physical entries across flushes.");
			DataStorePartitionValue after = (await table.FindAsync(keyspace, bucket.ToString(), partitionKey))!.Value;
			Assert.AreEqual(initialEvents + 3, await replicationLog.GetAsync(ns, null, null).CountAsync(), "Every accepted request still emits its finalize replication event.");
			Assert.IsTrue(after.LastLogWriteTimeUtc <= before.LastLogWriteTimeUtc, "Replay can recover the segment timestamp, but identical use must not advance the physical write age.");
			CollectionAssert.AreEqual(before.GetFirstRow(), after.GetFirstRow());
			Assert.IsTrue(after.IsFinalized);
			await DehydrateAsync(tables, keyspace, bucket);
			Assert.IsTrue((await refs.PutAsync(ns, bucket, key, originalHash, original)).IsComplete);
			await FlushAsync(log);
			Assert.AreEqual(initialEntries, await log.GetEntriesAsync().CountAsync());
			DataStorePartitionValue replayed = (await table.FindAsync(keyspace, bucket.ToString(), partitionKey))!.Value;
			CollectionAssert.AreEqual(before.GetFirstRow(), replayed.GetFirstRow());
			BlobId missing = BlobId.FromBlob(new byte[] { 42 });
			CbObject replacement = CbObject.Build(writer => writer.WriteBinaryAttachment("attachment", missing.AsIoHash()));
			BlobId replacementHash = BlobId.FromBlob(replacement.GetView().ToArray());
			RefWriteResult result = await refs.PutAsync(ns, bucket, key, replacementHash, replacement, allowOverwrite: true);
			Assert.IsFalse(result.IsComplete);
			Assert.AreEqual(missing.ToString(), result.Needs.Single().ToString());
			await FlushAsync(log);
			int entriesWithNeeds = await log.GetEntriesAsync().CountAsync();
			DataStorePartitionValue withNeeds = (await table.FindAsync(keyspace, bucket.ToString(), partitionKey))!.Value;
			RefWriteResult repeated = await refs.PutAsync(ns, bucket, key, replacementHash, replacement);
			Assert.IsFalse(repeated.IsComplete, "Equal-content admission must still run dependency validation.");
			Assert.AreEqual(missing.ToString(), repeated.Needs.Single().ToString());
			await FlushAsync(log);
			Assert.AreEqual(entriesWithNeeds, await log.GetEntriesAsync().CountAsync());
			DataStorePartitionValue repeatedNeeds = (await table.FindAsync(keyspace, bucket.ToString(), partitionKey))!.Value;
			CollectionAssert.AreEqual(withNeeds.GetFirstRow(), repeatedNeeds.GetFirstRow());
			RefRecord retained = (await store.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None))!;
			Assert.IsTrue(retained.IsFinalized);
			Assert.AreEqual(replacementHash, retained.BlobIdentifier);
			await Assert.ThrowsExactlyAsync<ObjectHashMismatchException>(() => refs.FinalizeAsync(ns, bucket, key, originalHash));
			await FlushAsync(log);
			await DehydrateAsync(tables, keyspace, bucket);
			DataStorePartitionValue? replayedReplacement = await table.FindAsync(keyspace, bucket.ToString(), partitionKey, consistentRead: false);
			Assert.IsNotNull(replayedReplacement);
			Assert.IsTrue(replayedReplacement.Value.IsFinalized);
			CollectionAssert.AreEqual(withNeeds.GetFirstRow(), replayedReplacement.Value.GetFirstRow());
			await store.DeleteAsync(ns, bucket, key);
			await FlushAsync(log);
			await DehydrateAsync(tables, keyspace, bucket);
			Assert.IsNull(await table.FindAsync(keyspace, bucket.ToString(), partitionKey, consistentRead: false));
			Assert.AreEqual(0, await store.GetRecordsWithoutAccessTimeAsync().CountAsync());
			await store.PutAsync(ns, bucket, key, originalHash, original.GetView().ToArray(), false);
			await FlushAsync(log);
			await DehydrateAsync(tables, keyspace, bucket);
			DataStorePartitionValue? replayedStaged = await table.FindAsync(keyspace, bucket.ToString(), partitionKey, consistentRead: false);
			Assert.IsNotNull(replayedStaged);
			Assert.IsFalse(replayedStaged.Value.IsFinalized);
			replayedStaged.Value.AsObject(out DataStoreRefRecord staged);
			Assert.AreEqual(originalHash.AsIoHash(), staged.BlobHash);
			CollectionAssert.AreEqual(original.GetView().ToArray(), staged.Blob);
			Assert.IsTrue((await refs.PutAsync(ns, bucket, key, originalHash, original)).IsComplete);
			await FlushAsync(log);
			int entriesBeforeRestart = await log.GetEntriesAsync().CountAsync();
			DataStorePartitionValue beforeRestart = (await table.FindAsync(keyspace, bucket.ToString(), partitionKey))!.Value;
			await CleanupHostsAsync();
			host = CreateHost();
			await host.StartAsync();
			IRefService restartedRefs = host.Services.GetRequiredService<IRefService>();
			Assert.IsTrue((await restartedRefs.PutAsync(ns, bucket, key, originalHash, original)).IsComplete);
			IDataStoreTableLog restartedLog = host.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Ref, bucket.ToString());
			await FlushAsync(restartedLog);
			Assert.AreEqual(entriesBeforeRestart, await restartedLog.GetEntriesAsync().CountAsync());
			DataStoreTable<DataStoreRefRecord> restartedTable = host.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreRefRecord>();
			DataStorePartitionValue afterRestart = (await restartedTable.FindAsync(keyspace, bucket.ToString(), partitionKey))!.Value;
			CollectionAssert.AreEqual(beforeRestart.GetFirstRow(), afterRestart.GetFirstRow());
			Assert.IsTrue(afterRestart.IsFinalized);
		}
		finally
		{
			await CleanupHostsAsync();
			if (Directory.Exists(root))
			{
				Directory.Delete(root, true);
			}
		}
	}

	private static async Task DehydrateAsync(IDataStoreTableService tables, KeyspaceId keyspace, BucketId bucket)
	{
		using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
		while (!await tables.DehydratePrefixIfIdleAsync(TableType.Ref, keyspace, bucket.ToString(), TimeSpan.Zero, timeout.Token).WaitAsync(timeout.Token))
		{
			await Task.Delay(10, timeout.Token);
		}
	}
}
