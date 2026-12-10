// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Net;
using EpicGames.Horde.Storage;
using HordeServer.Server;
using HordeServer.Storage;
using Microsoft.Extensions.DependencyInjection;
using MongoDB.Bson;
using MongoDB.Bson.Serialization;
using MongoDB.Driver;
using MongoDB.Driver.Core.Clusters;
using MongoDB.Driver.Core.Configuration;
using MongoDB.Driver.Core.Connections;
using MongoDB.Driver.Core.Events;
using MongoDB.Driver.Core.Servers;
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
			await StorageService.PublishGcChecksAsync(NamespaceId, [namedId], GcQueueSource.Ingestion, CancellationToken.None);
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
			await StorageService.PublishGcChecksAsync(NamespaceId, [first.Id], GcQueueSource.Ingestion, CancellationToken.None);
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
			await StorageService.PublishGcChecksAsync(s_secondNamespaceId, [blockingId], GcQueueSource.Ingestion, CancellationToken.None);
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
			await StorageService.PublishGcChecksAsync(NamespaceId, blockers, GcQueueSource.Ingestion, CancellationToken.None);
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
		public async Task RepairRecordsThrottlesCheckpointsAndSnapshotGaugesAsync()
		{
			await SetupRepairAsync(config => config.GcRepairDefaults.QueueCeiling = 3);
			DateTime time = FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1));
			StorageService.BlobInfo first = CreateBlob(time, 1, NamespaceId, "metrics/first", 11);
			StorageService.BlobInfo second = CreateBlob(time, 2, NamespaceId, "metrics/second", 13);
			await StorageService.BlobCollection.InsertManyAsync([first, second]);
			await StorageService.PublishGcChecksAsync(NamespaceId, [ObjectId.GenerateNewId(), ObjectId.GenerateNewId()], GcQueueSource.Ingestion, CancellationToken.None);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Enqueue, GcRepairReferenceFilter.None, [first.Id, second.Id]);
			using MetricRecorder recorder = new MetricRecorder(Meter, "horde.gc.");

			await StorageService.TickGcRepairAsync(CancellationToken.None);

			RecordedMeasurement throttle = recorder.Get("horde.gc.repair.admission.throttled").Single();
			Assert.AreEqual("Queue", throttle.GetTag("reason"));
			Assert.AreEqual(NamespaceId.ToString(), throttle.GetTag("namespace"));
			Assert.AreEqual("throttled", recorder.Get("horde.gc.repair.pages").Single().GetTag("outcome"));
			Assert.AreEqual(1.0, recorder.Get("horde.gc.repair.examined").Sum(x => x.Value));
			Assert.AreEqual(1.0, recorder.Get("horde.gc.repair.enqueued").Sum(x => x.Value));
			Assert.AreEqual(11.0, recorder.Get("horde.gc.repair.enqueued.bytes").Sum(x => x.Value));
			Assert.AreEqual(1.0, recorder.Get("horde.gc.queue.published").Where(x => x.GetTag("source") == "Repair").Sum(x => x.Value));

			await StorageService.TickGcMetricsAsync(CancellationToken.None);
			recorder.RecordObservableInstruments();
			Assert.AreEqual(1.0, recorder.Get("horde.gc.repair.status").Single(x => x.GetTag("status") == "Running").Value);
			Assert.AreEqual(0.0, recorder.Get("horde.gc.repair.status").Single(x => x.GetTag("status") == "Completed").Value);
			Assert.AreEqual(3.0, recorder.Get("horde.gc.repair.queue_ceiling").Single().Value);
			double progress = recorder.Get("horde.gc.repair.progress").Single().Value;
			Assert.IsTrue(progress >= 0.0 && progress <= 1.0);
			Assert.AreEqual(StorageService.GetGcRepairProgress(await GetRunAsync(created.RunId)), progress);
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
			await StorageService.PublishGcChecksAsync(NamespaceId, Enumerable.Range(0, queueCeiling - 1).Select(_ => ObjectId.GenerateNewId()).ToArray(), GcQueueSource.Ingestion, CancellationToken.None);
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

		[TestMethod]
		public async Task TransientFailureSchedulesRetryWithoutPausingAsync()
		{
			await SetupRepairAsync();
			DateTime time = FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1));
			StorageService.BlobInfo first = CreateBlob(time, 1, NamespaceId, "transient/first", 1);
			StorageService.BlobInfo second = CreateBlob(time, 2, NamespaceId, "transient/second", 1);
			await StorageService.BlobCollection.InsertManyAsync([first, second]);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Report, GcRepairReferenceFilter.None, [first.Id, second.Id]);
			int pageReadFailures = 1;
			await using StorageService faulty = CreateFaultyStorageService(command =>
				IsPageRead(command) && Interlocked.Decrement(ref pageReadFailures) >= 0 ? MongoFault.BeforeSend : MongoFault.None);

			await faulty.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument waiting = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Running, waiting.Status);
			Assert.AreEqual(1, waiting.ConsecutiveFailures);
			Assert.IsTrue((Clock.UtcNow - waiting.LastFailureAtUtc!.Value).Duration() < TimeSpan.FromMilliseconds(1));
			Assert.IsNotNull(waiting.LastFailure);
			Assert.IsTrue(waiting.Reason!.StartsWith("Retrying after transient failure 1/12", StringComparison.Ordinal));
			AssertRetryDelay(waiting, TimeSpan.FromSeconds(30));
			Assert.AreEqual(0L, waiting.Totals.Examined);
			Assert.IsNull(waiting.LastCompletedBlobId);

			await faulty.TickGcRepairAsync(CancellationToken.None);
			Assert.AreEqual(waiting.Revision, (await GetRunAsync(created.RunId)).Revision);

			Clock.UtcNow = waiting.NextRetryAtUtc!.Value;
			await faulty.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument completed = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Completed, completed.Status);
			Assert.AreEqual(2L, completed.Totals.Examined);
			Assert.AreEqual(0, completed.ConsecutiveFailures);
			Assert.IsNull(completed.LastFailure);
		}

		[TestMethod]
		public async Task RepeatedTransientFailuresPauseAfterLimitAsync()
		{
			await SetupRepairAsync(config =>
			{
				config.GcRepairRetryBaseDelaySecs = 30.0;
				config.GcRepairRetryMaxDelaySecs = 60.0;
				config.GcRepairMaxConsecutiveFailures = 4;
			});
			StorageService.BlobInfo blob = CreateBlob(FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1)), 1, NamespaceId, "repeated/blob", 1);
			await StorageService.BlobCollection.InsertOneAsync(blob);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Report, GcRepairReferenceFilter.None, [blob.Id]);
			await using StorageService faulty = CreateFaultyStorageService(command => IsPageRead(command) ? MongoFault.BeforeSend : MongoFault.None);

			double[] expectedDelays = [30.0, 60.0, 60.0];
			for (int attempt = 1; attempt <= expectedDelays.Length; attempt++)
			{
				await faulty.TickGcRepairAsync(CancellationToken.None);
				GcRepairRunDocument waiting = await GetRunAsync(created.RunId);
				Assert.AreEqual(GcRepairRunStatus.Running, waiting.Status);
				Assert.AreEqual(attempt, waiting.ConsecutiveFailures);
				AssertRetryDelay(waiting, TimeSpan.FromSeconds(expectedDelays[attempt - 1]));
				Clock.UtcNow = waiting.NextRetryAtUtc!.Value;
			}

			await faulty.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument paused = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Paused, paused.Status);
			Assert.AreEqual(4, paused.ConsecutiveFailures);
			Assert.IsTrue(paused.Reason!.StartsWith("Paused after 4 consecutive transient failures", StringComparison.Ordinal));
			Assert.IsNull(paused.NextRetryAtUtc);
			Assert.AreEqual(0L, paused.Totals.Examined);
		}

		[TestMethod]
		public async Task TransientFailureAfterAmbiguousWriteKeepsServerStateAsync()
		{
			await SetupRepairAsync(config => config.Namespaces.Add(new NamespaceConfig { Id = s_secondNamespaceId, Backend = BackendId }));
			DateTime time = FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1));
			StorageService.BlobInfo first = CreateBlob(time, 1, NamespaceId, "ambiguous/first", 11);
			StorageService.BlobInfo second = CreateBlob(time, 2, s_secondNamespaceId, "ambiguous/second", 13);
			await StorageService.BlobCollection.InsertManyAsync([first, second]);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Enqueue, GcRepairReferenceFilter.None, [first.Id, second.Id]);
			// The first run write marks the run as running; the second is the checkpoint after admitting the first segment.
			int runWrites = 0;
			await using StorageService faulty = CreateFaultyStorageService(command =>
				IsRunWrite(command) && Interlocked.Increment(ref runWrites) == 2 ? MongoFault.AfterReply : MongoFault.None);

			await faulty.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument waiting = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Running, waiting.Status);
			Assert.AreEqual(1, waiting.ConsecutiveFailures);
			Assert.IsNotNull(waiting.NextRetryAtUtc);
			Assert.AreEqual(first.Id, waiting.LastCompletedBlobId);
			Assert.AreEqual(1L, waiting.Totals.Examined);
			Assert.AreEqual(1L, waiting.Totals.Enqueued);
			Assert.IsNull(await GetCheckScoreAsync(second.Id));

			Clock.UtcNow = waiting.NextRetryAtUtc!.Value;
			await faulty.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument completed = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Completed, completed.Status);
			Assert.AreEqual(2L, completed.Totals.Examined);
			Assert.AreEqual(2L, completed.Totals.Enqueued);
			Assert.AreEqual(24L, completed.Totals.EnqueuedBytes);
			Assert.AreEqual(0, completed.ConsecutiveFailures);
		}

		[TestMethod]
		public async Task AdminPauseDuringBackoffWinsAsync()
		{
			await SetupRepairAsync();
			StorageService.BlobInfo blob = CreateBlob(FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1)), 1, NamespaceId, "admin/blob", 1);
			await StorageService.BlobCollection.InsertOneAsync(blob);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Enqueue, GcRepairReferenceFilter.None, [blob.Id]);
			bool pauseDuringRead = true;
			int pageReadFailures = 2;
			await using StorageService faulty = CreateFaultyStorageService(command =>
			{
				if (!IsPageRead(command) || Interlocked.Decrement(ref pageReadFailures) < 0)
				{
					return MongoFault.None;
				}
				if (pauseDuringRead)
				{
					pauseDuringRead = false;
					StorageService.PauseGcRepairRunAsync(created.RunId, CancellationToken.None).GetAwaiter().GetResult();
				}
				return MongoFault.BeforeSend;
			});

			// An administrator pauses while the failing page is in flight; the failure must not overwrite the pause.
			await faulty.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument paused = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Paused, paused.Status);
			Assert.AreEqual(0, paused.ConsecutiveFailures);
			Assert.IsNull(paused.NextRetryAtUtc);

			await StorageService.ResumeGcRepairRunAsync(created.RunId, CancellationToken.None);
			await faulty.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument waiting = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Running, waiting.Status);
			Assert.AreEqual(1, waiting.ConsecutiveFailures);

			// Pausing during the backoff keeps the failure state for diagnosis and stops the retry.
			await StorageService.PauseGcRepairRunAsync(created.RunId, CancellationToken.None);
			Clock.UtcNow = waiting.NextRetryAtUtc!.Value;
			await faulty.TickGcRepairAsync(CancellationToken.None);
			paused = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Paused, paused.Status);
			Assert.AreEqual(1, paused.ConsecutiveFailures);
			Assert.IsNotNull(paused.LastFailure);
			Assert.IsNull(paused.NextRetryAtUtc);
			Assert.AreEqual(0L, paused.Totals.Examined);
			Assert.IsNull(await GetCheckScoreAsync(blob.Id));

			GcRepairRunDocument resumed = await StorageService.ResumeGcRepairRunAsync(created.RunId, CancellationToken.None);
			Assert.AreEqual(0, resumed.ConsecutiveFailures);
			Assert.IsNull(resumed.LastFailure);
			Assert.IsNull(resumed.LastFailureAtUtc);
			await faulty.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument completed = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Completed, completed.Status);
			Assert.AreEqual(1L, completed.Totals.Enqueued);
		}

		[TestMethod]
		public async Task TransientCheckpointFailureRetriesAndReplaysWithOriginalScoresAsync()
		{
			await SetupRepairAsync();
			DateTime time = FloorToSecond(Clock.UtcNow - TimeSpan.FromDays(1));
			StorageService.BlobInfo first = CreateBlob(time, 1, NamespaceId, "replay/first", 11);
			StorageService.BlobInfo second = CreateBlob(time, 2, NamespaceId, "replay/second", 13);
			await StorageService.BlobCollection.InsertManyAsync([first, second]);
			GcRepairRunDocument created = await CreateRunAsync(GcRepairMode.Enqueue, GcRepairReferenceFilter.None, [first.Id, second.Id]);
			// Fail the checkpoint after publication, before it reaches the server.
			int runWrites = 0;
			await using StorageService faulty = CreateFaultyStorageService(command =>
				IsRunWrite(command) && Interlocked.Increment(ref runWrites) == 2 ? MongoFault.BeforeSend : MongoFault.None);

			await faulty.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument waiting = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Running, waiting.Status);
			Assert.AreEqual(1, waiting.ConsecutiveFailures);
			Assert.IsNull(waiting.LastCompletedBlobId);
			Assert.AreEqual(0L, waiting.Totals.Examined);
			double firstScore = await GetRequiredCheckScoreAsync(first.Id);
			double secondScore = await GetRequiredCheckScoreAsync(second.Id);

			Clock.UtcNow = waiting.NextRetryAtUtc!.Value;
			await faulty.TickGcRepairAsync(CancellationToken.None);
			GcRepairRunDocument completed = await GetRunAsync(created.RunId);
			Assert.AreEqual(GcRepairRunStatus.Completed, completed.Status);
			Assert.AreEqual(2L, completed.Totals.Examined);
			Assert.AreEqual(2L, completed.Totals.Enqueued);
			Assert.AreEqual(firstScore, await GetRequiredCheckScoreAsync(first.Id));
			Assert.AreEqual(secondScore, await GetRequiredCheckScoreAsync(second.Id));
		}

		[TestMethod]
		public void ClassifiesTransientFailures()
		{
			using CancellationTokenSource cancelled = new CancellationTokenSource();
			cancelled.Cancel();
			Assert.IsTrue(StorageService.IsTransientGcRepairFailure(new OperationCanceledException(), CancellationToken.None));
			Assert.IsFalse(StorageService.IsTransientGcRepairFailure(new OperationCanceledException(), cancelled.Token));
			Assert.IsTrue(StorageService.IsTransientGcRepairFailure(new TimeoutException(), CancellationToken.None));
			Assert.IsTrue(StorageService.IsTransientGcRepairFailure(new RedisTimeoutException("timeout", CommandStatus.Sent), CancellationToken.None));
			Assert.IsTrue(StorageService.IsTransientGcRepairFailure(new RedisConnectionException(ConnectionFailureType.SocketFailure, "socket"), CancellationToken.None));
			Assert.IsTrue(StorageService.IsTransientGcRepairFailure(new MongoExecutionTimeoutException(new ConnectionId(new ServerId(new ClusterId(), new DnsEndPoint("localhost", 27017))), "maxTimeMS"), CancellationToken.None));
			Assert.IsTrue(StorageService.IsTransientGcRepairFailure(new AggregateException(new TimeoutException(), new IOException()), CancellationToken.None));
			Assert.IsTrue(StorageService.IsTransientGcRepairFailure(new MongoClientException("wrapped", new System.Net.Sockets.SocketException()), CancellationToken.None));
			Assert.IsFalse(StorageService.IsTransientGcRepairFailure(new AggregateException(new TimeoutException(), new InvalidOperationException()), CancellationToken.None));
			Assert.IsFalse(StorageService.IsTransientGcRepairFailure(new RedisServerException("ERR"), CancellationToken.None));
			Assert.IsFalse(StorageService.IsTransientGcRepairFailure(new GcRepairConflictException("conflict"), CancellationToken.None));
			Assert.IsFalse(StorageService.IsTransientGcRepairFailure(new GcRepairValidationException("invalid"), CancellationToken.None));
			Assert.IsFalse(StorageService.IsTransientGcRepairFailure(new OverflowException(), CancellationToken.None));
			Assert.IsFalse(StorageService.IsTransientGcRepairFailure(new InvalidOperationException(), CancellationToken.None));
		}

		enum MongoFault
		{
			None,
			/// <summary>Fails the command before it reaches the server.</summary>
			BeforeSend,
			/// <summary>Applies the command on the server, then fails it on the client, as a timeout after a write can.</summary>
			AfterReply,
		}

		static bool IsPageRead(BsonDocument command)
			=> command.GetValue("aggregate", "") == "Storage.Blobs";

		static bool IsRunWrite(BsonDocument command)
			=> command.GetValue("update", "") == "Storage.GcRepair";

		void AssertRetryDelay(GcRepairRunDocument run, TimeSpan expected)
		{
			Assert.IsNotNull(run.NextRetryAtUtc);
			TimeSpan delay = run.NextRetryAtUtc.Value - Clock.UtcNow;
			Assert.IsTrue(delay >= expected * 0.8 && delay <= expected * 1.2);
		}

		/// <summary>Creates a service whose Mongo commands, including run-document reads and writes, can fail on demand.</summary>
		StorageService CreateFaultyStorageService(Func<BsonDocument, MongoFault> selectFault)
		{
			ConcurrentDictionary<long, bool> failAfterReply = new();
			return CreateStorageService(builder => builder
				.Subscribe<CommandStartedEvent>(x =>
				{
					if (!x.DatabaseNamespace.Equals(MongoService.Database.DatabaseNamespace))
					{
						return;
					}
					switch (selectFault(BsonSerializer.Deserialize<BsonDocument>(x.Command.ToBson())))
					{
						case MongoFault.BeforeSend:
							throw new OperationCanceledException("Injected failure before send.");
						case MongoFault.AfterReply:
							failAfterReply[x.RequestId] = true;
							break;
					}
				})
				.Subscribe<CommandSucceededEvent>(x =>
				{
					if (failAfterReply.TryRemove(x.RequestId, out _))
					{
						throw new OperationCanceledException("Injected failure after reply.");
					}
				}), true);
		}

		StorageService CreateObservedStorageService(ConcurrentQueue<BsonDocument> commands)
			=> CreateStorageService(builder => builder.Subscribe<CommandStartedEvent>(x =>
			{
				if (x.DatabaseNamespace.Equals(MongoService.Database.DatabaseNamespace))
				{
					commands.Enqueue(BsonSerializer.Deserialize<BsonDocument>(x.Command.ToBson()));
				}
			}), false);

		StorageService CreateStorageService(Action<ClusterBuilder> configureCluster, bool includeRuns)
		{
			MongoClientSettings settings = MongoService.GetClient().Settings.Clone();
			settings.ClusterConfigurator = configureCluster;
			IMongoDatabase database = new MongoClient(settings).GetDatabase(MongoService.Database.DatabaseNamespace.DatabaseName);
			Mock<IMongoService> mongo = new(MockBehavior.Strict);
			mongo.SetupGet(x => x.Database).Returns(database);
			mongo.Setup(x => x.GetCollection<StorageService.BlobInfo>("Storage.Blobs", It.IsAny<IEnumerable<MongoIndex<StorageService.BlobInfo>>>()))
				.Returns(database.GetCollection<StorageService.BlobInfo>("Storage.Blobs"));
			mongo.Setup(x => x.GetCollection<StorageService.RefInfo>("Storage.Refs", It.IsAny<IEnumerable<MongoIndex<StorageService.RefInfo>>>()))
				.Returns(database.GetCollection<StorageService.RefInfo>("Storage.Refs"));
			if (!includeRuns)
			{
				return ActivatorUtilities.CreateInstance<StorageService>(ServiceProvider, mongo.Object);
			}
			mongo.Setup(x => x.GetCollection<GcRepairRunDocument>("Storage.GcRepair"))
				.Returns(database.GetCollection<GcRepairRunDocument>("Storage.GcRepair"));
			return ActivatorUtilities.CreateInstance<StorageService>(ServiceProvider, mongo.Object, new GcRepairRunCollection(mongo.Object));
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
