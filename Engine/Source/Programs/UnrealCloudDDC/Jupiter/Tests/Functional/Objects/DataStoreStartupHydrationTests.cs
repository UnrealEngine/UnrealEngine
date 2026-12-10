// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.FunctionalTests.Replication;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Serilog;
using Logger = Serilog.Core.Logger;

namespace Jupiter.FunctionalTests.References
{
	/// <summary>
	/// Covers pre-ready and post-ready hydration of Ref partitions selected by DataStore.SpeculativeHydration. The object store is an
	/// in-process fake and the table logs are filesystem backed, so no minio, Redis or Scylla are required.
	/// </summary>

	[TestClass]
	[DoNotParallelize]
	public class DataStoreStartupHydrationTests : FunctionalTestBase
	{
		private const string OptedInNamespaceName = "test-namespace-datastore-speculative-hydration";
		private const string ControlNamespaceName = "test-namespace-datastore-lazy-hydration";
		private const string NoPolicyNamespaceName = "test-namespace-datastore-no-policy";
		private const string TestBucket = "bucket";
		private const string CidPrefix = "ab";

		private static readonly NamespaceId s_optedInNamespace = new NamespaceId(OptedInNamespaceName);
		private static readonly NamespaceId s_controlNamespace = new NamespaceId(ControlNamespaceName);
		private static readonly NamespaceId s_noPolicyNamespace = new NamespaceId(NoPolicyNamespaceName);

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task OptedInNamespaceIsHydratedByTheRemotePassAsync(bool block)
		{
			InMemoryDataStoreObjectStore objectStore = new InMemoryDataStoreObjectStore();
			SeedRefPrefix(objectStore, s_optedInNamespace, TestBucket);
			SeedRefPrefix(objectStore, s_controlNamespace, TestBucket);
			// cid is a storage pool rather than a namespace - seed one to catch the namespace policy lookup being applied to it
			SeedPrefix(objectStore, TableType.Cid, new KeyspaceId("default"), CidPrefix);

			IDataStoreTableService tableService = await StartHostAsync(objectStore, NewRootDir(), block: block);

			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_optedInNamespace), TestBucket),
				"a namespace that opts in must have its ref partition hydrated by the startup reconcile");
			Assert.IsFalse(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_controlNamespace), TestBucket),
				"a namespace that does not opt in must still be hydrated lazily on first access");
			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Cid, new KeyspaceId("default"), CidPrefix),
				"cid partitions are always hydrated at startup regardless of any namespace policy");
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task LocalOnlyPrefixIsHydratedByTheLocalPassAsync(bool block)
		{
			// covers the reconcile's second pass, for prefixes that exist only on local disk: one host pulls the segments down,
			// then a second starts over the same root directory with an empty object store
			string rootDir = NewRootDir();

			InMemoryDataStoreObjectStore remoteStore = new InMemoryDataStoreObjectStore();
			SeedRefPrefix(remoteStore, s_optedInNamespace, TestBucket);
			SeedRefPrefix(remoteStore, s_controlNamespace, TestBucket);
			await StartHostAsync(remoteStore, rootDir, block: block);

			InMemoryDataStoreObjectStore emptyStore = new InMemoryDataStoreObjectStore();
			IDataStoreTableService tableService = await StartHostAsync(emptyStore, rootDir, block: block);

			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_optedInNamespace), TestBucket),
				"a prefix that only exists locally must still be hydrated for a namespace that opts in");
			Assert.IsFalse(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_controlNamespace), TestBucket),
				"the local only pass must apply the same per namespace decision as the remote pass");
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task GlobalKillSwitchDisablesSpeculativeHydrationAsync(bool block)
		{
			// The global Ref hydration switch is the intended rollback, and it must not stop blob and cid hydrating.
			InMemoryDataStoreObjectStore objectStore = new InMemoryDataStoreObjectStore();
			SeedRefPrefix(objectStore, s_optedInNamespace, TestBucket);
			SeedPrefix(objectStore, TableType.Cid, new KeyspaceId("default"), CidPrefix);

			IDataStoreTableService tableService = await StartHostAsync(objectStore, NewRootDir(), speculativeHydrationEnabled: false, maxParallelHydrationTasks: -1, block: block);

			Assert.IsFalse(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_optedInNamespace), TestBucket),
				"the global kill switch has to override the per namespace opt-in");
			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Cid, new KeyspaceId("default"), CidPrefix),
				"the kill switch reverts speculative ref hydration only");
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task NamespaceWithoutAnExplicitPolicyDoesNotFailStartupAsync(bool block)
		{
			// Speculative hydration selection is independent of namespace policy, so a keyspace with no explicit policy must not
			// abort host.Start().
			InMemoryDataStoreObjectStore objectStore = new InMemoryDataStoreObjectStore();
			SeedRefPrefix(objectStore, s_noPolicyNamespace, TestBucket);
			SeedRefPrefix(objectStore, s_optedInNamespace, TestBucket);

			IDataStoreTableService tableService = await StartHostAsync(objectStore, NewRootDir(), block: block);

			Assert.IsFalse(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_noPolicyNamespace), TestBucket),
				"a namespace with no opt-in of its own must not be hydrated at startup");
			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_optedInNamespace), TestBucket),
				"the opted in namespace in the same reconcile must still have been hydrated");
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task EveryPrefixIsHydratedWithATightConcurrencyLimitAsync(bool block)
		{
			// many more prefixes than permits: a limiter that leaked a permit would hang startup (this test times out), one
			// that dropped work would leave prefixes cold
			const int PrefixCount = 12;
			InMemoryDataStoreObjectStore objectStore = new InMemoryDataStoreObjectStore();
			for (int i = 0; i < PrefixCount; i++)
			{
				SeedRefPrefix(objectStore, s_optedInNamespace, $"{TestBucket}{i}");
			}

			IDataStoreTableService tableService = await StartHostAsync(objectStore, NewRootDir(), maxParallelHydrationTasks: 2, block: block);

			for (int i = 0; i < PrefixCount; i++)
			{
				Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_optedInNamespace), $"{TestBucket}{i}"),
					$"bucket {i} should have been hydrated even though only 2 hydrations were allowed to run at a time");
			}
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task PostReadyAllHydratesPartitionsOutsideThePreReadyAllowListAsync(bool block)
		{
			InMemoryDataStoreObjectStore objectStore = new();
			SeedRefPrefix(objectStore, s_optedInNamespace, TestBucket);
			SeedRefPrefix(objectStore, s_controlNamespace, TestBucket);

			IDataStoreTableService tableService = await StartHostAsync(objectStore, NewRootDir(), postReadyMode: SpeculativeHydrationMode.All, waitForPostReadyHydration: true, block: block);
			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_controlNamespace), TestBucket),
				"the post-ready All phase should hydrate a bucket outside the pre-ready allow list");
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task AnUnreadablePartitionIsContainedRatherThanFailingStartupAsync(bool block)
		{
			// a hydration that throws must degrade one bucket, not abort host.Start(). the non parseable segment id filename makes
			// replay throw (GetEntriesAsync parses every "*.bulk" name) and is kept zero length so the reconcile does not upload it
			string rootDir = NewAbsoluteRootDir();
			const string BrokenBucket = "broken-bucket";
			const string HealthyBucket = "healthy-bucket";

			InMemoryDataStoreObjectStore objectStore = new InMemoryDataStoreObjectStore();
			SeedRefPrefix(objectStore, s_optedInNamespace, BrokenBucket);
			SeedRefPrefix(objectStore, s_optedInNamespace, HealthyBucket);

			string brokenStateDir = Path.Combine(rootDir, TableType.Ref.ToString(), KeyspaceId.FromNamespace(s_optedInNamespace).ToString(), BrokenBucket);
			Directory.CreateDirectory(brokenStateDir);
			await File.WriteAllBytesAsync(Path.Combine(brokenStateDir, "notavalidsegmentid.bulk"), Array.Empty<byte>());

			// the assertion that matters is that this returns at all rather than throwing out of host.Start()
			IDataStoreTableService tableService = await StartHostAsync(objectStore, rootDir, block: block);

			Assert.IsFalse(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_optedInNamespace), BrokenBucket),
				"the unreadable partition should have been left cold, to be retried on first access");
			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_optedInNamespace), HealthyBucket),
				"one unreadable partition must not stop the other prefixes of the same namespace from being hydrated");
		}

		private static string NewRootDir()
		{
			return $"$(ExecutableLocation)/DataStoreStartupHydrationTests/{Guid.NewGuid():N}";
		}

		/// <summary>
		/// A root directory the test itself can write into before the host starts. PathUtil.ResolvePath only substitutes
		/// $(ExecutableLocation) and %ENV% tokens, so an absolute path is passed through to the table logs unchanged.
		/// </summary>
		private static string NewAbsoluteRootDir()
		{
			return Path.Combine(Path.GetTempPath(), "DataStoreStartupHydrationTests", Guid.NewGuid().ToString("N"));
		}

		[TestMethod]
		public async Task BlockShutdownAndCompactRollbackReadTheSameDurableLogsAsync()
		{
			string root = NewAbsoluteRootDir();
			InMemoryDataStoreObjectStore remote = new();
			KeyspaceId keyspace = KeyspaceId.FromNamespace(s_optedInNamespace);
			DataStorePartitionKey key = new(new byte[20]);
			byte[] payload = { 1, 2, 3 };
			BlobId hash = BlobId.FromBlob(payload);
			Dictionary<TableType, byte[]> records = new()
			{
				[TableType.Ref] = DataStoreRefRecord.Serialize(new DataStoreRefRecord(hash, payload)),
				[TableType.Blob] = DataStoreBlobRecord.Serialize(new DataStoreBlobRecord(hash.AsIoHash(), 3, 3)),
				[TableType.Cid] = DataStoreCidRecord.Serialize(new DataStoreCidRecord(hash)),
			};
			try
			{
				await StartHostAsync(remote, root, block: true);
				// Append through the shipping filesystem log, then let normal host shutdown flush/upload it.
				foreach ((TableType type, byte[] record) in records)
				{
					await _lastHost!.Services.GetRequiredService<IDataStoreTableLogService>()
						.GetLogFor(keyspace, type, TestBucket).InsertAsync(key, record);
				}
				await CleanupHostsAsync();
				Dictionary<string, string> before = HashLogs(root);
				Assert.AreEqual(3, before.Count);
				foreach (bool block in new[] { true, false, true })
				{
					DataStoreTableService tables = (DataStoreTableService)await StartHostAsync(remote, root, block: block);
					await VerifyAsync(tables.GetLocalTableByType<DataStoreRefRecord>(), keyspace, key, records[TableType.Ref], block);
					await VerifyAsync(tables.GetLocalTableByType<DataStoreBlobRecord>(), keyspace, key, records[TableType.Blob], block);
					await VerifyAsync(tables.GetLocalTableByType<DataStoreCidRecord>(), keyspace, key, records[TableType.Cid], block);
					await CleanupHostsAsync();
					CollectionAssert.AreEquivalent(before.ToArray(), HashLogs(root).ToArray(), "Engine changes must not rewrite durable segments.");
				}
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

		private IHost? _lastHost;

		private static Dictionary<string, string> HashLogs(string root) => Directory.GetFiles(root, "*.bulk", SearchOption.AllDirectories)
			.ToDictionary(path => Path.GetRelativePath(root, path), path => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path))));

		private static async Task VerifyAsync<T>(DataStoreTable<T> table, KeyspaceId keyspace, DataStorePartitionKey key, byte[] payload, bool block)
			where T : struct, IDataStoreTableObject<T>
		{
			int count = 0;
			await foreach ((DataStorePartitionKey actualKey, DataStorePartitionValue value) in table.EnumerateRecordsAsync(keyspace, TestBucket, default))
			{
				Assert.AreEqual(key, actualKey);
				CollectionAssert.AreEqual(payload, value.GetFirstRow());
				Assert.IsTrue(value.IsFinalized);
				count++;
			}
			Assert.AreEqual(1, count);
			System.Reflection.BindingFlags flags = System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic;
			Task partitionTask = (Task)table.GetType().GetMethod("GetPartitionForPrefixAsync", flags)!
				.Invoke(table, new object[] { keyspace, TestBucket, System.Threading.CancellationToken.None })!;
			await partitionTask;
			object partition = partitionTask.GetType().GetProperty("Result")!.GetValue(partitionTask)!;
			object store = partition.GetType().GetField("_store", flags)!.GetValue(partition)!;
			Assert.AreEqual(block ? "BlockPartitionStore" : "CompactPartitionStore", store.GetType().Name);
		}

		private static void SeedRefPrefix(InMemoryDataStoreObjectStore objectStore, NamespaceId ns, string bucket)
		{
			// a ref partition's keyspace is the namespace and its prefix is the bucket name, see KeyspaceId.FromNamespace
			SeedPrefix(objectStore, TableType.Ref, KeyspaceId.FromNamespace(ns), bucket);
		}

		private static void SeedPrefix(InMemoryDataStoreObjectStore objectStore, TableType type, KeyspaceId keyspace, string prefix)
		{
			DataStoreSegmentId segmentId = DataStoreSegmentId.NewId();
			objectStore.Seed($"Objects/{type}/{keyspace}/{prefix}/{segmentId}.bulk", DataStoreSegmentTestData.CreateEmptySegmentBytes());
		}

		private async Task<IDataStoreTableService> StartHostAsync(InMemoryDataStoreObjectStore objectStore, string rootDir, bool speculativeHydrationEnabled = true, int maxParallelHydrationTasks = 2,
			SpeculativeHydrationMode postReadyMode = SpeculativeHydrationMode.None, bool waitForPostReadyHydration = false, bool block = false)
		{
			IConfigurationRoot configuration = new ConfigurationBuilder()
				.AddJsonFile("appsettings.Testing.json", true)
				.AddInMemoryCollection(GetSettings(rootDir, speculativeHydrationEnabled, maxParallelHydrationTasks, postReadyMode, block))
				.AddEnvironmentVariables()
				.Build();

			Logger logger = new LoggerConfiguration()
				.ReadFrom.Configuration(configuration)
				.CreateLogger();

			IHost host = TrackHost(new HostBuilder()
				.ConfigureWebHost(webHostBuilder =>
				{
					webHostBuilder.UseTestServer()
						.UseConfiguration(configuration)
						.UseEnvironment("Testing")
						.ConfigureServices(collection => collection.AddSerilog(logger, dispose: true))
						.UseStartup<JupiterStartup>()
						// ConfigureTestServices must be called after UseStartup so this override runs after the startup registrations
						.ConfigureTestServices(services => services.AddSingleton<IDataStoreObjectStore>(objectStore));
				}).Build());

			_lastHost = host;

			// the startup reconcile runs inside here - PollingService.StartAsync awaits OnStartingAsync before returning
			await host.StartAsync();
			if (waitForPostReadyHydration)
			{
				await host.Services.GetRequiredService<DataStoreSpeculativeHydrationService>().PostReadyCompletion;
			}

			return host.Services.GetRequiredService<IDataStoreTableService>();
		}

		private static IEnumerable<KeyValuePair<string, string?>> GetSettings(string rootDir, bool speculativeHydrationEnabled, int maxParallelHydrationTasks, SpeculativeHydrationMode postReadyMode, bool block)
		{
			return new[]
			{
				new KeyValuePair<string, string?>("UnrealCloudDDC:DataStoreImplementation", UnrealCloudDDCSettings.DataStoreImplementations.Filesystem.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReplicationLogWriterImplementation", UnrealCloudDDCSettings.ReplicationLogWriterImplementations.Memory.ToString()),
				new KeyValuePair<string, string?>("DataStore:Enabled", bool.TrueString),
				new KeyValuePair<string, string?>("DataStore:BlockPartitions:Enabled", block.ToString()),
				new KeyValuePair<string, string?>("DataStore:RootDir", rootDir),
				new KeyValuePair<string, string?>("DataStore:SpeculativeHydration:Enabled", speculativeHydrationEnabled.ToString()),
				new KeyValuePair<string, string?>("DataStore:SpeculativeHydration:PreReady:Mode", SpeculativeHydrationMode.AllowList.ToString()),
				new KeyValuePair<string, string?>("DataStore:SpeculativeHydration:PreReady:AllowList:0:Namespace", OptedInNamespaceName),
				new KeyValuePair<string, string?>("DataStore:SpeculativeHydration:PreReady:AllowList:0:Bucket", "*"),
				new KeyValuePair<string, string?>("DataStore:SpeculativeHydration:PostReady:Mode", postReadyMode.ToString()),
				// keep the startup wave bounded so the limiter is on the exercised path rather than trivially wide open
				new KeyValuePair<string, string?>("DataStore:SpeculativeHydration:PreReady:MaxConcurrency", maxParallelHydrationTasks.ToString(CultureInfo.InvariantCulture)),
				new KeyValuePair<string, string?>("DataStore:SpeculativeHydration:PostReady:MaxConcurrency", maxParallelHydrationTasks.ToString(CultureInfo.InvariantCulture)),
				new KeyValuePair<string, string?>("Redis:Enabled", bool.FalseString),
				new KeyValuePair<string, string?>("CacheRef:Enabled", bool.FalseString), // we do not want memory caching with datastore backends
			};
		}
	}
}
