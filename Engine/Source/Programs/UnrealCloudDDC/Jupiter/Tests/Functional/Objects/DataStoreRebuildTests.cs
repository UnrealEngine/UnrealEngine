// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Net.Mime;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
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
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Serilog;
using Logger = Serilog.Core.Logger;

namespace Jupiter.FunctionalTests.References
{
	/// <summary>
	/// Covers the post-GC partition rebuild. Log GC deletes whole segments once they age out, so the resident state has
	/// to drop any record whose only copy lived in a collected segment. That fixup must never take the partition out of
	/// the hydrated state (which used to block every concurrent request on the full re-read) and must never lose a
	/// write that landed while the rebuild was reading the log.
	///
	/// Collection no longer runs that rebuild itself - it records that the partition owes one and the scheduled pass
	/// runs it, which is why most of these drive both halves through <see cref="CollectAndRebuildAsync"/>. The two
	/// tests either side of that helper are the ones that pin the split itself.
	/// </summary>
	[TestClass]
	[DoNotParallelize]
	public class DataStoreRebuildTests : FunctionalTestBase
	{
		protected virtual bool BlockEnabled => false;
		protected virtual bool PagePayloads => false;
		protected TestServer Server => _server!;
		private const string TestNamespaceName = "test-namespace-datastore-rebuild";
		private const string TestBucket = "bucket";
		private static readonly NamespaceId s_testNamespace = new NamespaceId(TestNamespaceName);

		private TestServer? _server;
		private HttpClient? _httpClient;
		private string _rootDir = "";

		private static KeyspaceId Keyspace => KeyspaceId.FromNamespace(s_testNamespace);

