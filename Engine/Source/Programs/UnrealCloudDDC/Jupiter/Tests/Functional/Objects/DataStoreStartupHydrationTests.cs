// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Threading.Tasks;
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
		public async Task OptedInNamespaceIsHydratedByTheRemotePassAsync()
		{
			InMemoryDataStoreObjectStore objectStore = new InMemoryDataStoreObjectStore();
			SeedRefPrefix(objectStore, s_optedInNamespace, TestBucket);
			SeedRefPrefix(objectStore, s_controlNamespace, TestBucket);
			// cid is a storage pool rather than a namespace - seed one to catch the namespace policy lookup being applied to it
			SeedPrefix(objectStore, TableType.Cid, new KeyspaceId("default"), CidPrefix);

			IDataStoreTableService tableService = await StartHostAsync(objectStore, NewRootDir());

			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_optedInNamespace), TestBucket),
				"a namespace that opts in must have its ref partition hydrated by the startup reconcile");
			Assert.IsFalse(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_controlNamespace), TestBucket),
				"a namespace that does not opt in must still be hydrated lazily on first access");
			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Cid, new KeyspaceId("default"), CidPrefix),
				"cid partitions are always hydrated at startup regardless of any namespace policy");
		}

		[TestMethod]
		public async Task LocalOnlyPrefixIsHydratedByTheLocalPassAsync()
		{
			// covers the reconcile's second pass, for prefixes that exist only on local disk: one host pulls the segments down,
			// then a second starts over the same root directory with an empty object store
			string rootDir = NewRootDir();

			InMemoryDataStoreObjectStore remoteStore = new InMemoryDataStoreObjectStore();
			SeedRefPrefix(remoteStore, s_optedInNamespace, TestBucket);
			SeedRefPrefix(remoteStore, s_controlNamespace, TestBucket);
			await StartHostAsync(remoteStore, rootDir);

			InMemoryDataStoreObjectStore emptyStore = new InMemoryDataStoreObjectStore();
			IDataStoreTableService tableService = await StartHostAsync(emptyStore, rootDir);

			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_optedInNamespace), TestBucket),
				"a prefix that only exists locally must still be hydrated for a namespace that opts in");
			Assert.IsFalse(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_controlNamespace), TestBucket),
				"the local only pass must apply the same per namespace decision as the remote pass");
		}

		[TestMethod]
		public async Task GlobalKillSwitchDisablesSpeculativeHydrationAsync()
		{
			// The global Ref hydration switch is the intended rollback, and it must not stop blob and cid hydrating.
			InMemoryDataStoreObjectStore objectStore = new InMemoryDataStoreObjectStore();
			SeedRefPrefix(objectStore, s_optedInNamespace, TestBucket);
			SeedPrefix(objectStore, TableType.Cid, new KeyspaceId("default"), CidPrefix);

			IDataStoreTableService tableService = await StartHostAsync(objectStore, NewRootDir(), speculativeHydrationEnabled: false, maxParallelHydrationTasks: -1);

			Assert.IsFalse(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_optedInNamespace), TestBucket),
				"the global kill switch has to override the per namespace opt-in");
			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Cid, new KeyspaceId("default"), CidPrefix),
				"the kill switch reverts speculative ref hydration only");
		}

		[TestMethod]
		public async Task NamespaceWithoutAnExplicitPolicyDoesNotFailStartupAsync()
		{
			// Speculative hydration selection is independent of namespace policy, so a keyspace with no explicit policy must not
			// abort host.Start().
			InMemoryDataStoreObjectStore objectStore = new InMemoryDataStoreObjectStore();
			SeedRefPrefix(objectStore, s_noPolicyNamespace, TestBucket);
			SeedRefPrefix(objectStore, s_optedInNamespace, TestBucket);

			IDataStoreTableService tableService = await StartHostAsync(objectStore, NewRootDir());

			Assert.IsFalse(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_noPolicyNamespace), TestBucket),
				"a namespace with no opt-in of its own must not be hydrated at startup");
			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_optedInNamespace), TestBucket),
				"the opted in namespace in the same reconcile must still have been hydrated");
		}

		[TestMethod]
		public async Task EveryPrefixIsHydratedWithATightConcurrencyLimitAsync()
		{
			// many more prefixes than permits: a limiter that leaked a permit would hang startup (this test times out), one
			// that dropped work would leave prefixes cold
			const int PrefixCount = 12;
			InMemoryDataStoreObjectStore objectStore = new InMemoryDataStoreObjectStore();
			for (int i = 0; i < PrefixCount; i++)
			{
				SeedRefPrefix(objectStore, s_optedInNamespace, $"{TestBucket}{i}");
			}

			IDataStoreTableService tableService = await StartHostAsync(objectStore, NewRootDir(), maxParallelHydrationTasks: 2);

			for (int i = 0; i < PrefixCount; i++)
			{
				Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_optedInNamespace), $"{TestBucket}{i}"),
					$"bucket {i} should have been hydrated even though only 2 hydrations were allowed to run at a time");
			}
		}

		[TestMethod]
		public async Task PostReadyAllHydratesPartitionsOutsideThePreReadyAllowListAsync()
		{
			InMemoryDataStoreObjectStore objectStore = new();
			SeedRefPrefix(objectStore, s_optedInNamespace, TestBucket);
			SeedRefPrefix(objectStore, s_controlNamespace, TestBucket);

			IDataStoreTableService tableService = await StartHostAsync(objectStore, NewRootDir(), postReadyMode: SpeculativeHydrationMode.All, waitForPostReadyHydration: true);
			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, KeyspaceId.FromNamespace(s_controlNamespace), TestBucket),
				"the post-ready All phase should hydrate a bucket outside the pre-ready allow list");
		}

		[TestMethod]
		public async Task AnUnreadablePartitionIsContainedRatherThanFailingStartupAsync()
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
			IDataStoreTableService tableService = await StartHostAsync(objectStore, rootDir);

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
			SpeculativeHydrationMode postReadyMode = SpeculativeHydrationMode.None, bool waitForPostReadyHydration = false)
		{
			IConfigurationRoot configuration = new ConfigurationBuilder()
				.AddJsonFile("appsettings.Testing.json", true)
				.AddInMemoryCollection(GetSettings(rootDir, speculativeHydrationEnabled, maxParallelHydrationTasks, postReadyMode))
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

			// the startup reconcile runs inside here - PollingService.StartAsync awaits OnStartingAsync before returning
			await host.StartAsync();
			if (waitForPostReadyHydration)
			{
				await host.Services.GetRequiredService<DataStoreSpeculativeHydrationService>().PostReadyCompletion;
			}

			return host.Services.GetRequiredService<IDataStoreTableService>();
		}

		private static IEnumerable<KeyValuePair<string, string?>> GetSettings(string rootDir, bool speculativeHydrationEnabled, int maxParallelHydrationTasks, SpeculativeHydrationMode postReadyMode)
		{
			return new[]
			{
				new KeyValuePair<string, string?>("UnrealCloudDDC:DataStoreImplementation", UnrealCloudDDCSettings.DataStoreImplementations.Filesystem.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReplicationLogWriterImplementation", UnrealCloudDDCSettings.ReplicationLogWriterImplementations.Memory.ToString()),
				new KeyValuePair<string, string?>("DataStore:Enabled", bool.TrueString),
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
