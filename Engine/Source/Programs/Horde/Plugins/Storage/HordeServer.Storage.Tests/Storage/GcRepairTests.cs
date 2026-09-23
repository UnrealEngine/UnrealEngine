// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Concurrent;
using EpicGames.Horde.Storage;
using HordeServer.Server;
using HordeServer.Storage;
using Microsoft.Extensions.DependencyInjection;
using MongoDB.Bson;
using MongoDB.Bson.Serialization;
using MongoDB.Driver;
using MongoDB.Driver.Core.Events;
using Moq;
using StackExchange.Redis;

namespace HordeServer.Tests.Storage
{
	[TestClass]
	[DoNotParallelize]
	public sealed class GcRepairTests : GcTestSetup
	{
		static readonly NamespaceId s_secondNamespaceId = new NamespaceId("second");

		[TestMethod]
		public async Task DateInputsResolveToBlobIdsAndExcludeTheGracePeriodAsync()
		{
			Clock.UtcNow = new DateTime(2025, 1, 2, 12, 34, 56, DateTimeKind.Utc).AddMilliseconds(789);
			await SetupRepairAsync();
			GcRepairResolvedRange range = await ResolveAsync(new GcRepairRange
			{
				FromUtc = "2025-01-01T01:00:00+01:00", ToUtc = "2025-01-01T02:00:01+02:00",
			});
			Assert.AreEqual(ObjectId.Parse("677485800000000000000000"), range.StartId);
			Assert.AreEqual(ObjectId.Parse("677485810000000000000000"), range.EndId);
			GcRepairResolvedRange capped = await ResolveAsync(new GcRepairRange { FromUtc = "2025-01-01T00:00:00Z" });
			Assert.AreEqual(ObjectId.Parse("6775df300000000000000000"), capped.EndId);
			await Assert.ThrowsExactlyAsync<GcRepairValidationException>(() => ResolveAsync(new GcRepairRange
			{
				FromBlobId = range.StartId.ToString(), ToBlobId = NextObjectId(capped.EndId).ToString(),
			}));
		}

		[TestMethod]
		public async Task WatermarkCapsTheRangeAndMustBeInitializedAsync()
		{
			Clock.UtcNow = new DateTime(2025, 1, 2, 12, 0, 0, DateTimeKind.Utc);
			await SetupRepairAsync();
			ObjectId watermark = ObjectId.Parse("677485800000000000000005");
			await SetRepairWatermarkAsync(watermark);
			GcRepairRange input = new GcRepairRange { FromUtc = "2025-01-01T00:00:00Z" };
			Assert.AreEqual(watermark, (await ResolveAsync(input)).EndId);
			await Assert.ThrowsExactlyAsync<GcRepairValidationException>(() => ResolveAsync(new GcRepairRange
			{
				FromBlobId = "677485800000000000000001", ToBlobId = NextObjectId(watermark).ToString(),
			}));
			await SetRepairWatermarkAsync(ObjectId.Empty);
			await Assert.ThrowsExactlyAsync<GcRepairValidationException>(() => ResolveAsync(input));
			await SetRepairWatermarkAsync(watermark);
			await RequestGcResetAsync();
			await Assert.ThrowsExactlyAsync<GcRepairValidationException>(() => ResolveAsync(input));
		}

		[TestMethod]
		public async Task ConcurrentCreatesAndStaleWritesCannotReplaceAnActiveRunAsync()
		{
			await SetupRepairAsync();
			StorageService.BlobInfo blob = CreateBlob(FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1)), 1, NamespaceId, "concurrency/blob", 1);
			GcRepairRunDocument?[] results = await Task.WhenAll(TryCreateAsync(), TryCreateAsync());
			Assert.AreEqual(1, results.Count(x => x != null));
			GcRepairRunDocument first = results.Single(x => x != null)!;
			GcRepairRunCollection runs = ServiceProvider.GetRequiredService<GcRepairRunCollection>();
			await StorageService.PauseGcRepairRunAsync(first.RunId, CancellationToken.None);
			Assert.IsFalse(await runs.TryReplaceAsync(first, Clock.UtcNow, CancellationToken.None));
			await Assert.ThrowsExactlyAsync<GcRepairConflictException>(() => CreateRunAsync(GcRepairMode.Report, GcRepairReferenceFilter.None, [blob.Id]));
			GcRepairRunDocument cancelled = await StorageService.CancelGcRepairRunAsync(first.RunId, CancellationToken.None);
			results = await Task.WhenAll(TryCreateAsync(), TryCreateAsync());
			Assert.AreEqual(1, results.Count(x => x != null));
			Assert.IsFalse(await runs.TryReplaceAsync(cancelled, Clock.UtcNow, CancellationToken.None));
			Assert.IsNull(await runs.FindAsync(first.RunId, CancellationToken.None));
			Assert.AreEqual(1L, await runs.Collection.CountDocumentsAsync(FilterDefinition<GcRepairRunDocument>.Empty));

