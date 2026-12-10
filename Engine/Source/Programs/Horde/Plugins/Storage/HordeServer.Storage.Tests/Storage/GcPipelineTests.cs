// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde.Storage;
using EpicGames.Redis;
using HordeServer.Plugins;
using HordeServer.Server;
using HordeServer.Storage;
using HordeServer.Utilities;
using Microsoft.Extensions.DependencyInjection;
using MongoDB.Bson;
using MongoDB.Driver;
using Moq;
using StackExchange.Redis;

namespace HordeServer.Tests.Storage
{
	using RefInfo = StorageService.RefInfo;

	[TestClass]
	[DoNotParallelize]
	public sealed class GcPipelineTests : GcTestSetup
	{
		[TestMethod]
		public async Task Ingestion_ResetRepublishesMetadataBeforeAdvancingWatermarkAsync()
		{
			await SetupAsync();
			StorageService.BlobInfo first = await AddMetadataBlobAsync("reset-first");
			await AdvanceGcWatermarkAsync();
			StorageService.BlobInfo second = await AddMetadataBlobAsync("reset-second");
			await RequestGcResetAsync();

			await TickBlobsAsync();

			HashSet<ObjectId> queued = await GetCheckSetAsync();
			Assert.IsTrue(queued.Contains(first.Id));
			Assert.IsTrue(queued.Contains(second.Id));
			Assert.IsTrue(await StorageService.GetGcWatermarkAsync(CancellationToken.None) >= second.Id);
		}

		[TestMethod]
		public async Task Ingestion_PartialNamespacePublicationFailure_DoesNotAdvanceWatermarkAsync()
		{
			NamespaceId secondNamespaceId = new NamespaceId("second");
			await SetupAsync(config =>
			{
				config.Namespaces.Add(new NamespaceConfig { Id = secondNamespaceId, Backend = BackendId, GcDelayHrs = 0.0 });
			});
			StorageService.BlobInfo defaultNamespaceBlob = await AddMetadataBlobAsync("first-namespace");
			StorageService.BlobInfo secondNamespaceBlob = await StorageService.AddBlobAsync(secondNamespaceId, new BlobLocator("second-namespace"), []);
			StorageService.BlobInfo firstBlob = defaultNamespaceBlob.Id < secondNamespaceBlob.Id ? defaultNamespaceBlob : secondNamespaceBlob;
			StorageService.BlobInfo secondBlob = defaultNamespaceBlob.Id < secondNamespaceBlob.Id ? secondNamespaceBlob : defaultNamespaceBlob;
			ObjectId originalWatermark = await StorageService.GetGcWatermarkAsync(CancellationToken.None);
			Clock.UtcNow += TimeSpan.FromHours(13);

			RedisKey secondScoreKey = $"storage:{secondBlob.NamespaceId}:gc-score";
			await RedisDatabase.SetAddAsync(secondScoreKey, "invalid-score-type");
			try
			{
				await Assert.ThrowsExactlyAsync<RedisServerException>(async () => await TickBlobsAsync());
				Assert.AreEqual(originalWatermark, await StorageService.GetGcWatermarkAsync(CancellationToken.None));
				Assert.IsNotNull(await RedisDatabase.SortedSetScoreAsync(StorageService.GetGcCheckSet(firstBlob.NamespaceId), firstBlob.Id));
			}
			finally
			{
				await RedisDatabase.KeyDeleteAsync(secondScoreKey);
			}

			double firstScore = (await RedisDatabase.SortedSetScoreAsync(StorageService.GetGcCheckSet(firstBlob.NamespaceId), firstBlob.Id))!.Value;
			await TickBlobsAsync();
			Assert.IsTrue(await RedisDatabase.SortedSetScoreAsync(StorageService.GetGcCheckSet(firstBlob.NamespaceId), firstBlob.Id) > firstScore);
			Assert.IsNotNull(await RedisDatabase.SortedSetScoreAsync(StorageService.GetGcCheckSet(secondBlob.NamespaceId), secondBlob.Id));
			Assert.IsTrue(await StorageService.GetGcWatermarkAsync(CancellationToken.None) >= secondBlob.Id);
		}