		[TestInitialize]
		public async Task SetupAsync()
		{
			// A literal root (rather than the $(ExecutableLocation) token the other DataStore tests use) so the test
			// can locate and age individual segment files on disk.
			_rootDir = Path.Combine(Path.GetTempPath(), "jupiter-datastore-rebuild", CbObjectId.NewObjectId().ToString());

			IConfigurationRoot configuration = new ConfigurationBuilder()
				.AddJsonFile("appsettings.Testing.json", true)
				.AddInMemoryCollection(GetSettings())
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
						.ConfigureTestServices(services => services.AddSingleton<IDataStoreObjectStore>(new InMemoryDataStoreObjectStore()));
				}).Build());

			await host.StartAsync();
			_server = host.GetTestServer();
			_httpClient = _server.CreateClient();
		}

		[TestCleanup]
		public void Cleanup()
		{
			// a leaked hook would fire inside an unrelated test's rebuild
			DataStoreRebuildTestHooks.BeforeSwapAsync = null;
			DataStoreRebuildTestHooks.DeferredSegmentReplayed = null;
			string spoolDirectory = PartitionReplaySpool.GetDirectory(Path.Combine(_rootDir, "temp-payloads"));
			if (Directory.Exists(spoolDirectory))
			{
				Assert.AreEqual(0, Directory.GetFiles(spoolDirectory).Length, "rebuild leaked a spool");
			}
		}

		/// <summary>
		/// A segment announcement that lands while a rebuild of the same partition is in flight must be held back and
		/// replayed once the rebuild has published - never applied inline, because during a rebuild every write to the
		/// partition goes through the swap lock, and never dropped, because a segment another pod flushed after the
		/// rebuild started reading is not in what the rebuild enumerated.
		/// </summary>
		[TestMethod]
		public async Task SegmentAnnouncedDuringRebuildIsDeferredThenReplayedAsync()
		{
			RefId surviving = RefId.FromName("survivesTheDeferral");
			const string SurvivingContents = "still here after the deferred replay";

			await SubmitReferenceAsync(RefId.FromName("agingRecord"), "collected");
			await FlushLogAsync();
			await SubmitReferenceAsync(surviving, SurvivingContents);
			await FlushLogAsync();

			IDataStoreTableService tableService = _server!.Services.GetRequiredService<IDataStoreTableService>();
			IDataStoreTableLogService logService = _server!.Services.GetRequiredService<IDataStoreTableLogService>();
			Assert.AreEqual(1, AgeOutOldestSegments(1), "expected the oldest segment to age out");

			List<DataStoreSegmentId> replayed = new List<DataStoreSegmentId>();
			DataStoreRebuildTestHooks.DeferredSegmentReplayed = id => replayed.Add(id);

			DataStoreSegmentId announced = ((FilesystemDataStoreTableLog)logService.GetLogFor(Keyspace, TableType.Ref, TestBucket)).SegmentId;
			bool replayedInsideTheRebuild = false;
			DataStoreRebuildTestHooks.BeforeSwapAsync = async () =>
			{
				// one shot, so the replay this schedules cannot re-enter the hook
				DataStoreRebuildTestHooks.BeforeSwapAsync = null;
				// the announce path, entered while the rebuild still holds its dirty-key tracking open
				await tableService.IncrementallyHydratePrefixAsync(TableType.Ref, Keyspace, TestBucket, announced, CancellationToken.None);
				replayedInsideTheRebuild = replayed.Count != 0;
			};

			await CollectAndRebuildAsync();

			Assert.IsNull(DataStoreRebuildTestHooks.BeforeSwapAsync, "the rebuild should have run and invoked the hook");
			Assert.IsFalse(replayedInsideTheRebuild, "the announcement must not be replayed while the rebuild holds the swap lock");
			Assert.AreEqual(1, replayed.Count, "the deferred announcement should be replayed exactly once after the rebuild");
			Assert.AreEqual(announced, replayed[0], "the replay should cover the segment that was announced");
			await VerifyReferenceAsync(surviving, SurvivingContents);
		}

		private IEnumerable<KeyValuePair<string, string?>> GetSettings()
		{
			return new[]
			{
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReferencesDbImplementation", UnrealCloudDDCSettings.ReferencesDbImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ContentIdStoreImplementation", UnrealCloudDDCSettings.ContentIdStoreImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:BlobIndexImplementation", UnrealCloudDDCSettings.BlobIndexImplementations.DataStore.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:ReplicationLogWriterImplementation", UnrealCloudDDCSettings.ReplicationLogWriterImplementations.Memory.ToString()),
				new KeyValuePair<string, string?>("UnrealCloudDDC:StorageImplementations:0", UnrealCloudDDCSettings.StorageBackendImplementations.Memory.ToString()),
				// Filesystem-backed DataStore with the default (Disabled) event source means this test needs no Redis.
				new KeyValuePair<string, string?>("UnrealCloudDDC:DataStoreImplementation", UnrealCloudDDCSettings.DataStoreImplementations.Filesystem.ToString()),
				new KeyValuePair<string, string?>("DataStore:RootDir", _rootDir),
				new KeyValuePair<string, string?>("DataStore:Enabled", bool.TrueString),
				// The rebuild service is a real hosted service in this host, so pin it to a schedule that never occurs.
				// Otherwise a run that happened to land in its window would rebuild underneath these tests, which drive
				// collection and rebuild explicitly.
				new KeyValuePair<string, string?>("DataStore:RebuildCron", "0 0 30 2 *"),
				new KeyValuePair<string, string?>("DataStore:DehydrationEnabled", bool.TrueString),
				// Exercise both packed engines through their production settings and factory.
				new KeyValuePair<string, string?>("DataStore:CompactPartitionsEnabled", bool.TrueString),
				new KeyValuePair<string, string?>("DataStore:BlockPartitions:Enabled", BlockEnabled.ToString()),
				new KeyValuePair<string, string?>("DataStore:BlockPartitions:PayloadPaging:Enabled", PagePayloads.ToString()),
				new KeyValuePair<string, string?>("DataStore:BlockPartitions:PayloadPaging:RootDir", Path.Combine(_rootDir, "block-page-cache")),
				new KeyValuePair<string, string?>("PayloadBuffering:FilesystemTempPayloadRoot", Path.Combine(_rootDir, "temp-payloads")),
				new KeyValuePair<string, string?>("DataStore:DiskBackedRebuild:MaxSpoolBytes", "67108864"),
				new KeyValuePair<string, string?>("DataStore:DiskBackedRebuild:MaxConcurrentSpoolBytes", "134217728"),
				new KeyValuePair<string, string?>("S3:BucketName", $"tests-{TestNamespaceName}"),
				new KeyValuePair<string, string?>("S3:SiteBucketsPerStoragePool:default:test", $"tests-{TestNamespaceName}"),
				new KeyValuePair<string, string?>("CacheRef:Enabled", bool.FalseString), // we do not want memory caching with datastore backends
			};
		}

		/// <summary>
		/// Log GC must not pull a partition that was not resident back into memory. Before the fix the GC poll
		/// materialized and fully hydrated every Ref prefix whose segments aged out, defeating lazy hydration.
		/// </summary>
		[TestMethod]
		public async Task GarbageCollectionDoesNotHydrateDehydratedPartitionAsync()
		{
			await SubmitReferenceAsync(RefId.FromName("coldOne"), "first");
			await FlushLogAsync();
			await SubmitReferenceAsync(RefId.FromName("coldTwo"), "second");
			await FlushLogAsync();

			IDataStoreTableService tableService = _server!.Services.GetRequiredService<IDataStoreTableService>();

			// evict so nothing is resident and no hydration has been started
			await Task.Delay(100);
			bool dehydrated = await tableService.DehydratePrefixIfIdleAsync(TableType.Ref, Keyspace, TestBucket, TimeSpan.FromMilliseconds(1.0), CancellationToken.None);
			Assert.IsTrue(dehydrated, "an idle partition should be dehydrated");
			Assert.IsFalse(tableService.IsPrefixHydrated(TableType.Ref, Keyspace, TestBucket));

			// age a segment so GC actually collects something and reports that it did
			Assert.AreEqual(1, AgeOutOldestSegments(1), "expected a closed segment to age out");
			await tableService.RunGarbageCollectionAsync(TableType.Ref, Keyspace, TestBucket, CancellationToken.None);

			Assert.IsFalse(tableService.IsPrefixHydrated(TableType.Ref, Keyspace, TestBucket),
				"garbage collection must not hydrate a partition that was not resident");
		}

		/// <summary>
		/// A resident partition stays hydrated for the whole rebuild, so no request ever blocks on it, and the records
		/// held in surviving segments remain readable.
		/// </summary>
		[TestMethod]
		public async Task RebuildKeepsPartitionHydratedAndPreservesSurvivingRecordsAsync()
		{
			RefId aging = RefId.FromName("agingRecord");
			RefId surviving = RefId.FromName("survivingRecord");
			const string SurvivingContents = "this record lives in a segment that is not collected";

			await SubmitReferenceAsync(aging, "this record only exists in the collected segment");
			await FlushLogAsync();
			await SubmitReferenceAsync(surviving, SurvivingContents);
			await FlushLogAsync();

			IDataStoreTableService tableService = _server!.Services.GetRequiredService<IDataStoreTableService>();
			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, Keyspace, TestBucket), "partition should be resident after the writes");

			Assert.AreEqual(1, AgeOutOldestSegments(1), "expected the oldest segment to age out");
			await CollectAndRebuildAsync();

			Assert.IsTrue(tableService.IsPrefixHydrated(TableType.Ref, Keyspace, TestBucket),
				"the partition must never leave the hydrated state during a rebuild");
			await VerifyReferenceAsync(surviving, SurvivingContents);
		}

		/// <summary>
		/// The write window the dirty-key tracking exists for. The rebuild reads the log into a shadow store, so a
		/// write that lands after that read cannot be in it - the segment file list is snapshotted once up front and
		/// the open segment is skipped. Without the reconcile pass the swap would silently revert such a write.
		/// </summary>
		[TestMethod]
		public async Task WritesDuringRebuildSurviveTheSwapAsync()
		{
			RefId updated = RefId.FromName("updatedDuringRebuild");
			RefId created = RefId.FromName("createdDuringRebuild");
			const string StaleContents = "the value the rebuild reads out of the log";
			const string UpdatedContents = "the newer value written while the rebuild was running";
			const string CreatedContents = "a record that did not exist when the rebuild started";

			await SubmitReferenceAsync(updated, StaleContents);
			await FlushLogAsync();
			await SubmitReferenceAsync(RefId.FromName("agingRecord"), "collected");
			await FlushLogAsync();

			IDataStoreTableService tableService = _server!.Services.GetRequiredService<IDataStoreTableService>();
			Assert.AreEqual(1, AgeOutOldestSegments(1), "expected the oldest segment to age out");

			DataStoreRebuildTestHooks.BeforeSwapAsync = async () =>
			{
				// one shot: these writes themselves trigger no further rebuild, but do not re-enter regardless
				DataStoreRebuildTestHooks.BeforeSwapAsync = null;
				await SubmitReferenceAsync(updated, UpdatedContents);
				await SubmitReferenceAsync(created, CreatedContents);
			};

			await CollectAndRebuildAsync();

			Assert.IsNull(DataStoreRebuildTestHooks.BeforeSwapAsync, "the rebuild should have run and invoked the hook");

			// Without the dirty-key reconcile the swap publishes the shadow built purely from the log, reverting this
			// to StaleContents and dropping `created` entirely.
			await VerifyReferenceAsync(updated, UpdatedContents);
			await VerifyReferenceAsync(created, CreatedContents);
		}

		/// <summary>
		/// A rebuild must leave exactly the state a cold hydration of the same log would produce - nothing extra held
		/// over from the old store, nothing dropped.
		/// </summary>
		[TestMethod]
		public async Task RebuiltStateMatchesFreshHydrationAsync()
		{
			RefId[] keys =
			{
				RefId.FromName("recordOne"),
				RefId.FromName("recordTwo"),
				RefId.FromName("recordThree"),
			};

			await SubmitReferenceAsync(RefId.FromName("agingRecord"), "collected");
			await FlushLogAsync();
			foreach (RefId key in keys)
			{
				await SubmitReferenceAsync(key, $"contents of {key}");
			}
			await FlushLogAsync();

			IDataStoreTableService tableService = _server!.Services.GetRequiredService<IDataStoreTableService>();
			Assert.AreEqual(1, AgeOutOldestSegments(1), "expected the oldest segment to age out");
			await CollectAndRebuildAsync();

			HashSet<RefId> afterRebuild = await ReadPresentKeysAsync(keys);

			// force a cold hydration of the same log and compare
			await Task.Delay(100);
			Assert.IsTrue(await tableService.DehydratePrefixIfIdleAsync(TableType.Ref, Keyspace, TestBucket, TimeSpan.FromMilliseconds(1.0), CancellationToken.None));
			HashSet<RefId> afterFreshHydration = await ReadPresentKeysAsync(keys);

			CollectionAssert.AreEquivalent(afterRebuild.ToList(), afterFreshHydration.ToList(),
				"the rebuilt partition should hold exactly what a fresh hydration of the same log holds");
			Assert.AreEqual(keys.Length, afterRebuild.Count, "every record in a surviving segment should still be present");
		}

		/// <summary>
		/// Collection deletes the segments and records that the partition owes a rebuild; the replay itself waits for the
		/// scheduled pass. The trigger is binary - one expired segment out of thousands used to cost the same full log
		/// replay a thousand would - so this split is the whole point of the change.
		/// </summary>
		[TestMethod]
		public async Task GarbageCollectionDefersTheRebuildToTheScheduledPassAsync()
		{
			RefId surviving = RefId.FromName("survivingRecord");
			const string SurvivingContents = "this record lives in a segment that is not collected";

			await SubmitReferenceAsync(RefId.FromName("agingRecord"), "collected");
			await FlushLogAsync();
			await SubmitReferenceAsync(surviving, SurvivingContents);
			await FlushLogAsync();

			IDataStoreTableService tableService = _server!.Services.GetRequiredService<IDataStoreTableService>();
			Assert.AreEqual(1, AgeOutOldestSegments(1), "expected the oldest segment to age out");

			bool rebuildRan = false;
			DataStoreRebuildTestHooks.BeforeSwapAsync = () =>
			{
				rebuildRan = true;
				return Task.CompletedTask;
			};

			await tableService.RunGarbageCollectionAsync(TableType.Ref, Keyspace, TestBucket, CancellationToken.None);

			Assert.IsFalse(rebuildRan, "collection must not replay the log itself any more, that is what made a partition rebuild every fifteen minutes");

			PendingRebuild pending = tableService.GetPendingRebuilds().Single();
			Assert.AreEqual(TableType.Ref, pending.Type);
			Assert.AreEqual(TestBucket, pending.Prefix);
			Assert.AreEqual(1, pending.Segments, "the collected segment count is what the pass and the gauges both read");

			Assert.IsTrue(await tableService.RebuildPrefixIfPendingAsync(TableType.Ref, Keyspace, TestBucket, CancellationToken.None));
			Assert.IsTrue(rebuildRan, "the scheduled pass is what has to run the replay");
			Assert.IsFalse(tableService.GetPendingRebuilds().Any(), "a published rebuild retires the count it ran for");

			// nothing collected since, so there is nothing owed and no second replay
			Assert.IsFalse(await tableService.RebuildPrefixIfPendingAsync(TableType.Ref, Keyspace, TestBucket, CancellationToken.None));
			await VerifyReferenceAsync(surviving, SurvivingContents);
		}

		/// <summary>
		/// The kill switch has to be a complete revert, not a partial one: with it off the same rebuild runs, just on the
		/// collection pass again, and nothing is left pending afterwards.
		/// </summary>
		[TestMethod]
		public async Task TurningOffTheDeferralRebuildsOnTheCollectionPassAsync()
		{
			await SubmitReferenceAsync(RefId.FromName("agingRecord"), "collected");
			await FlushLogAsync();
			await SubmitReferenceAsync(RefId.FromName("survivingRecord"), "survives");
			await FlushLogAsync();

			IDataStoreTableService tableService = _server!.Services.GetRequiredService<IDataStoreTableService>();
			_server!.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue.DeferRebuildToSchedule = false;

			Assert.AreEqual(1, AgeOutOldestSegments(1), "expected the oldest segment to age out");

			bool rebuildRan = false;
			DataStoreRebuildTestHooks.BeforeSwapAsync = () =>
			{
				rebuildRan = true;
				return Task.CompletedTask;
			};

			await tableService.RunGarbageCollectionAsync(TableType.Ref, Keyspace, TestBucket, CancellationToken.None);

			Assert.IsTrue(rebuildRan, "with the deferral off, collection has to replay the log the way it used to");
			Assert.IsFalse(tableService.GetPendingRebuilds().Any(), "nothing should be left owing once the rebuild ran inline");
		}

		/// <summary>
		/// Only one rebuild runs per partition at a time. The replay uses a single field as both its dirty key set and
		/// its "in flight" flag, so a second overlapping rebuild orphans the first's tracking and then dereferences the
		/// field after the first has nulled it. There are two drivers that can reach it - the scheduled pass, and the
		/// collection poll when the deferral is switched off - so this arrives from inside a rebuild and must be refused.
		/// </summary>
		[TestMethod]
		public async Task ASecondRebuildIsRefusedWhileOneIsInFlightAsync()
		{
			RefId surviving = RefId.FromName("survivingRecord");
			const string SurvivingContents = "still here after the refused second rebuild";

			await SubmitReferenceAsync(RefId.FromName("agingRecord"), "collected");
			await FlushLogAsync();
			await SubmitReferenceAsync(surviving, SurvivingContents);
			await FlushLogAsync();

			IDataStoreTableService tableService = _server!.Services.GetRequiredService<IDataStoreTableService>();
			Assert.AreEqual(1, AgeOutOldestSegments(1), "expected the oldest segment to age out");
			await tableService.RunGarbageCollectionAsync(TableType.Ref, Keyspace, TestBucket, CancellationToken.None);

			bool? secondRebuildRan = null;
			DataStoreRebuildTestHooks.BeforeSwapAsync = async () =>
			{
				// one shot, so the refused call cannot re-enter the hook
				DataStoreRebuildTestHooks.BeforeSwapAsync = null;
				// the second driver, arriving while the first rebuild still holds its dirty key tracking open
				secondRebuildRan = await tableService.RebuildPrefixIfPendingAsync(TableType.Ref, Keyspace, TestBucket, CancellationToken.None);
			};

			Assert.IsTrue(await tableService.RebuildPrefixIfPendingAsync(TableType.Ref, Keyspace, TestBucket, CancellationToken.None));

			Assert.IsNotNull(secondRebuildRan, "the hook never ran, so nothing was actually tested");
			Assert.IsFalse(secondRebuildRan!.Value, "a rebuild arriving while one is in flight has to be refused rather than run concurrently");
			await VerifyReferenceAsync(surviving, SurvivingContents);
		}

		/// <summary>
		/// Both halves of what used to be one call: collect the expired segments, then run the rebuild the scheduled pass
		/// would have run for them.
		/// </summary>
		private async Task CollectAndRebuildAsync()
		{
			IDataStoreTableService tableService = _server!.Services.GetRequiredService<IDataStoreTableService>();
			await tableService.RunGarbageCollectionAsync(TableType.Ref, Keyspace, TestBucket, CancellationToken.None);
			await tableService.RebuildPrefixIfPendingAsync(TableType.Ref, Keyspace, TestBucket, CancellationToken.None);
		}

		/// <summary>Which of <paramref name="keys"/> are currently readable.</summary>
		private async Task<HashSet<RefId>> ReadPresentKeysAsync(IEnumerable<RefId> keys)
		{
			HashSet<RefId> present = new HashSet<RefId>();
			foreach (RefId key in keys)
			{
				HttpResponseMessage response = await _httpClient!.GetAsync(new Uri($"api/v1/refs/{TestNamespaceName}/{TestBucket}/{key}.raw", UriKind.Relative));
				if (response.StatusCode == HttpStatusCode.OK)
				{
					present.Add(key);
					continue;
				}

				if (response.StatusCode != HttpStatusCode.NotFound)
				{
					throw new Exception("Unknown error when determining if key was present");
				}
			}

			return present;
		}

		/// <summary>
		/// Closes the current segment so its entries become readable by a rebuild's enumeration - which deliberately
		/// skips the segment still open for writing.
		/// </summary>
		protected async Task FlushLogAsync()
		{
			IDataStoreTableLogService logService = _server!.Services.GetRequiredService<IDataStoreTableLogService>();
			await logService.GetLogFor(Keyspace, TableType.Ref, TestBucket).FlushAsync();
		}

		/// <summary>
		/// Backdates the <paramref name="count"/> oldest closed segments past the GC cutoff so the next collection
		/// deletes them (and therefore reports that it collected something).
		/// </summary>
		private int AgeOutOldestSegments(int count)
		{
			IDataStoreTableLogService logService = _server!.Services.GetRequiredService<IDataStoreTableLogService>();
			FilesystemDataStoreTableLog log = (FilesystemDataStoreTableLog)logService.GetLogFor(Keyspace, TableType.Ref, TestBucket);
			DirectoryInfo stateDirectory = log.GetStateDirectory();

			Assert.IsTrue(stateDirectory.Exists, $"expected segment directory {stateDirectory.FullName} to exist");

			FileInfo[] segments = stateDirectory.EnumerateFiles("*.bulk").OrderBy(f => f.Name, StringComparer.Ordinal).ToArray();
			DateTime aged = DateTime.UtcNow.AddDays(-365);

			int agedCount = 0;
			foreach (FileInfo segment in segments.Take(count))
			{
				segment.LastWriteTimeUtc = aged;
				agedCount++;
			}

			return agedCount;
		}

		protected async Task SubmitReferenceAsync(RefId key, string objectContents)
		{
			byte[] data = Encoding.ASCII.GetBytes(objectContents);
			BlobId objectHash = BlobId.FromBlob(data);

			using HttpContent requestContent = new ByteArrayContent(data);
			requestContent.Headers.ContentType = new MediaTypeHeaderValue(MediaTypeNames.Application.Octet);
			requestContent.Headers.Add(CommonHeaders.HashHeaderName, objectHash.ToString());

			HttpResponseMessage result = await _httpClient!.PutAsync(new Uri($"api/v1/refs/{TestNamespaceName}/{TestBucket}/{key}", UriKind.Relative), requestContent);
			await result.EnsureSuccessStatusCodeWithMessageAsync();
		}

		protected async Task VerifyReferenceAsync(RefId key, string objectContents)
		{
			byte[] data = Encoding.ASCII.GetBytes(objectContents);
			BlobId objectHash = BlobId.FromBlob(data);

			HttpResponseMessage getResponse = await _httpClient!.GetAsync(new Uri($"api/v1/refs/{TestNamespaceName}/{TestBucket}/{key}.raw", UriKind.Relative));
			await getResponse.EnsureSuccessStatusCodeWithMessageAsync();
			await using MemoryStream ms = new MemoryStream();
			await getResponse.Content.CopyToAsync(ms);

			byte[] roundTrippedBuffer = ms.ToArray();
			Assert.AreEqual(objectContents, Encoding.ASCII.GetString(roundTrippedBuffer));
			Assert.AreEqual(objectHash, BlobId.FromBlob(roundTrippedBuffer));
		}
	}
}