			async Task<GcRepairRunDocument?> TryCreateAsync()
			{
				try
				{
					return await CreateRunAsync(GcRepairMode.Report, GcRepairReferenceFilter.None, [blob.Id]);
				}
				catch (GcRepairConflictException)
				{
					return null;
				}
			}
		}

		[TestMethod]
		[DataRow(false, GcRepairReferenceFilter.None)]
		[DataRow(false, GcRepairReferenceFilter.ImportsAndRefs)]
		[DataRow(true, GcRepairReferenceFilter.None)]
		[DataRow(true, GcRepairReferenceFilter.ImportsAndRefs)]
		public async Task ReportFiltersNamespacesAndReferencesWithoutChangingStorageAsync(bool pathScan, GcRepairReferenceFilter referenceFilter)
		{
			await SetupRepairAsync();
			(IHashedBlobRef named, ObjectId namedId) = await WriteBlobWithMetadataAsync();
			await Store.AddRefAsync(new RefName("repair-root"), named);
			(IHashedBlobRef imported, ObjectId importedId) = await WriteBlobWithMetadataAsync(named);
			ObjectId parentId = (await WriteBlobWithMetadataAsync(imported)).Id;
			StorageService.BlobInfo excluded = CreateBlob(FloorToSecond(Clock.UtcNow), 1, s_secondNamespaceId, "outside/blob", 1);
			await StorageService.BlobCollection.InsertOneAsync(excluded);
			Clock.UtcNow += TimeSpan.FromHours(13);
			await StorageService.PublishGcChecksAsync(NamespaceId, [namedId], CancellationToken.None);
			double score = await GetRequiredCheckScoreAsync(namedId);
			ObjectKey[] objects = ObjectStore.Blobs.Keys.ToArray();
			string metadata = (await StorageService.BlobCollection.Find(FilterDefinition<StorageService.BlobInfo>.Empty).SortBy(x => x.Id).ToListAsync()).ToJson();
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Report, referenceFilter,
				[namedId, importedId, parentId, excluded.Id], [NamespaceId], pathScan ? "gctest/" : null);
			ConcurrentQueue<BsonDocument> commands = new();
			await using StorageService observed = CreateObservedStorageService(commands);
			await observed.TickGcRepairAsync(CancellationToken.None);
			if (pathScan && referenceFilter == GcRepairReferenceFilter.None)
			{
				BsonDocument[] reads = commands.Where(x => x.GetValue("find", "") == "Storage.Blobs").ToArray();
				Assert.AreEqual(2, reads.Length);
				Assert.IsTrue(commands.All(x => x.Contains("find")));
				Assert.IsFalse(commands.Any(x => x.ToJson().Contains("Storage.Refs", StringComparison.Ordinal)));
				foreach (BsonDocument read in reads)
				{
					Assert.AreEqual("ns_1_blob_1", read["hint"].AsString);
					Assert.AreEqual(new BsonDocument("blob", 1), read["sort"]);
					Assert.AreEqual(10, read["limit"].ToInt32());
					Assert.AreEqual(15000, read["maxTimeMS"].ToInt32());
					Assert.IsFalse(read["filter"].ToJson().Contains("_id", StringComparison.Ordinal));
					Assert.IsFalse(read["filter"].ToJson().Contains("imp", StringComparison.Ordinal));
				}
			}
			GcRepairRunDocument run = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Completed, run.Status);
			Assert.AreEqual(pathScan ? 3L : 4L, run.Totals.Examined);
			Assert.AreEqual(pathScan ? 0L : 1L, run.Totals.OutsideNamespaceSelection);
			Assert.AreEqual(3L, run.Totals.Eligible);
			Assert.AreEqual(referenceFilter == GcRepairReferenceFilter.None ? 0L : 1L, run.Totals.NamedRefExcluded);
			Assert.AreEqual(referenceFilter == GcRepairReferenceFilter.None ? 0L : 1L, run.Totals.IncomingImportExcluded);
			Assert.AreEqual(0L, run.Totals.Enqueued);
			Assert.AreEqual(score, await GetRequiredCheckScoreAsync(namedId));
			Assert.IsTrue((await GetCheckSetAsync()).SetEquals([namedId]));
			Assert.IsNotNull(await FindRefDocumentAsync(new RefName("repair-root")));
			CollectionAssert.AreEquivalent(objects, ObjectStore.Blobs.Keys.ToArray());
			Assert.AreEqual(metadata, (await StorageService.BlobCollection.Find(FilterDefinition<StorageService.BlobInfo>.Empty).SortBy(x => x.Id).ToListAsync()).ToJson());
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task RepairUsesGcWorkersAndKeepsBlobsReferencedAfterDiscoveryAsync(bool pathScan)
		{
			await SetupRepairAsync(config => config.Namespaces.Add(new NamespaceConfig { Id = s_secondNamespaceId, Backend = BackendId }));
			(IHashedBlobRef child, ObjectId childId) = await WriteBlobWithMetadataAsync();
			(IHashedBlobRef parent, ObjectId parentId) = await WriteBlobWithMetadataAsync(child);
			(IHashedBlobRef retained, ObjectId retainedId) = await WriteBlobWithMetadataAsync();
			(IHashedBlobRef named, ObjectId namedId) = await WriteBlobWithMetadataAsync();
			await AdvanceGcWatermarkAsync();
			StorageService.BlobInfo outside = new StorageService.BlobInfo(ObjectId.GenerateNewId(Clock.UtcNow), s_secondNamespaceId, new BlobLocator("outside/range")) { Imports = [retainedId], Length = 1 };
			await StorageService.BlobCollection.InsertOneAsync(outside);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Enqueue, pathScan ? GcRepairReferenceFilter.None : GcRepairReferenceFilter.ImportsAndRefs,
				[childId, parentId, retainedId, namedId], pathScan ? [NamespaceId] : null, pathScan ? "gctest/" : null);
			ObjectId watermark = await StorageService.GetGcWatermarkAsync(CancellationToken.None);
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument run = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Completed, run.Status);
			Assert.AreEqual(pathScan ? 0L : 2L, run.Totals.IncomingImportExcluded);
			Assert.AreEqual(pathScan ? 4L : 2L, run.Totals.Enqueued);
			Assert.AreEqual(watermark, await StorageService.GetGcWatermarkAsync(CancellationToken.None));
			await Store.AddRefAsync(new RefName("added-after-repair"), named);
			await TickGcAsync();
			Assert.IsFalse(await BlobExistsAsync(parentId));
			Assert.IsFalse(await BlobExistsAsync(childId));
			Assert.IsFalse(ObjectStore.Blobs.ContainsKey(GetObjectKey(parent)));
			Assert.IsFalse(ObjectStore.Blobs.ContainsKey(GetObjectKey(child)));
			Assert.IsTrue(await BlobExistsAsync(retainedId));
			Assert.IsTrue(ObjectStore.Blobs.ContainsKey(GetObjectKey(retained)));
			Assert.IsTrue(await BlobExistsAsync(namedId));
			Assert.IsTrue(ObjectStore.Blobs.ContainsKey(GetObjectKey(named)));
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task FailedAdmissionPausesAndReplaysUncommittedCandidatesAsync(bool pathScan)
		{
			await SetupRepairAsync();
			DateTime time = FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1));
			StorageService.BlobInfo first = CreateBlob(time, 1, NamespaceId, "retry/first", 11);
			StorageService.BlobInfo second = CreateBlob(time, 2, NamespaceId, "retry/second", 13);
			await StorageService.BlobCollection.InsertManyAsync([first, second]);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Enqueue, GcRepairReferenceFilter.None, [first.Id, second.Id], pathScan ? [NamespaceId] : null, pathScan ? "retry/" : null);
			// Model publication before a lost checkpoint, then fail the next admission using the real Redis script.
			await StorageService.PublishGcChecksAsync(NamespaceId, [first.Id], CancellationToken.None);
			double score = await GetRequiredCheckScoreAsync(first.Id);
			await RedisDatabase.StringSetAsync(StorageService.GetGcRepairTotalAdmissionBucket(), "invalid");
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument paused = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Paused, paused.Status);
			Assert.IsNull(paused.LastCompletedBlobId);
			Assert.IsNull(paused.LastCompletedBlobPath);
			Assert.AreEqual(0L, paused.Totals.Examined);
			Assert.IsNull(await GetCheckScoreAsync(second.Id));
			await RedisDatabase.KeyDeleteAsync(StorageService.GetGcRepairTotalAdmissionBucket());
			await StorageService.ResumeGcRepairRunAsync(created.RunId, CancellationToken.None);
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument completed = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Completed, completed.Status);
			Assert.AreEqual(2L, completed.Totals.Enqueued);
			Assert.AreEqual(24L, completed.Totals.EnqueuedBytes);
			Assert.AreEqual(score, await GetRequiredCheckScoreAsync(first.Id));
			Assert.IsTrue((await GetCheckSetAsync()).SetEquals([first.Id, second.Id]));
		}

		[TestMethod]
		public async Task InvalidGenerationDoesNotConsumeAdmissionBudgetAsync()
		{
			await SetupRepairAsync();
			ObjectId blobId = ObjectId.GenerateNewId();
			RedisKey generationKey = $"storage:{NamespaceId}:gc-score";
			await RedisDatabase.StringSetAsync(generationKey, "invalid");

			await Assert.ThrowsExactlyAsync<RedisServerException>(() => StorageService.AdmitGcRepairCandidatesAsync(
				NamespaceId, [blobId], 10, 1, 1, CancellationToken.None));

			Assert.IsFalse(await RedisDatabase.KeyExistsAsync(StorageService.GetGcRepairTotalAdmissionBucket()));
			Assert.IsNull(await GetCheckScoreAsync(blobId));
			await RedisDatabase.KeyDeleteAsync(generationKey);
			StorageService.GcRepairAdmissionResult result = await StorageService.AdmitGcRepairCandidatesAsync(
				NamespaceId, [blobId], 10, 1, 1, CancellationToken.None);
			Assert.IsFalse(result.Throttled);
			Assert.IsNotNull(await GetCheckScoreAsync(blobId));
		}

		[TestMethod]
		public async Task PauseAndCancelStopPublicationAsync()
		{
			await SetupRepairAsync();
			StorageService.BlobInfo blob = CreateBlob(FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1)), 1, NamespaceId, "control/blob", 1);
			await StorageService.BlobCollection.InsertOneAsync(blob);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Enqueue, GcRepairReferenceFilter.None, [blob.Id]);
			await StorageService.PauseGcRepairRunAsync(created.RunId, CancellationToken.None);
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			Assert.IsNull(await GetCheckScoreAsync(blob.Id));
			await StorageService.ResumeGcRepairRunAsync(created.RunId, CancellationToken.None);
			await StorageService.CancelGcRepairRunAsync(created.RunId, CancellationToken.None);
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			Assert.AreEqual(GcRepairRunStatus.Cancelled, (await GetRunAsync(created.RunId)).Status);
			Assert.IsNull(await GetCheckScoreAsync(blob.Id));
		}

		[TestMethod]
		public async Task CheckpointResumesAcrossServiceRestartAsync()
		{
			await SetupRepairAsync(config =>
			{
				config.Namespaces.Add(new NamespaceConfig { Id = s_secondNamespaceId, Backend = BackendId });
				config.GcRepairDefaults.QueueCeiling = 1;
			});
			DateTime creationTime = FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1.0));
			StorageService.BlobInfo first = CreateBlob(creationTime, 1, NamespaceId, "ready/blob", 11);
			StorageService.BlobInfo second = CreateBlob(creationTime, 2, s_secondNamespaceId, "blocked/blob", 13);
			StorageService.BlobInfo third = CreateBlob(creationTime, 3, NamespaceId, "later/blob", 17);
			await StorageService.BlobCollection.InsertManyAsync([first, second, third]);
			ObjectId blockingId = ObjectId.GenerateNewId();
			await StorageService.PublishGcChecksAsync(s_secondNamespaceId, [blockingId], CancellationToken.None);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Enqueue, GcRepairReferenceFilter.None, [first.Id, second.Id, third.Id]);

			await StorageService.TickGcRepairAsync(CancellationToken.None);

			GcRepairRunDocument waiting = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Running, waiting.Status);
			Assert.AreEqual(first.Id, waiting.LastCompletedBlobId);
			Assert.AreEqual(1L, waiting.Totals.Enqueued);
			Assert.IsNull(await GetCheckScoreAsync(third.Id));
			await RedisDatabase.KeyDeleteAsync(StorageService.GetGcCheckSet(NamespaceId).Inner);
			await RedisDatabase.KeyDeleteAsync(StorageService.GetGcCheckSet(s_secondNamespaceId).Inner);
			Assert.IsNotNull(waiting.NextRetryAtUtc);
			Clock.UtcNow = waiting.NextRetryAtUtc.Value;
			await using StorageService successor = ActivatorUtilities.CreateInstance<StorageService>(ServiceProvider);

			await successor.TickGcRepairAsync(CancellationToken.None);

			GcRepairRunDocument completed = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Completed, completed.Status);
			Assert.AreEqual(3L, completed.Totals.Examined);
			Assert.AreEqual(3L, completed.Totals.Enqueued);
			Assert.IsNull(await GetCheckScoreAsync(first.Id));
			Assert.IsNotNull(await GetCheckScoreAsync(third.Id));
			Assert.IsNotNull(await RedisDatabase.SortedSetScoreAsync(StorageService.GetGcCheckSet(s_secondNamespaceId).Inner, second.Id.ToByteArray()));
		}

		[TestMethod]
		public async Task DocumentPacingDefersProgressUntilRetryTimeAsync()
		{
			Clock.UtcNow = FloorToSecond(Clock.UtcNow);
			await SetupRepairAsync(config =>
			{
				config.GcRepairDefaults.BatchSize = 1;
				config.GcRepairDefaults.MaxDocumentsPerSecond = 1;
			});
			DateTime time = FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1));
			StorageService.BlobInfo first = CreateBlob(time, 1, NamespaceId, "pacing/first", 1);
			StorageService.BlobInfo second = CreateBlob(time, 2, NamespaceId, "pacing/second", 1);
			await StorageService.BlobCollection.InsertManyAsync([first, second]);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Report, GcRepairReferenceFilter.None, [first.Id, second.Id]);

			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument waiting = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Running, waiting.Status);
			Assert.AreEqual(first.Id, waiting.LastCompletedBlobId);
			Assert.AreEqual(1L, waiting.Totals.Examined);
			Assert.AreEqual(Clock.UtcNow.AddSeconds(1), waiting.NextRetryAtUtc);
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument unchanged = await GetRunAsync(created.RunId);
			Assert.AreEqual(first.Id, unchanged.LastCompletedBlobId);
			Assert.AreEqual(1L, unchanged.Totals.Examined);
			Assert.AreEqual(waiting.NextRetryAtUtc, unchanged.NextRetryAtUtc);

			Clock.UtcNow += TimeSpan.FromSeconds(1);
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument progressed = await GetRunAsync(created.RunId);
			Assert.AreEqual(second.Id, progressed.LastCompletedBlobId);
			Assert.AreEqual(2L, progressed.Totals.Examined);
			Clock.UtcNow += TimeSpan.FromSeconds(1);
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument completed = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Completed, completed.Status);
			Assert.AreEqual(2L, completed.Totals.Examined);
		}

		[TestMethod]
		public async Task PartiallyFullQueueAdmitsPrefixAndResumesRemainderAsync()
		{
			await SetupRepairAsync(config => config.GcRepairDefaults.QueueCeiling = 3);
			DateTime time = FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1));
			StorageService.BlobInfo first = CreateBlob(time, 1, NamespaceId, "capacity/first", 1);
			StorageService.BlobInfo second = CreateBlob(time, 2, NamespaceId, "capacity/second", 1);
			StorageService.BlobInfo third = CreateBlob(time, 3, NamespaceId, "capacity/third", 1);
			await StorageService.BlobCollection.InsertManyAsync([first, second, third]);
			ObjectId[] blockers = [ObjectId.GenerateNewId(), ObjectId.GenerateNewId()];
			await StorageService.PublishGcChecksAsync(NamespaceId, blockers, CancellationToken.None);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Enqueue, GcRepairReferenceFilter.None, [first.Id, second.Id, third.Id]);

			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument waiting = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Running, waiting.Status);
			Assert.AreEqual(first.Id, waiting.LastCompletedBlobId);
			Assert.AreEqual(1L, waiting.Totals.Examined);
			Assert.AreEqual(1L, waiting.Totals.Enqueued);
			Assert.IsTrue((await GetCheckSetAsync()).SetEquals([.. blockers, first.Id]));
			Assert.IsNotNull(waiting.NextRetryAtUtc);
			await RedisDatabase.KeyDeleteAsync(StorageService.GetGcCheckSet(NamespaceId).Inner);
			Clock.UtcNow = waiting.NextRetryAtUtc.Value;

			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument completed = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Completed, completed.Status);
			Assert.AreEqual(third.Id, completed.LastCompletedBlobId);
			Assert.AreEqual(3L, completed.Totals.Examined);
			Assert.AreEqual(3L, completed.Totals.Enqueued);
			Assert.IsTrue((await GetCheckSetAsync()).SetEquals([second.Id, third.Id]));
		}

		[TestMethod]
		public async Task ConcurrentAdmissionsRespectQueueCeilingAsync()
		{
			await SetupRepairAsync();
			ObjectId[] ids = Enumerable.Range(0, 32).Select(_ => ObjectId.GenerateNewId()).ToArray();
			StorageService.GcRepairAdmissionResult[] results = await Task.WhenAll(ids.Select(id =>
				StorageService.AdmitGcRepairCandidatesAsync(NamespaceId, [id], 8, 1000, 1000, CancellationToken.None)));
			Assert.AreEqual(8, results.Count(x => !x.Throttled));
			Assert.AreEqual(24, results.Count(x => x.Throttle == StorageService.GcRepairAdmissionThrottle.Queue));
			Assert.AreEqual(8, (await GetCheckSetAsync()).Count);
		}

		[TestMethod]
		public async Task NamespacesShareAdmissionRateBudgetAsync()
		{
			await SetupRepairAsync();
			ObjectId[][] batches = Enumerable.Range(0, 4).Select(_ => Enumerable.Range(0, 100).Select(_ => ObjectId.GenerateNewId()).ToArray()).ToArray();
			StorageService.GcRepairAdmissionResult[] results = await Task.WhenAll(batches.Select((ids, idx) =>
				StorageService.AdmitGcRepairCandidatesAsync((idx & 1) == 0 ? NamespaceId : s_secondNamespaceId, ids, 1000, 1, 100, CancellationToken.None)));
			Assert.AreEqual(1, results.Count(x => !x.Throttled));
			Assert.AreEqual(3, results.Count(x => x.Throttle == StorageService.GcRepairAdmissionThrottle.TotalRate));
			long first = await RedisDatabase.SortedSetLengthAsync(StorageService.GetGcCheckSet(NamespaceId).Inner);
			long second = await RedisDatabase.SortedSetLengthAsync(StorageService.GetGcCheckSet(s_secondNamespaceId).Inner);
			Assert.AreEqual(100L, first + second);
		}

		[TestMethod]
		public async Task ScanExcludesWatermarkAndRetainsItsOriginalBoundsAsync()
		{
			await SetupRepairAsync();
			DateTime time = FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1));
			StorageService.BlobInfo first = CreateBlob(time, 1, NamespaceId, "bounds/first", 1);
			StorageService.BlobInfo watermark = CreateBlob(time, 2, NamespaceId, "bounds/watermark", 1);
			await StorageService.BlobCollection.InsertManyAsync([first, watermark]);
			await SetRepairWatermarkAsync(watermark.Id);
			GcRepairCreateOptions options = new GcRepairCreateOptions(GcRepairMode.Enqueue,
				GcRepairReferenceFilter.None, new GcRepairRange { FromUtc = time.ToString("yyyy-MM-dd'T'HH:mm:ss'Z'") }, null, null);
			GcRepairRunDocument created = await StorageService.CreateGcRepairRunAsync(options, CancellationToken.None);
			Assert.AreEqual(watermark.Id, created.EndId);
			Clock.UtcNow += TimeSpan.FromDays(1);
			await SetRepairWatermarkAsync();
			await StorageService.TuneGcRepairRunAsync(created.RunId, new GcRepairTuning { BatchSize = 5, MaxDocumentsPerSecond = 0 }, CancellationToken.None);
			GcRepairRunDocument replay = await GetRunAsync(created.RunId);
			Assert.AreEqual(created.RunId, replay.RunId);
			Assert.AreEqual(created.EndId, replay.EndId);
			Assert.AreEqual(5, replay.Tuning.BatchSize);
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument completed = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Completed, completed.Status);
			Assert.AreEqual(1L, completed.Totals.Examined);
			Assert.IsTrue((await GetCheckSetAsync()).SetEquals([first.Id]));
		}

		[TestMethod]
		public async Task WatermarkRetreatPausesBeforePublishingAsync()
		{
			await SetupRepairAsync();
			StorageService.BlobInfo blob = CreateBlob(FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1)), 1, NamespaceId, "bounds/reset", 1);
			await StorageService.BlobCollection.InsertOneAsync(blob);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Enqueue, GcRepairReferenceFilter.None, [blob.Id]);
			await SetRepairWatermarkAsync(blob.Id);
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument paused = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Paused, paused.Status);
			Assert.IsNull(paused.LastCompletedBlobId);
			Assert.IsNotNull(paused.Reason);
			Assert.IsNull(await GetCheckScoreAsync(blob.Id));
		}

		[TestMethod]
		[DataRow(GcRepairMode.Report)]
		[DataRow(GcRepairMode.Enqueue)]
		public async Task PathPagesApplyAgeAfterLimitAndAdvanceWithoutQueueCapacityAsync(GcRepairMode mode)
		{
			await SetupRepairAsync(config =>
			{
				config.GcRepairDefaults.BatchSize = 2;
				config.GcRepairDefaults.MaxDocumentsPerSecond = 1;
				config.GcRepairDefaults.QueueCeiling = 0;
			});
			DateTime time = FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1));
			StorageService.BlobInfo before = CreateBlob(time, 1, NamespaceId, "literal.*/a", 1);
			StorageService.BlobInfo after = CreateBlob(time, 9, NamespaceId, "literal.*/b", 1);
			StorageService.BlobInfo shadow = CreateBlob(time, 5, NamespaceId, "literal.*/c", 1);
			shadow.Shadow = true;
			StorageService.BlobInfo unknownLength = CreateBlob(time, 4, NamespaceId, "literal.*/d", -1);
			await StorageService.BlobCollection.InsertManyAsync([before, after, shadow, unknownLength,
				CreateBlob(time, 3, s_secondNamespaceId, "literal.*/a", 1),
				CreateBlob(time, 6, NamespaceId, "literal.*0", 1),
				CreateBlob(time, 7, NamespaceId, "literal-other/a", 1)]);
			GcRepairRunDocument created = await CreateRunAsync(mode, GcRepairReferenceFilter.None,
				[unknownLength.Id, shadow.Id], [NamespaceId], "literal.*/");
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument page = await GetRunAsync(created.RunId);
			Assert.AreEqual("literal.*/b", page.LastCompletedBlobPath);
			Assert.IsNull(page.LastCompletedBlobId);
			Assert.AreEqual(2L, page.Totals.Examined);
			Assert.AreEqual(2L, page.Totals.OutsideAgeRange);
			Assert.AreEqual(0L, page.Totals.Eligible);
			Assert.AreEqual(3L, page.Revision);
			Clock.UtcNow = page.NextRetryAtUtc!.Value;
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			page = await GetRunAsync(created.RunId);
			Assert.AreEqual("literal.*/d", page.LastCompletedBlobPath);
			Assert.AreEqual(4L, page.Totals.Examined);
			Assert.AreEqual(2L, page.Totals.IneligibleMetadata);
			Assert.AreEqual(0L, page.Totals.OutsideNamespaceSelection);
			Clock.UtcNow = page.NextRetryAtUtc!.Value;
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			Assert.AreEqual(GcRepairRunStatus.Completed, (await GetRunAsync(created.RunId)).Status);
			Assert.AreEqual(0, (await GetCheckSetAsync()).Count);
		}

		[TestMethod]
		[DataRow(1)]
		[DataRow(4)]
		public async Task PartialPathAdmissionResumesAfterDeletedCursorAcrossRestartAsync(int queueCeiling)
		{
			await SetupRepairAsync(config => config.GcRepairDefaults.QueueCeiling = queueCeiling);
			DateTime time = FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1));
			StorageService.BlobInfo first = CreateBlob(time, 4, NamespaceId, "partial/a", 11);
			StorageService.BlobInfo excluded = CreateBlob(time, 1, NamespaceId, "partial/b", 1);
			StorageService.BlobInfo second = CreateBlob(time, 3, NamespaceId, "partial/c", 13);
			StorageService.BlobInfo third = CreateBlob(time, 2, NamespaceId, "partial/d", 17);
			await StorageService.BlobCollection.InsertManyAsync([first, excluded, second, third]);
			await StorageService.PublishGcChecksAsync(NamespaceId, Enumerable.Range(0, queueCeiling - 1).Select(_ => ObjectId.GenerateNewId()).ToArray(), CancellationToken.None);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Enqueue, GcRepairReferenceFilter.None,
				[first.Id, second.Id, third.Id], [NamespaceId], "partial/");
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument waiting = await GetRunAsync(created.RunId);
			Assert.AreEqual("partial/b", waiting.LastCompletedBlobPath);
			Assert.IsNull(waiting.LastCompletedBlobId);
			Assert.AreEqual(1L, waiting.Totals.Enqueued);
			Assert.IsNull(await GetCheckScoreAsync(second.Id));
			Assert.IsNull(await GetCheckScoreAsync(third.Id));
			await StorageService.BlobCollection.DeleteOneAsync(x => x.Id == excluded.Id);
			await LoseCheckSetAsync();
			Clock.UtcNow = waiting.NextRetryAtUtc!.Value;
			await using StorageService successor = ActivatorUtilities.CreateInstance<StorageService>(ServiceProvider);
			await successor.TickGcRepairAsync(CancellationToken.None);
			if (queueCeiling == 1)
			{
				waiting = await GetRunAsync(created.RunId);
				Assert.AreEqual(GcRepairRunStatus.Running, waiting.Status);
				Assert.AreEqual("partial/c", waiting.LastCompletedBlobPath);
				Assert.IsTrue((await GetCheckSetAsync()).SetEquals([second.Id]));
				await LoseCheckSetAsync();
				Clock.UtcNow = waiting.NextRetryAtUtc!.Value;
				await successor.TickGcRepairAsync(CancellationToken.None);
			}
			GcRepairRunDocument completed = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Completed, completed.Status);
			Assert.AreEqual("partial/d", completed.LastCompletedBlobPath);
			Assert.AreEqual(4L, completed.Totals.Examined);
			Assert.AreEqual(1L, completed.Totals.OutsideAgeRange);
			Assert.AreEqual(3L, completed.Totals.Enqueued);
			Assert.IsTrue((await GetCheckSetAsync()).SetEquals(queueCeiling == 1 ? [third.Id] : [second.Id, third.Id]));
		}

		[TestMethod]
		[DataRow(null, "invalid/blob", false)]
		[DataRow("valid/", "outside/blob", false)]
		[DataRow("valid/", null, true)]
		[DataRow("valid/", "valid/\0", false)]
		public async Task InconsistentCursorFailsBeforeAdmissionAsync(string? prefix, string? path, bool idCursor)
		{
			await SetupRepairAsync();
			StorageService.BlobInfo blob = CreateBlob(FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1)), 1, NamespaceId, "valid/blob", 1);
			await StorageService.BlobCollection.InsertOneAsync(blob);
			GcRepairRunDocument run = await CreateRunAsync(GcRepairMode.Enqueue, GcRepairReferenceFilter.None, [blob.Id], [NamespaceId], prefix);
			run.LastCompletedBlobPath = path;
			run.LastCompletedBlobId = idCursor ? blob.Id : null;
			Assert.IsTrue(await ServiceProvider.GetRequiredService<GcRepairRunCollection>().TryReplaceAsync(run, Clock.UtcNow, CancellationToken.None));
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			Assert.AreEqual(GcRepairRunStatus.Failed, (await GetRunAsync(run.RunId)).Status);
			Assert.AreEqual(0, (await GetCheckSetAsync()).Count);
		}

		[TestMethod]
		public async Task OldStoredRunWithoutPathFieldsStillScansIdsAsync()
		{
			await SetupRepairAsync();
			StorageService.BlobInfo blob = CreateBlob(FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1)), 1, NamespaceId, "old/blob", 1);
			await StorageService.BlobCollection.InsertOneAsync(blob);
			GcRepairRunDocument run = await CreateRunAsync(GcRepairMode.Report, GcRepairReferenceFilter.None, [blob.Id]);
			await MongoService.Database.GetCollection<BsonDocument>("Storage.GcRepair").UpdateOneAsync(new BsonDocument("_id", "current"),
				new BsonDocument("$unset", new BsonDocument { { "BlobPrefix", 1 }, { "LastCompletedBlobPath", 1 } }));
			await StorageService.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument completed = await GetRunAsync(run.RunId);
			Assert.AreEqual(GcRepairRunStatus.Completed, completed.Status);
			Assert.IsNull(completed.BlobPrefix);
			Assert.IsNull(completed.LastCompletedBlobPath);
			Assert.AreEqual(blob.Id, completed.LastCompletedBlobId);
		}

		StorageService CreateObservedStorageService(ConcurrentQueue<BsonDocument> commands)
		{
			MongoClientSettings settings = MongoService.GetClient().Settings.Clone();
			settings.ClusterConfigurator = builder => builder.Subscribe<CommandStartedEvent>(x =>
			{
				if (x.DatabaseNamespace.Equals(MongoService.Database.DatabaseNamespace))
				{
					commands.Enqueue(BsonSerializer.Deserialize<BsonDocument>(x.Command.ToBson()));
				}
			});
			IMongoDatabase database = new MongoClient(settings).GetDatabase(MongoService.Database.DatabaseNamespace.DatabaseName);
			Mock<IMongoService> mongo = new(MockBehavior.Strict);
			mongo.SetupGet(x => x.Database).Returns(database);
			mongo.Setup(x => x.GetCollection<StorageService.BlobInfo>("Storage.Blobs", It.IsAny<IEnumerable<MongoIndex<StorageService.BlobInfo>>>()))
				.Returns(database.GetCollection<StorageService.BlobInfo>("Storage.Blobs"));
			mongo.Setup(x => x.GetCollection<StorageService.RefInfo>("Storage.Refs", It.IsAny<IEnumerable<MongoIndex<StorageService.RefInfo>>>()))
				.Returns(database.GetCollection<StorageService.RefInfo>("Storage.Refs"));
			return ActivatorUtilities.CreateInstance<StorageService>(ServiceProvider, mongo.Object);
		}

		async Task SetupRepairAsync(Action<StorageConfig>? configure = null)
		{
			await SetupAsync(config =>
			{
				config.EnableGcRepair = true;
				config.GcQueueLimit = 1000;
				config.GcRepairDefaults.MaxDocumentsPerSecond = 0;
				config.GcRepairDefaults.BatchSize = 10;
				config.GcRepairDefaults.MaxNewEntriesPerSecond = 1000000;
				config.GcRepairDefaults.QueueCeiling = 1000;
				configure?.Invoke(config);
			});
			await SetRepairWatermarkAsync();
		}

		async Task<GcRepairRunDocument> CreateRunAsync(GcRepairMode mode, GcRepairReferenceFilter referenceFilter,
			IReadOnlyCollection<ObjectId> ids, IReadOnlyList<NamespaceId>? namespaces = null, string? prefix = null)
		{
			await SetRepairWatermarkAsync();
			return await StorageService.CreateGcRepairRunAsync(new GcRepairCreateOptions(mode, referenceFilter,
				new GcRepairRange { FromBlobId = ids.Min().ToString(), ToBlobId = NextObjectId(ids.Max()).ToString() }, namespaces, null, prefix), CancellationToken.None);
		}

		Task<GcRepairResolvedRange> ResolveAsync(GcRepairRange range)
			=> StorageService.ResolveGcRepairRangeAsync(range, CancellationToken.None);

		Task SetRepairWatermarkAsync(ObjectId? watermark = null)
			=> ServiceProvider.GetRequiredService<IMongoService>().Database.GetCollection<BsonDocument>("SingletonsV2")
				.UpdateOneAsync(new BsonDocument("_id", "gc-state"), new BsonDocument("$set", new BsonDocument
				{
					{ "LastImportBlobInfoId", watermark ?? StorageService.CreateMinimumObjectId(Clock.UtcNow) }, { "Reset", false },
				}).Add("$setOnInsert", new BsonDocument("Revision", 0)), new UpdateOptions { IsUpsert = true });

		async Task<GcRepairRunDocument> GetRunAsync(ObjectId id)
			=> await StorageService.FindGcRepairRunAsync(id, CancellationToken.None) ?? throw new InvalidOperationException();

		static StorageService.BlobInfo CreateBlob(DateTime creationTime, byte suffix, NamespaceId namespaceId, string path, long length)
		{
			byte[] bytes = StorageService.CreateMinimumObjectId(creationTime).ToByteArray();
			bytes[^1] = suffix;
			return new StorageService.BlobInfo(new ObjectId(bytes), namespaceId, new BlobLocator(path)) { Length = length };
		}

		static ObjectId NextObjectId(ObjectId value)
		{
			byte[] bytes = value.ToByteArray();
			for (int idx = bytes.Length - 1; idx >= 0; idx--)
			{
				bytes[idx]++;
				if (bytes[idx] != 0)
				{
					return new ObjectId(bytes);
				}
			}
			throw new ArgumentOutOfRangeException(nameof(value));
		}

		static DateTime FloorToSecond(DateTime value)
			=> new DateTime(value.Ticks - (value.Ticks % TimeSpan.TicksPerSecond), DateTimeKind.Utc);

	}
}