		[TestMethod]
		public async Task RefDelete_PublishesEligibleTargetAfterMutationAsync()
		{
			await SetupAsync();
			(IHashedBlobRef target, ObjectId targetId) = await WriteBlobWithMetadataAsync();
			await AdvanceGcWatermarkAsync();
			RefName name = new RefName("delete");
			await Store.AddRefAsync(name, target);

			await Store.RemoveRefAsync(name);

			Assert.IsNull(await FindRefDocumentAsync(name));
			Assert.IsTrue((await GetCheckSetAsync()).Contains(targetId));
		}

		[TestMethod]
		public async Task RefReplacement_PublishesOnlyDisplacedTargetAsync()
		{
			await SetupAsync();
			(IHashedBlobRef first, ObjectId firstId) = await WriteBlobWithMetadataAsync();
			(IHashedBlobRef second, ObjectId secondId) = await WriteBlobWithMetadataAsync();
			await AdvanceGcWatermarkAsync();
			RefName name = new RefName("replace");
			await Store.AddRefAsync(name, first);

			await Store.AddRefAsync(name, second);

			RefInfo refInfo = Deref(await FindRefDocumentAsync(name));
			Assert.AreEqual(secondId, refInfo.TargetBlobId);
			HashSet<ObjectId> queued = await GetCheckSetAsync();
			Assert.IsTrue(queued.Contains(firstId));
			Assert.IsFalse(queued.Contains(secondId));
		}

		[TestMethod]
		public async Task RefReplacement_WithSameTarget_DoesNotPublishAsync()
		{
			await SetupAsync();
			(IHashedBlobRef target, ObjectId targetId) = await WriteBlobWithMetadataAsync();
			await AdvanceGcWatermarkAsync();
			RefName name = new RefName("same-target");
			await Store.AddRefAsync(name, target);

			await Store.AddRefAsync(name, target);

			Assert.IsNull(await GetCheckScoreAsync(targetId));
		}

		[TestMethod]
		public async Task RefHandoff_LeavesYoungTargetsForIngestionAsync()
		{
			await SetupAsync();
			(IHashedBlobRef old, ObjectId oldId) = await WriteBlobWithMetadataAsync();
			await AdvanceGcWatermarkAsync();
			StorageService.BlobInfo young = await AddYoungMetadataBlobAsync("young-target");
			await Store.AddRefAsync(new RefName("old"), old);
			await Store.AddRefAsync(new RefName("young"), Store.CreateBlobRef(IoHash.Zero, new BlobLocator($"{young.Locator}#0")));

			await Store.RemoveRefAsync(new RefName("old"));
			await Store.RemoveRefAsync(new RefName("young"));

			HashSet<ObjectId> queued = await GetCheckSetAsync();
			Assert.IsTrue(queued.Contains(oldId));
			Assert.IsFalse(queued.Contains(young.Id));

			Clock.UtcNow += TimeSpan.FromHours(13);
			await TickBlobsAsync();
			Assert.IsTrue((await GetCheckSetAsync()).Contains(young.Id));
		}

		[TestMethod]
		public async Task Cascade_LeavesYoungChildrenForIngestionAsync()
		{
			await SetupAsync();
			await AdvanceGcWatermarkAsync();
			StorageService.BlobInfo child = await AddYoungMetadataBlobAsync("young-child");
			StorageService.BlobInfo parent = await AddMetadataBlobAsync("old-parent", child.Locator);
			await StorageService.PublishGcChecksAsync(NamespaceId, [parent.Id], GcQueueSource.Ingestion, CancellationToken.None);

			await TickGcAsync();

			Assert.IsFalse(await BlobExistsAsync(parent.Id));
			Assert.IsTrue(await BlobExistsAsync(child.Id));
			Assert.AreEqual(0, (await GetCheckSetAsync()).Count);

			Clock.UtcNow += TimeSpan.FromHours(13);
			await TickBlobsAsync();
			await TickGcAsync();
			Assert.IsFalse(await BlobExistsAsync(child.Id));
		}

		[TestMethod]
		public async Task RefHandoff_FailedScanResetStillPublishesDisplacedTargetAsync()
		{
			await SetupAsync();
			(IHashedBlobRef target, ObjectId targetId) = await WriteBlobWithMetadataAsync();
			RefName name = new RefName("reset-handoff");
			await Store.AddRefAsync(name, target);
			await AdvanceGcWatermarkAsync();
			await RequestGcResetAsync();

			RedisKey scoreKey = $"storage:{NamespaceId}:gc-score";
			await RedisDatabase.KeyDeleteAsync(scoreKey);
			await RedisDatabase.SetAddAsync(scoreKey, "invalid-score-type");
			try
			{
				await Assert.ThrowsExactlyAsync<RedisServerException>(async () => await TickBlobsAsync());
				Assert.AreEqual(ObjectId.Empty, await StorageService.GetGcWatermarkAsync(CancellationToken.None));
			}
			finally
			{
				await RedisDatabase.KeyDeleteAsync(scoreKey);
			}

			// Publication depends on the target's age rather than on scan progress, so a reset cannot suppress it.
			await Store.RemoveRefAsync(name);

			Assert.IsTrue((await GetCheckSetAsync()).Contains(targetId));
		}

		[TestMethod]
		public async Task RefHandoff_EvaluatesGracePeriodAtPublicationAsync()
		{
			await SetupAsync();
			(IHashedBlobRef target, ObjectId targetId) = await WriteBlobWithMetadataAsync();
			RefName name = new RefName("grace-elapsed-after-snapshot");
			await Store.AddRefAsync(name, target);
			RefInfo snapshot = Deref(await FindRefDocumentAsync(name));

			await AdvanceGcWatermarkAsync();
			await StorageService.RemoveExpiredRefAsync(snapshot, CancellationToken.None);

			Assert.IsNull(await FindRefDocumentAsync(name));
			Assert.IsTrue((await GetCheckSetAsync()).Contains(targetId));
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task RefMutation_PublicationFailureLeavesCommittedMutationAsync(bool replacing)
		{
			await SetupAsync();
			(IHashedBlobRef original, _) = await WriteBlobWithMetadataAsync();
			(IHashedBlobRef replacement, ObjectId replacementId) = await WriteBlobWithMetadataAsync();
			await AdvanceGcWatermarkAsync();
			RefName name = new RefName(replacing ? "failed-replace" : "failed-delete");
			await Store.AddRefAsync(name, original);
			RedisKey checkSetKey = StorageService.GetGcCheckSet(NamespaceId).Inner;
			RedisKey scoreKey = $"storage:{NamespaceId}:gc-score";
			long scoreBeforeMutation = (long)await RedisDatabase.StringGetAsync(scoreKey);
			await RedisDatabase.StringSetAsync(checkSetKey, "invalid-check-set");

			try
			{
				if (replacing)
				{
					await Assert.ThrowsExactlyAsync<StorageException>(async () => await Store.AddRefAsync(name, replacement));
					Assert.AreEqual(replacementId, Deref(await FindRefDocumentAsync(name)).TargetBlobId);
				}
				else
				{
					await Assert.ThrowsExactlyAsync<StorageException>(async () =>
					{
						await Store.RemoveRefAsync(name);
					});
					Assert.IsNull(await FindRefDocumentAsync(name));
				}
				Assert.AreEqual(scoreBeforeMutation + 1, (long)await RedisDatabase.StringGetAsync(scoreKey));
				Assert.AreEqual(1, StorageService.ReadAndResetGcCounters()[NamespaceId].EnqueueFailures);
			}
			finally
			{
				await RedisDatabase.KeyDeleteAsync(checkSetKey);
			}
		}

		[TestMethod]
		public async Task RefHandoff_TransientPublicationFailureRetriesSuccessfullyAsync()
		{
			await SetupAsync();
			ObjectId targetId = ObjectId.GenerateNewId();
			int attempts = 0;

			await StorageService.RetryTransientRedisFailuresAsync(cancellationToken =>
			{
				attempts++;
				if (attempts == 1)
				{
					throw new RedisConnectionException(ConnectionFailureType.SocketFailure, "Injected transient failure.");
				}
				return StorageService.PublishGcChecksAsync(NamespaceId, [targetId], GcQueueSource.Ingestion, cancellationToken);
			});

			Assert.AreEqual(2, attempts);
			Assert.IsTrue((await GetCheckSetAsync()).Contains(targetId));
		}

		[TestMethod]
		public async Task RefHandoff_TransientPublicationFailureExhaustsBoundedRetriesAsync()
		{
			int attempts = 0;

			await Assert.ThrowsExactlyAsync<RedisConnectionException>(() =>
				StorageService.RetryTransientRedisFailuresAsync(_ =>
				{
					attempts++;
					return Task.FromException(new RedisConnectionException(ConnectionFailureType.SocketFailure, "Injected transient failure."));
				}));

			Assert.AreEqual(3, attempts);
		}

		[TestMethod]
		public async Task TimedExpiry_DeletesRefAndPublishesTargetAsync()
		{
			await SetupAsync();
			(IHashedBlobRef target, ObjectId targetId) = await WriteBlobWithMetadataAsync();
			await AdvanceGcWatermarkAsync();
			RefName name = new RefName("timed-expiry");
			await Store.AddRefAsync(name, target, new RefOptions(Lifetime: TimeSpan.FromHours(1)));
			Clock.UtcNow += TimeSpan.FromHours(2);

			await TickRefsAsync();

			Assert.IsNull(await FindRefDocumentAsync(name));
			Assert.IsTrue((await GetCheckSetAsync()).Contains(targetId));
		}

		[TestMethod]
		public async Task TimedExpiry_PartialDeleteFailureStillPublishesTargetsAsync()
		{
			await SetupAsync();
			(IHashedBlobRef first, ObjectId firstId) = await WriteBlobWithMetadataAsync();
			(IHashedBlobRef second, ObjectId secondId) = await WriteBlobWithMetadataAsync();
			await Store.AddRefAsync(new RefName("partial-first"), first, new RefOptions(Lifetime: TimeSpan.FromHours(1)));
			await Store.AddRefAsync(new RefName("partial-second"), second, new RefOptions(Lifetime: TimeSpan.FromHours(1)));
			await AdvanceGcWatermarkAsync();

			// Keep real queries and perform one real deletion before simulating an ambiguous bulk-write failure.
			await using StorageService service = CreateServiceWithRefs(new TestRefCollection(StorageService.RefCollection, failBulkWrite: true));

			await Assert.ThrowsExactlyAsync<MongoException>(async () => await service.TickRefsAsync(CancellationToken.None));

			Assert.AreEqual(1, await CountRefDocumentsAsync());
			CollectionAssert.AreEquivalent(new[] { firstId, secondId }, (await GetCheckSetAsync()).ToArray());
		}

		[TestMethod]
		public async Task RefTouch_DoesNotExtendConcurrentReplacementAsync()
		{
			await SetupAsync();
			IHashedBlobRef original = await WriteBlobAsync();
			(IHashedBlobRef replacement, ObjectId replacementId) = await WriteBlobWithMetadataAsync();
			RefName name = new RefName("touch-replacement");
			await Store.AddRefAsync(name, original, new RefOptions(Lifetime: TimeSpan.FromHours(1)));
			Clock.UtcNow += TimeSpan.FromMinutes(45);
			TimeSpan replacementLifetime = TimeSpan.FromMinutes(5);
			await using StorageService service = CreateServiceWithRefs(new TestRefCollection(StorageService.RefCollection,
				beforeUpdateAsync: () => Store.AddRefAsync(name, replacement, new RefOptions(Lifetime: replacementLifetime, Extend: false))));

			await service.TryReadRefAsync(NamespaceId, name);

			RefInfo refInfo = Deref(await FindRefDocumentAsync(name));
			Assert.AreEqual(replacementId, refInfo.TargetBlobId);
			Assert.AreEqual(new BsonDateTime(Clock.UtcNow + replacementLifetime).ToUniversalTime(), refInfo.ExpiresAtUtc);
			Assert.IsNull(refInfo.Lifetime);
		}

		[TestMethod]
		public async Task TimedExpiry_PublicationFailureStillCountsDeletedRefsAsync()
		{
			await SetupAsync();
			IHashedBlobRef target = await WriteBlobAsync();
			RefName name = new RefName("expiry-handoff-failure");
			await Store.AddRefAsync(name, target, new RefOptions(Lifetime: TimeSpan.FromHours(1)));
			await AdvanceGcWatermarkAsync();
			RedisKey checkSetKey = StorageService.GetGcCheckSet(NamespaceId).Inner;
			await RedisDatabase.StringSetAsync(checkSetKey, "invalid-check-set");
			try
			{
				await Assert.ThrowsExactlyAsync<StorageException>(async () => await TickRefsAsync());
				Assert.IsNull(await FindRefDocumentAsync(name));
				Assert.AreEqual(1, StorageService.ReadAndResetGcCounters()[NamespaceId].RefsExpired);
			}
			finally
			{
				await RedisDatabase.KeyDeleteAsync(checkSetKey);
			}

			await RequestGcResetAsync();
			await TickBlobsAsync();
			await TickGcAsync();
			Assert.AreEqual(0, ObjectStore.Blobs.Count);
		}

		[TestMethod]
		public async Task ReadTriggeredExpiry_DeletesRefAndPublishesTargetAsync()
		{
			await SetupAsync();
			(IHashedBlobRef target, ObjectId targetId) = await WriteBlobWithMetadataAsync();
			await AdvanceGcWatermarkAsync();
			RefName name = new RefName("read-expiry");
			await Store.AddRefAsync(name, target, new RefOptions(Lifetime: TimeSpan.FromHours(1)));
			Clock.UtcNow += TimeSpan.FromHours(2);

			Assert.IsNull(await Store.TryReadRefAsync(name));

			Assert.IsNull(await FindRefDocumentAsync(name));
			Assert.IsTrue((await GetCheckSetAsync()).Contains(targetId));
		}

		[TestMethod]
		public async Task ReadTriggeredExpiry_PublicationFailureStillReportsMissingRefAsync()
		{
			await SetupAsync();
			IHashedBlobRef target = await WriteBlobAsync();
			RefName name = new RefName("read-expiry-handoff-failure");
			await Store.AddRefAsync(name, target, new RefOptions(Lifetime: TimeSpan.FromHours(1)));
			await AdvanceGcWatermarkAsync();
			RedisKey checkSetKey = StorageService.GetGcCheckSet(NamespaceId).Inner;
			await RedisDatabase.StringSetAsync(checkSetKey, "invalid-check-set");
			try
			{
				Assert.IsNull(await Store.TryReadRefAsync(name));
				Assert.IsNull(await FindRefDocumentAsync(name));
				Assert.AreEqual(1, StorageService.ReadAndResetGcCounters()[NamespaceId].EnqueueFailures);
			}
			finally
			{
				await RedisDatabase.KeyDeleteAsync(checkSetKey);
			}
		}

		[TestMethod]
		public async Task Expiry_StaleSnapshotDoesNotDeleteSameExpiryReplacementAsync()
		{
			await SetupAsync();
			(IHashedBlobRef original, _) = await WriteBlobWithMetadataAsync();
			(IHashedBlobRef replacement, ObjectId replacementId) = await WriteBlobWithMetadataAsync();
			await AdvanceGcWatermarkAsync();
			RefName name = new RefName("same-expiry-replacement");
			RefOptions options = new RefOptions(Lifetime: TimeSpan.FromHours(1));
			await Store.AddRefAsync(name, original, options);
			RefInfo stale = Deref(await FindRefDocumentAsync(name));
			await Store.AddRefAsync(name, replacement, options);
			await LoseCheckSetAsync();

			await StorageService.RemoveExpiredRefAsync(stale, CancellationToken.None);

			Assert.AreEqual(replacementId, Deref(await FindRefDocumentAsync(name)).TargetBlobId);
			Assert.AreEqual(0, (await GetCheckSetAsync()).Count);
		}

		[TestMethod]
		public async Task AddRef_OverLegacyTargetLayoutUsesReplacementTargetAsync()
		{
			await SetupAsync();
			IHashedBlobRef original = await WriteBlobAsync();
			IHashedBlobRef replacement = await WriteBlobAsync();
			RefName name = new RefName("legacy-layout");
			await Store.AddRefAsync(name, original);
			RefInfo refInfo = Deref(await FindRefDocumentAsync(name));
			await StorageService.RefCollection.UpdateOneAsync(
				x => x.Id == refInfo.Id,
				Builders<RefInfo>.Update
					.Set("blob", original.GetLocator().BaseLocator.ToString())
					.Set("idx", 0));

			await Store.AddRefAsync(name, replacement);

			IHashedBlobRef read = Deref(await Store.TryReadRefAsync(name));
			Assert.AreEqual(replacement.GetLocator(), read.GetLocator());
		}

		[TestMethod]
		public async Task RedisScheduler_SameBlobWithinOneMinute_ReceivesFreshScoreAsync()
		{
			await SetupAsync();
			ObjectId blobId = ObjectId.GenerateNewId();
			await StorageService.PublishGcChecksAsync(NamespaceId, [blobId], GcQueueSource.Ingestion, CancellationToken.None);
			double firstScore = await GetRequiredCheckScoreAsync(blobId);
			await StorageService.PublishGcChecksAsync(NamespaceId, [blobId, blobId], GcQueueSource.Ingestion, CancellationToken.None);
			double secondScore = await GetRequiredCheckScoreAsync(blobId);

			Assert.IsTrue(secondScore > firstScore);
			Assert.AreEqual(1, (await GetCheckSetAsync()).Count);
		}

		[TestMethod]
		public async Task RedisScheduler_ConcurrentProducers_PreserveLatestScoreAsync()
		{
			await SetupAsync();
			ObjectId blobId = ObjectId.GenerateNewId();
			RedisKey scoreKey = $"storage:{NamespaceId}:gc-score";

			for (int batch = 0; batch < 5; batch++)
			{
				Task[] publications = Enumerable.Range(0, 64)
					.Select(_ => StorageService.PublishGcChecksAsync(NamespaceId, [blobId], GcQueueSource.Ingestion, CancellationToken.None))
					.ToArray();
				await Task.WhenAll(publications);
				long latestAllocatedScore = (long)await RedisDatabase.StringGetAsync(scoreKey);
				Assert.AreEqual((double)latestAllocatedScore, await GetCheckScoreAsync(blobId));
			}
		}

		[TestMethod]
		public async Task RedisScheduler_OldAcknowledgmentPreservesNewPublicationAsync()
		{
			await SetupAsync();
			ObjectId blobId = ObjectId.GenerateNewId();
			await StorageService.PublishGcChecksAsync(NamespaceId, [blobId], GcQueueSource.Ingestion, CancellationToken.None);
			double oldScore = await GetRequiredCheckScoreAsync(blobId);
			await StorageService.PublishGcChecksAsync(NamespaceId, [blobId], GcQueueSource.Ingestion, CancellationToken.None);
			double newScore = await GetRequiredCheckScoreAsync(blobId);

			Assert.IsFalse(await StorageService.RemoveGcCheckIfScoreMatchesAsync(NamespaceId, blobId, oldScore, CancellationToken.None));
			Assert.AreEqual(newScore, await GetCheckScoreAsync(blobId));
			Assert.IsTrue(await StorageService.RemoveGcCheckIfScoreMatchesAsync(NamespaceId, blobId, newScore, CancellationToken.None));
			Assert.IsNull(await GetCheckScoreAsync(blobId));
			Assert.IsFalse(await StorageService.RemoveGcCheckIfScoreMatchesAsync(NamespaceId, blobId, newScore, CancellationToken.None));
		}

		[TestMethod]
		public async Task RedisScheduler_AcknowledgesExactLegacyFractionalScoreAsync()
		{
			await SetupAsync();
			ObjectId blobId = ObjectId.GenerateNewId();
			double score = Math.BitIncrement(30000000.0);
			await RedisDatabase.SortedSetAddAsync(StorageService.GetGcCheckSet(NamespaceId), blobId, score);

			Assert.IsFalse(await StorageService.RemoveGcCheckIfScoreMatchesAsync(NamespaceId, blobId, 30000000.0, CancellationToken.None));
			Assert.AreEqual(score, await GetCheckScoreAsync(blobId));
			Assert.IsTrue(await StorageService.RemoveGcCheckIfScoreMatchesAsync(NamespaceId, blobId, score, CancellationToken.None));
		}

		[TestMethod]
		public async Task RedisScheduler_CounterLossDoesNotReuseQueuedGenerationAsync()
		{
			await SetupAsync();
			ObjectId blobId = ObjectId.GenerateNewId();
			await StorageService.PublishGcChecksAsync(NamespaceId, [blobId], GcQueueSource.Ingestion, CancellationToken.None);
			double firstScore = await GetRequiredCheckScoreAsync(blobId);
			await StorageService.PublishGcChecksAsync(NamespaceId, [blobId], GcQueueSource.Ingestion, CancellationToken.None);
			double secondScore = await GetRequiredCheckScoreAsync(blobId);
			await RedisDatabase.KeyDeleteAsync($"storage:{NamespaceId}:gc-score");

			await StorageService.PublishGcChecksAsync(NamespaceId, [blobId], GcQueueSource.Ingestion, CancellationToken.None);

			Assert.IsTrue(await GetRequiredCheckScoreAsync(blobId) > secondScore);
			Assert.IsFalse(await StorageService.RemoveGcCheckIfScoreMatchesAsync(NamespaceId, blobId, firstScore, CancellationToken.None));
		}

		[TestMethod]
		public async Task RedisScheduler_LargePublication_QueuesEveryBlobAsync()
		{
			await SetupAsync();
			ObjectId[] blobIds = Enumerable.Range(0, 1200).Select(_ => ObjectId.GenerateNewId()).ToArray();

			await StorageService.PublishGcChecksAsync(NamespaceId, blobIds, GcQueueSource.Ingestion, CancellationToken.None);

			HashSet<ObjectId> queuedBlobIds = await GetCheckSetAsync();
			Assert.AreEqual(blobIds.Length, queuedBlobIds.Count);
			Assert.IsTrue(queuedBlobIds.SetEquals(blobIds));
		}

		[TestMethod]
		public async Task DeferredDrain_ReadPreservesEntriesAndRemovesOnlyAcknowledgedIdsAsync()
		{
			await SetupAsync();
			ObjectId firstId = ObjectId.GenerateNewId();
			ObjectId secondId = ObjectId.GenerateNewId();
			await RedisDatabase.SetAddAsync(StorageService.GetDeferredScanSet(NamespaceId), [firstId, secondId]);

			List<ObjectId> deferred = await StorageService.ReadDeferredBlobsAsync(NamespaceId, CancellationToken.None);
			Assert.AreEqual(2, deferred.Count);
			Assert.AreEqual(2, (await GetDeferredSetAsync()).Count);
			await StorageService.RequeueDeferredBlobsAsync(NamespaceId, [firstId], CancellationToken.None);

			HashSet<ObjectId> queued = await GetCheckSetAsync();
			HashSet<ObjectId> remaining = await GetDeferredSetAsync();
			Assert.IsTrue(queued.Contains(firstId));
			Assert.IsFalse(queued.Contains(secondId));
			Assert.IsFalse(remaining.Contains(firstId));
			Assert.IsTrue(remaining.Contains(secondId));
		}

		[TestMethod]
		public async Task DeferredDrain_PublicationFailurePreservesDeferredEntriesAsync()
		{
			await SetupAsync();
			ObjectId blobId = ObjectId.GenerateNewId();
			await RedisDatabase.SetAddAsync(StorageService.GetDeferredScanSet(NamespaceId), blobId);
			RedisKey checkSetKey = StorageService.GetGcCheckSet(NamespaceId).Inner;
			await RedisDatabase.StringSetAsync(checkSetKey, "invalid-check-set");

			try
			{
				await Assert.ThrowsExactlyAsync<RedisServerException>(async () =>
					await StorageService.RequeueDeferredBlobsAsync(NamespaceId, [blobId], CancellationToken.None));
				Assert.IsTrue((await GetDeferredSetAsync()).Contains(blobId));
			}
			finally
			{
				await RedisDatabase.KeyDeleteAsync(checkSetKey);
			}

			await StorageService.RequeueDeferredBlobsAsync(NamespaceId, [blobId], CancellationToken.None);
			Assert.IsTrue((await GetCheckSetAsync()).Contains(blobId));
			Assert.AreEqual(0, (await GetDeferredSetAsync()).Count);
		}

		[TestMethod]
		public async Task DeferredDrain_DuplicateReplayGetsFreshGenerationAsync()
		{
			await SetupAsync();
			ObjectId blobId = ObjectId.GenerateNewId();
			await RedisDatabase.SetAddAsync(StorageService.GetDeferredScanSet(NamespaceId), blobId);
			await StorageService.PublishGcChecksAsync(NamespaceId, [blobId], GcQueueSource.Ingestion, CancellationToken.None);
			double firstScore = await GetRequiredCheckScoreAsync(blobId);

			await StorageService.RequeueDeferredBlobsAsync(NamespaceId, [blobId], CancellationToken.None);

			Assert.IsTrue(await GetRequiredCheckScoreAsync(blobId) > firstScore);
			Assert.AreEqual(0, (await GetDeferredSetAsync()).Count);
		}

		[TestMethod]
		public async Task DeferredDrain_IsolationToggleOffStillDrainsAsync()
		{
			await SetupAsync(config => config.EnablePerNamespaceQueueIsolation = true);
			await TickGcAsync();
			ObjectId blobId = ObjectId.GenerateNewId();
			await RedisDatabase.SetAddAsync(StorageService.GetDeferredScanSet(NamespaceId), blobId);
			await UpdateConfigAsync(globalConfig =>
			{
				StorageConfig config = (StorageConfig)globalConfig.Plugins[new PluginName("storage")];
				config.EnablePerNamespaceQueueIsolation = false;
			});

			await TickBlobsAsync();

			Assert.IsTrue((await GetCheckSetAsync()).Contains(blobId));
			Assert.AreEqual(0, (await GetDeferredSetAsync()).Count);
		}

		[TestMethod]
		public async Task Ingestion_IsolatesBackedUpNamespaceAndAdvancesOthersAsync()
		{
			NamespaceId secondNamespaceId = new NamespaceId("second");
			await SetupAsync(config =>
			{
				config.GcQueueLimit = 1;
				config.EnablePerNamespaceQueueIsolation = true;
				config.Namespaces.Add(new NamespaceConfig { Id = secondNamespaceId, Backend = BackendId, GcDelayHrs = 0.0 });
			});

			StorageService.BlobInfo oldFirst = await AddMetadataBlobAsync("old-first");
			StorageService.BlobInfo oldSecond = await AddMetadataBlobAsync("old-second");
			await AdvanceGcWatermarkAsync();
			await StorageService.PublishGcChecksAsync(NamespaceId, [oldFirst.Id, oldSecond.Id], GcQueueSource.Ingestion, CancellationToken.None);
			StorageService.BlobInfo deferredBlob = await AddMetadataBlobAsync("deferred-new");
			StorageService.BlobInfo otherNamespaceBlob = await StorageService.AddBlobAsync(secondNamespaceId, new BlobLocator("other-new"), []);
			Clock.UtcNow += TimeSpan.FromHours(13);

			await TickBlobsAsync();

			Assert.IsTrue((await GetDeferredSetAsync()).Contains(deferredBlob.Id));
			Assert.IsNull(await GetCheckScoreAsync(deferredBlob.Id));
			Assert.IsNotNull(await RedisDatabase.SortedSetScoreAsync(StorageService.GetGcCheckSet(secondNamespaceId), otherNamespaceBlob.Id));
			Assert.IsTrue(await StorageService.GetGcWatermarkAsync(CancellationToken.None) >= otherNamespaceBlob.Id);
		}

		StorageService CreateServiceWithRefs(IMongoCollection<RefInfo> refs)
		{
			Mock<IMongoService> mongo = new Mock<IMongoService>();
			mongo.Setup(x => x.GetCollection<StorageService.BlobInfo>("Storage.Blobs", It.IsAny<IEnumerable<MongoIndex<StorageService.BlobInfo>>>()))
				.Returns(StorageService.BlobCollection);
			mongo.Setup(x => x.GetCollection<RefInfo>("Storage.Refs", It.IsAny<IEnumerable<MongoIndex<RefInfo>>>()))
				.Returns(refs);
			return ActivatorUtilities.CreateInstance<StorageService>(ServiceProvider, mongo.Object);
		}

		sealed class TestRefCollection(IMongoCollection<RefInfo> inner, bool failBulkWrite = false, Func<Task>? beforeUpdateAsync = null)
			: MongoTracingCollection<RefInfo>(inner, Task.CompletedTask), IMongoCollection<RefInfo>
		{
			async Task<BulkWriteResult<RefInfo>> IMongoCollection<RefInfo>.BulkWriteAsync(
				IEnumerable<WriteModel<RefInfo>> requests, BulkWriteOptions options, CancellationToken cancellationToken)
			{
				if (failBulkWrite)
				{
					await base.BulkWriteAsync(requests.Take(1), options, cancellationToken);
					throw new MongoException("Injected partial expiry failure.");
				}
				return await base.BulkWriteAsync(requests, options, cancellationToken);
			}

			async Task<UpdateResult> IMongoCollection<RefInfo>.UpdateOneAsync(
				FilterDefinition<RefInfo> filter, UpdateDefinition<RefInfo> update, UpdateOptions options, CancellationToken cancellationToken)
			{
				if (beforeUpdateAsync != null)
				{
					await beforeUpdateAsync();
				}
				return await base.UpdateOneAsync(filter, update, options, cancellationToken);
			}
		}
	}
}
