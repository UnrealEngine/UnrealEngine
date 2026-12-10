// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.ObjectStores;
using EpicGames.Redis;
using HordeServer.Plugins;
using HordeServer.Server;
using HordeServer.Storage;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.DependencyInjection.Extensions;
using MongoDB.Bson;
using MongoDB.Driver;
using StackExchange.Redis;

namespace HordeServer.Tests.Storage
{
	using BlobInfo = StorageService.BlobInfo;
	using RefInfo = StorageService.RefInfo;

	[TestClass]
	[DoNotParallelize]
	public class GcServiceTests : GcTestSetup
	{
		protected FaultingObjectStore FaultingStore => ServiceProvider.GetRequiredService<FaultingObjectStore>();
		protected override MemoryObjectStore ObjectStore => FaultingStore.Inner;

		protected override void ConfigureServices(IServiceCollection services)
		{
			base.ConfigureServices(services);
			services.RemoveAll<IObjectStoreFactory>();
			services.AddSingleton<FaultingObjectStore>();
			services.AddSingleton<IObjectStoreFactory>(serviceProvider =>
				new FixedObjectStoreFactory(serviceProvider.GetRequiredService<FaultingObjectStore>()));
		}

		[TestMethod]
		public async Task CreateBasicTreeAsync()
		{
			await SetupAsync();
			Random random = new Random(0);
			IHashedBlobRef[] blobs = await CreateTestDataAsync(Store, 30, 50, 30, 5, random);
			HashSet<IBlobRef> roots = new HashSet<IBlobRef>();
			for (int idx = 0; idx < 10; idx++)
			{
				int blobIdx = (int)(random.NextDouble() * blobs.Length);
				if (roots.Add(blobs[blobIdx]))
				{
					await Store.AddRefAsync(new RefName($"ref-{idx}"), blobs[blobIdx]);
				}
			}

			HashSet<BlobLocator> nodes = await FindNodesAsync(Store, roots);
			await Clock.AdvanceAsync(TimeSpan.FromDays(1.0));
			ObjectKey[] remaining = ObjectStore.Blobs.Keys.ToArray();
			Assert.AreEqual(nodes.Count, remaining.Length);

			HashSet<ObjectKey> nodePaths = new HashSet<ObjectKey>(nodes.Select(x => StorageService.GetObjectKey(x.BaseLocator)));
			Assert.IsTrue(remaining.All(x => nodePaths.Contains(x)));
		}

		[TestMethod]
		public async Task Metrics_CountPublishedAndCheckedEntriesAsync()
		{
			await SetupAsync();
			(IHashedBlobRef kept, ObjectId keptId) = await WriteBlobWithMetadataAsync();
			await Store.AddRefAsync(new RefName("kept"), kept);
			ObjectId garbageId = (await WriteBlobWithMetadataAsync()).Id;
			await StorageService.BlobCollection.UpdateOneAsync(x => x.Id == garbageId, Builders<BlobInfo>.Update.Set(x => x.Length, 123));
			await AdvanceGcWatermarkAsync();
			using MetricRecorder recorder = new MetricRecorder(Meter, "horde.gc.");

			await StorageService.PublishGcChecksAsync(NamespaceId, [keptId, garbageId, ObjectId.GenerateNewId()], GcQueueSource.Ingestion, CancellationToken.None);
			await StorageService.PublishGcChecksAsync(NamespaceId, [keptId], GcQueueSource.Cascade, CancellationToken.None);
			await TickGcAsync();

			Assert.AreEqual(3.0, Sum(recorder, "horde.gc.queue.published", ("source", "Ingestion"), ("kind", "new")));
			Assert.AreEqual(1.0, Sum(recorder, "horde.gc.queue.published", ("source", "Cascade"), ("kind", "republished")));
			Assert.AreEqual(1.0, Sum(recorder, "horde.gc.queue.checked", ("result", "deleted")));
			Assert.AreEqual(1.0, Sum(recorder, "horde.gc.queue.checked", ("result", "referenced")));
			Assert.AreEqual(1.0, Sum(recorder, "horde.gc.queue.checked", ("result", "already_gone")));
			Assert.AreEqual(3.0, Sum(recorder, "horde.gc.queue.removed"));
			Assert.AreEqual(123.0, Sum(recorder, "horde.gc.bytes.freed"));
			Assert.AreEqual("completed", recorder.Get("horde.gc.sweep.duration").Single().GetTag("outcome"));

			// Rare-event series start at zero, so a later first event has a baseline
			Assert.AreEqual(0.0, Sum(recorder, "horde.gc.sweep.errors", ("namespace", NamespaceId.ToString())));
			Assert.AreEqual(1, recorder.Get("horde.gc.sweep.errors").Count);
			Assert.AreEqual(0.0, Sum(recorder, "horde.gc.object.delete.failures", ("namespace", NamespaceId.ToString())));
			CollectionAssert.AreEquivalent(new[] { "publish", "defer", "requeue", "child_cascade", "post_commit_handoff" }, recorder.Get("horde.gc.enqueue.failures").Select(x => x.GetTag("operation")).ToArray());
			CollectionAssert.AreEquivalent(new[] { "Queue", "TotalRate", "Capacity" }, recorder.Get("horde.gc.repair.admission.throttled").Select(x => x.GetTag("reason")).ToArray());
		}

		static double Sum(MetricRecorder recorder, string name, params (string Key, string Value)[] tags)
			=> recorder.Get(name).Where(x => tags.All(tag => x.GetTag(tag.Key) == tag.Value)).Sum(x => x.Value);

		[TestMethod]
		public async Task RemoveRefs_CollectsWholeGraphAsync()
		{
			await SetupAsync();
			IHashedBlobRef leaf = await WriteBlobAsync();
			IHashedBlobRef middle = await WriteBlobAsync(leaf);
			IHashedBlobRef root = await WriteBlobAsync(middle);
			await Store.AddRefAsync(new RefName("root-ref"), root);

			ObjectId leafId = (await FindBlobAsync(leaf)).Id;
			ObjectId middleId = (await FindBlobAsync(middle)).Id;
			ObjectId rootId = (await FindBlobAsync(root)).Id;
			await AdvanceGcWatermarkAsync();

			await Store.RemoveRefAsync(new RefName("root-ref"));
			Assert.IsNull(await FindRefDocumentAsync(new RefName("root-ref")));
			Assert.IsNull(await Store.TryReadRefAsync(new RefName("root-ref")));
			Assert.IsFalse(await StorageService.IsBlobReferencedAsync(rootId));
			Assert.IsTrue((await GetCheckSetAsync()).Contains(rootId));

			for (int idx = 0; idx < 3; idx++)
			{
				await TickGcAsync();
			}

			Assert.IsFalse(await BlobExistsAsync(rootId));
			Assert.IsFalse(await BlobExistsAsync(middleId));
			Assert.IsFalse(await BlobExistsAsync(leafId));
			Assert.AreEqual(0, ObjectStore.Blobs.Count);
			Assert.AreEqual(0, await CountRefDocumentsAsync());
		}

		[TestMethod]
		public async Task RemoveSomeRefs_SharedSubgraphSurvivesAsync()
		{
			await SetupAsync();
			IHashedBlobRef shared = await WriteBlobAsync();
			IHashedBlobRef keptRoot = await WriteBlobAsync(shared);
			IHashedBlobRef removedRoot = await WriteBlobAsync(shared);
			await Store.AddRefAsync(new RefName("kept"), keptRoot);
			await Store.AddRefAsync(new RefName("removed"), removedRoot);

			ObjectId sharedId = (await FindBlobAsync(shared)).Id;
			ObjectId keptRootId = (await FindBlobAsync(keptRoot)).Id;
			ObjectId removedRootId = (await FindBlobAsync(removedRoot)).Id;
			await AdvanceGcWatermarkAsync();
			await Store.RemoveRefAsync(new RefName("removed"));

			for (int idx = 0; idx < 3; idx++)
			{
				await TickGcAsync();
			}

			Assert.IsFalse(await BlobExistsAsync(removedRootId));
			Assert.IsTrue(await BlobExistsAsync(keptRootId));
			Assert.IsTrue(await BlobExistsAsync(sharedId));
			Assert.AreEqual(2, ObjectStore.Blobs.Count);
			Assert.IsTrue(ObjectStore.Blobs.ContainsKey(GetObjectKey(keptRoot)));
			Assert.IsTrue(ObjectStore.Blobs.ContainsKey(GetObjectKey(shared)));
			Assert.IsNotNull(await Store.TryReadRefAsync(new RefName("kept")));
			Assert.IsNull(await Store.TryReadRefAsync(new RefName("removed")));
		}

		[TestMethod]
		public async Task VerificationOnly_PreservesObjectsAndMetadataAsync()
		{
			await SetupAsync(configure: config =>
			{
				config.EnableGc = false;
				config.EnableGcVerification = true;
			});

			IHashedBlobRef child = await WriteBlobAsync();
			IHashedBlobRef parent = await WriteBlobAsync(child);
			ObjectId childId = (await FindBlobAsync(child)).Id;
			ObjectId parentId = (await FindBlobAsync(parent)).Id;
			await AdvanceGcWatermarkAsync();
			await StorageService.PublishGcChecksAsync(NamespaceId, [parentId], GcQueueSource.Ingestion, CancellationToken.None);
			await TickGcAsync();
			await TickGcAsync();

			Assert.IsTrue(await BlobExistsAsync(parentId));
			Assert.IsTrue(await BlobExistsAsync(childId));
			Assert.AreEqual(2, ObjectStore.Blobs.Count);
			Assert.AreEqual(0, (await GetCheckSetAsync()).Count);
			Assert.IsTrue((await StorageService.GetBlobAsync(parentId))!.GcVersion > 0);
			Assert.AreEqual(0, (await StorageService.GetBlobAsync(childId))!.GcVersion);
		}

		[TestMethod]
		public async Task BackendDeleteFailure_RetainsObjectMetadataAndQueueForRetryAsync()
		{
			await SetupAsync();
			IHashedBlobRef target = await WriteBlobAsync();
			BlobInfo blobInfo = await FindBlobAsync(target);
			await AdvanceGcWatermarkAsync();
			await StorageService.PublishGcChecksAsync(NamespaceId, [blobInfo.Id], GcQueueSource.Ingestion, CancellationToken.None);
			FaultingStore.NextDeleteException = new IOException("Injected delete failure.");

			await TickGcAsync();

			Assert.IsTrue(await BlobExistsAsync(blobInfo.Id));
			Assert.IsTrue(ObjectStore.Blobs.ContainsKey(GetObjectKey(target)));
			Assert.IsTrue((await GetCheckSetAsync()).Contains(blobInfo.Id));

			await TickGcAsync();
			Assert.IsFalse(await BlobExistsAsync(blobInfo.Id));
			Assert.IsFalse(ObjectStore.Blobs.ContainsKey(GetObjectKey(target)));
			Assert.IsFalse((await GetCheckSetAsync()).Contains(blobInfo.Id));
		}

		[TestMethod]
		public async Task BackendCancellationWithoutSweepCancellation_RetriesInsteadOfHangingAsync()
		{
			await SetupAsync(config => config.GcWorkerCount = 1);
			(_, ObjectId targetId) = await WriteBlobWithMetadataAsync();
			await AdvanceGcWatermarkAsync();
			await StorageService.PublishGcChecksAsync(NamespaceId, [targetId], GcQueueSource.Ingestion, CancellationToken.None);
			FaultingStore.NextDeleteException = new OperationCanceledException("Injected backend timeout.");
			Clock.UtcNow += TimeSpan.FromHours(1);

			using CancellationTokenSource cancellationSource = new CancellationTokenSource(TimeSpan.FromSeconds(5));
			await StorageService.TickGcAsync(cancellationSource.Token);

			Assert.IsFalse(cancellationSource.IsCancellationRequested);
			Assert.IsTrue(await BlobExistsAsync(targetId));
			Assert.IsTrue((await GetCheckSetAsync()).Contains(targetId));
			await TickGcAsync();
			Assert.IsFalse(await BlobExistsAsync(targetId));
			Assert.AreEqual(0, (await GetCheckSetAsync()).Count);
		}

		[TestMethod]
		public async Task CancellationAfterObjectDelete_RetriesMissingObjectAndRemovesMetadataAsync()
		{
			await SetupAsync();
			IHashedBlobRef target = await WriteBlobAsync();
			BlobInfo blobInfo = await FindBlobAsync(target);
			await AdvanceGcWatermarkAsync();
			await StorageService.PublishGcChecksAsync(NamespaceId, [blobInfo.Id], GcQueueSource.Ingestion, CancellationToken.None);

			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			FaultingStore.AfterNextDeleteAsync = async () =>
			{
				await cancellationSource.CancelAsync();
			};
			Clock.UtcNow += TimeSpan.FromHours(1.0);
			try
			{
				await StorageService.TickGcAsync(cancellationSource.Token);
			}
			catch (OperationCanceledException)
			{
			}

			Assert.IsTrue(await BlobExistsAsync(blobInfo.Id));
			Assert.IsFalse(ObjectStore.Blobs.ContainsKey(GetObjectKey(target)));
			Assert.IsTrue((await GetCheckSetAsync()).Contains(blobInfo.Id));

			await TickGcAsync();
			Assert.IsFalse(await BlobExistsAsync(blobInfo.Id));
			Assert.IsFalse((await GetCheckSetAsync()).Contains(blobInfo.Id));
		}

		[TestMethod]
		public async Task ChildPublicationFailure_CanBeRepairedByReplayingChildMetadataAsync()
		{
			await SetupAsync();
			IHashedBlobRef child = await WriteBlobAsync();
			IHashedBlobRef parent = await WriteBlobAsync(child);
			ObjectId childId = (await FindBlobAsync(child)).Id;
			ObjectId parentId = (await FindBlobAsync(parent)).Id;
			await AdvanceGcWatermarkAsync();
			await StorageService.PublishGcChecksAsync(NamespaceId, [parentId], GcQueueSource.Ingestion, CancellationToken.None);

			RedisKey scoreKey = $"storage:{NamespaceId}:gc-score";
			FaultingStore.AfterNextDeleteAsync = async () =>
			{
				await RedisDatabase.KeyDeleteAsync(scoreKey);
				await RedisDatabase.SetAddAsync(scoreKey, "invalid-score-type");
			};
			try
			{
				await TickGcAsync();
			}
			finally
			{
				await RedisDatabase.KeyDeleteAsync(scoreKey);
			}

			Assert.IsFalse(await BlobExistsAsync(parentId));
			Assert.IsFalse(ObjectStore.Blobs.ContainsKey(GetObjectKey(parent)));
			Assert.IsTrue(await BlobExistsAsync(childId));
			Assert.IsTrue(ObjectStore.Blobs.ContainsKey(GetObjectKey(child)));
			Assert.IsTrue((await GetCheckSetAsync()).Contains(parentId));
			Assert.AreEqual(1, StorageService.ReadAndResetGcCounters()[NamespaceId].BlobsDeleted);

			await StorageService.PublishGcChecksAsync(NamespaceId, [childId], GcQueueSource.Ingestion, CancellationToken.None);
			await TickGcAsync();
			Assert.IsFalse(await BlobExistsAsync(childId));
			Assert.IsFalse(ObjectStore.Blobs.ContainsKey(GetObjectKey(child)));
		}

		[TestMethod]
		public async Task MixedBatch_DeletesOnlyUnreferencedBlobsAndAcksEveryEntryAsync()
		{
			await SetupAsync(config => config.GcWorkerCount = 1);
			(IHashedBlobRef imported, ObjectId importedId) = await WriteBlobWithMetadataAsync();
			(IHashedBlobRef importer, ObjectId importerId) = await WriteBlobWithMetadataAsync(imported);
			await Store.AddRefAsync(new RefName("importer"), importer);
			(IHashedBlobRef unreferenced, ObjectId unreferencedId) = await WriteBlobWithMetadataAsync();
			await AdvanceGcWatermarkAsync();
			ObjectId missingId = ObjectId.GenerateNewId();
			await StorageService.PublishGcChecksAsync(NamespaceId, [importedId, importerId, unreferencedId, missingId], GcQueueSource.Ingestion, CancellationToken.None);

			await TickGcAsync();

			Assert.IsTrue(await BlobExistsAsync(importedId));
			Assert.IsTrue(await BlobExistsAsync(importerId));
			Assert.IsTrue(ObjectStore.Blobs.ContainsKey(GetObjectKey(imported)));
			Assert.IsTrue(ObjectStore.Blobs.ContainsKey(GetObjectKey(importer)));
			Assert.IsFalse(await BlobExistsAsync(unreferencedId));
			Assert.IsFalse(ObjectStore.Blobs.ContainsKey(GetObjectKey(unreferenced)));
			Assert.AreEqual(0, (await GetCheckSetAsync()).Count);
			Assert.AreEqual(4, StorageService.ReadAndResetGcCounters()[NamespaceId].BlobsChecked);
		}

		[TestMethod]
		public async Task ScoreChangedDuringCheck_EntryIsCheckedAgainAsync()
		{
			await SetupAsync(config => config.GcWorkerCount = 1);
			(_, ObjectId targetId) = await WriteBlobWithMetadataAsync();
			await AdvanceGcWatermarkAsync();
			await StorageService.PublishGcChecksAsync(NamespaceId, [targetId], GcQueueSource.Ingestion, CancellationToken.None);
			FaultingStore.AfterNextDeleteAsync = () => StorageService.PublishGcChecksAsync(NamespaceId, [targetId], GcQueueSource.Ingestion, CancellationToken.None);

			await TickGcAsync();

			Assert.IsFalse(await BlobExistsAsync(targetId));
			Assert.AreEqual(0, (await GetCheckSetAsync()).Count);
			(long blobsDeleted, long blobsChecked, _, _, _, _, _) = StorageService.ReadAndResetGcCounters()[NamespaceId];
			Assert.AreEqual(1, blobsDeleted);
			Assert.AreEqual(2, blobsChecked);
		}

		[TestMethod]
		public async Task ParentAndChildQueuedTogether_ChildIsCollectedInSameSweepAsync()
		{
			// The child looks referenced until its parent is deleted. The cascade then gives it a new generation, so the ack of the
			// generation it was checked under must not remove it.
			await SetupAsync();
			(IHashedBlobRef child, ObjectId childId) = await WriteBlobWithMetadataAsync();
			(_, ObjectId parentId) = await WriteBlobWithMetadataAsync(child);
			await AdvanceGcWatermarkAsync();
			await StorageService.PublishGcChecksAsync(NamespaceId, [childId, parentId], GcQueueSource.Ingestion, CancellationToken.None);

			await TickGcAsync();

			Assert.IsFalse(await BlobExistsAsync(parentId));
			Assert.IsFalse(await BlobExistsAsync(childId));
			Assert.AreEqual(0, ObjectStore.Blobs.Count);
			Assert.AreEqual(0, (await GetCheckSetAsync()).Count);
		}

		static async Task<HashSet<BlobLocator>> FindNodesAsync(IStorageNamespace store, IEnumerable<IBlobRef> roots)
		{
			HashSet<BlobLocator> nodes = new HashSet<BlobLocator>();
			await FindNodesAsync(store, roots, nodes);
			return nodes;
		}

		static async Task FindNodesAsync(IStorageNamespace store, IEnumerable<IBlobRef> roots, HashSet<BlobLocator> nodes)
		{
			foreach (IBlobRef root in roots)
			{
				BlobLocator locator = root.GetLocator();
				if (nodes.Add(locator))
				{
					using BlobData data = await root.ReadBlobDataAsync();
					await FindNodesAsync(store, data.Imports, nodes);
				}
			}
		}

		static async ValueTask<IHashedBlobRef[]> CreateTestDataAsync(IStorageNamespace store, int numRoots, int numInterior, int numLeaves, int avgChildren, Random random)
		{
			int firstInterior = numRoots;
			int firstLeaf = firstInterior + numInterior;
			int numNodes = firstLeaf + numLeaves;
			List<int>[] children = new List<int>[numNodes];
			for (int idx = 0; idx < numNodes; idx++)
			{
				children[idx] = new List<int>();
			}

			if (numRoots < numNodes)
			{
				double maxParents = ((numRoots + numInterior) * avgChildren) / (numInterior + numLeaves);
				for (int idx = numRoots; idx < numNodes; idx++)
				{
					int numParents = 1 + (int)(random.NextDouble() * maxParents);
					for (; numParents > 0; numParents--)
					{
						int parentIdx = Math.Min((int)(random.NextDouble() * Math.Min(idx, numRoots + numInterior)), idx - 1);
						children[parentIdx].Add(idx);
					}
				}
			}

			IHashedBlobRef[] handles = new IHashedBlobRef[children.Length];
			for (int idx = numNodes - 1; idx >= 0; idx--)
			{
				await using IBlobWriter writer = store.CreateBlobWriter("gctest");
				foreach (int childIdx in children[idx])
				{
					writer.WriteBlobRef(handles[childIdx]);
				}
				handles[idx] = await writer.CompleteAsync<object>(BlobType);
			}
			return handles;
		}

		sealed class FixedObjectStoreFactory(IObjectStore store) : IObjectStoreFactory
		{
			public IObjectStore CreateObjectStore(BackendConfig backendConfig) => store;
		}

		protected sealed class FaultingObjectStore : IObjectStore
		{
			public MemoryObjectStore Inner { get; } = new MemoryObjectStore();
			public HashSet<ObjectKey> FailingKeys { get; } = new HashSet<ObjectKey>();
			public Exception? NextDeleteException { get; set; }
			public Func<Task>? AfterNextDeleteAsync { get; set; }
			public bool SupportsRedirects => Inner.SupportsRedirects;

			public Task<Stream> OpenAsync(ObjectKey key, int offset, int? length, CancellationToken cancellationToken = default)
				=> Inner.OpenAsync(key, offset, length, cancellationToken);
			public Task<IReadOnlyMemoryOwner<byte>> ReadAsync(ObjectKey key, int offset, int? length, CancellationToken cancellationToken = default)
				=> Inner.ReadAsync(key, offset, length, cancellationToken);
			public Task WriteAsync(ObjectKey key, Stream stream, CancellationToken cancellationToken = default)
				=> Inner.WriteAsync(key, stream, cancellationToken);
			public Task<bool> ExistsAsync(ObjectKey key, CancellationToken cancellationToken = default)
				=> Inner.ExistsAsync(key, cancellationToken);
			public Task<long> GetSizeAsync(ObjectKey key, CancellationToken cancellationToken = default)
				=> Inner.GetSizeAsync(key, cancellationToken);

			public async Task DeleteAsync(ObjectKey key, CancellationToken cancellationToken = default)
			{
				if (FailingKeys.Contains(key))
				{
					throw new IOException($"Injected delete failure for {key}.");
				}

				Exception? exception = NextDeleteException;
				NextDeleteException = null;
				if (exception != null)
				{
					throw exception;
				}

				await Inner.DeleteAsync(key, cancellationToken);
				Func<Task>? callback = AfterNextDeleteAsync;
				AfterNextDeleteAsync = null;
				if (callback != null)
				{
					await callback();
				}
			}

			public ValueTask<Uri?> TryGetReadRedirectAsync(ObjectKey key, CancellationToken cancellationToken = default)
				=> Inner.TryGetReadRedirectAsync(key, cancellationToken);
			public ValueTask<Uri?> TryGetWriteRedirectAsync(ObjectKey key, CancellationToken cancellationToken = default)
				=> Inner.TryGetWriteRedirectAsync(key, cancellationToken);
			public void GetStats(StorageStats stats) => Inner.GetStats(stats);
		}
	}

	[TestClass]
	[DoNotParallelize]
	public sealed class GcServiceBatchedTests : GcServiceTests
	{
		protected override int GcBatchSize => 50;

		[TestMethod]
		public async Task PartialObjectDeleteFailure_RetainsOnlyFailedBlobsAsync()
		{
			// The namespace prefix routes deletes through PrefixedObjectStore, which has to map the failed keys back.
			await SetupAsync(config => config.Namespaces[0].Prefix = "ns");
			(IHashedBlobRef failingChild, ObjectId failingChildId) = await WriteBlobWithMetadataAsync();
			(IHashedBlobRef failing, ObjectId failingId) = await WriteBlobWithMetadataAsync(failingChild);
			(IHashedBlobRef deleted, ObjectId deletedId) = await WriteBlobWithMetadataAsync();
			await AdvanceGcWatermarkAsync();
			await StorageService.PublishGcChecksAsync(NamespaceId, [failingId, deletedId], GcQueueSource.Ingestion, CancellationToken.None);
			FaultingStore.FailingKeys.Add(GetPrefixedObjectKey(failing));

			await TickGcAsync();

			HashSet<ObjectId> queued = await GetCheckSetAsync();
			Assert.IsTrue(await BlobExistsAsync(failingId));
			Assert.IsTrue(ObjectStore.Blobs.ContainsKey(GetPrefixedObjectKey(failing)));
			Assert.IsTrue(queued.Contains(failingId));
			Assert.IsFalse(queued.Contains(failingChildId));
			Assert.IsFalse(await BlobExistsAsync(deletedId));
			Assert.IsFalse(ObjectStore.Blobs.ContainsKey(GetPrefixedObjectKey(deleted)));
			Assert.IsFalse(queued.Contains(deletedId));

			FaultingStore.FailingKeys.Clear();
			await TickGcAsync();

			Assert.IsFalse(await BlobExistsAsync(failingId));
			Assert.IsFalse(ObjectStore.Blobs.ContainsKey(GetPrefixedObjectKey(failing)));
			Assert.IsFalse(await BlobExistsAsync(failingChildId));
			Assert.IsFalse(ObjectStore.Blobs.ContainsKey(GetPrefixedObjectKey(failingChild)));
			Assert.AreEqual(0, (await GetCheckSetAsync()).Count);
		}

		static ObjectKey GetPrefixedObjectKey(IHashedBlobRef handle)
			=> new ObjectKey($"ns/{GetObjectKey(handle)}");

		[TestMethod]
		public async Task Cascade_LeavesYoungChildrenForIngestionAsync()
		{
			await SetupAsync();
			await AdvanceGcWatermarkAsync();
			BlobInfo child = await AddYoungMetadataBlobAsync("young-child");
			BlobInfo parent = await AddMetadataBlobAsync("old-parent", child.Locator);
			await StorageService.PublishGcChecksAsync(NamespaceId, [parent.Id], GcQueueSource.Ingestion, CancellationToken.None);

			await TickGcAsync();

			Assert.IsFalse(await BlobExistsAsync(parent.Id));
			Assert.IsTrue(await BlobExistsAsync(child.Id));
			Assert.AreEqual(0, (await GetCheckSetAsync()).Count);
		}

		[TestMethod]
		public async Task FindReferencedBlobs_FindsEveryReferencedBlobInBatchAsync()
		{
			await SetupAsync();
			List<BlobInfo> blobs = new List<BlobInfo>();
			for (int idx = 0; idx < 60; idx++)
			{
				blobs.Add(await AddMetadataBlobAsync($"batch-{idx}"));
			}
			await AddMetadataBlobAsync("importer", blobs[3].Locator, blobs[7].Locator, blobs[50].Locator);
			await AddMetadataBlobAsync("second-importer", blobs[7].Locator);
			await Store.AddRefAsync(new RefName("ref"), Store.CreateBlobRef(IoHash.Zero, new BlobLocator($"{blobs[10].Locator}#0")));

			HashSet<ObjectId> referenced = await StorageService.FindReferencedBlobsAsync(blobs.Select(x => x.Id).ToArray());

			CollectionAssert.AreEquivalent(new[] { blobs[3].Id, blobs[7].Id, blobs[10].Id, blobs[50].Id }, referenced.ToArray());
		}

		[TestMethod]
		public async Task FindReferencedBlobs_FindsSiblingsImportedBySameParentAsync()
		{
			await SetupAsync();
			List<BlobInfo> blobs = new List<BlobInfo>();
			for (int idx = 0; idx < 60; idx++)
			{
				blobs.Add(await AddMetadataBlobAsync($"sibling-{idx}"));
			}
			BlobInfo[] siblings = blobs.Where((_, idx) => idx % 2 == 0).ToArray();
			await AddMetadataBlobAsync("parent", siblings.Select(x => x.Locator).ToArray());

			HashSet<ObjectId> referenced = await StorageService.FindReferencedBlobsAsync(blobs.Select(x => x.Id).ToArray());

			CollectionAssert.AreEquivalent(siblings.Select(x => x.Id).ToArray(), referenced.ToArray());
		}

		[TestMethod]
		public async Task FindReferencedBlobs_FindsBlobsWithManyImportersAsync()
		{
			await SetupAsync();
			List<BlobInfo> blobs = new List<BlobInfo>();
			for (int idx = 0; idx < 20; idx++)
			{
				blobs.Add(await AddMetadataBlobAsync($"chunk-{idx}"));
			}

			// Each index version imports every chunk written so far, like the rewritten index blobs of a log
			for (int version = 0; version < 10; version++)
			{
				await AddMetadataBlobAsync($"index-{version}", blobs.Take(version + 5).Select(x => x.Locator).ToArray());
			}

			HashSet<ObjectId> referenced = await StorageService.FindReferencedBlobsAsync(blobs.Select(x => x.Id).ToArray());

			CollectionAssert.AreEquivalent(blobs.Take(14).Select(x => x.Id).ToArray(), referenced.ToArray());
		}
	}

	public abstract class GcTestSetup : ServerTestSetup
	{
		protected static readonly BackendId BackendId = new BackendId("default-backend");
		protected static readonly NamespaceId NamespaceId = new NamespaceId("default");
		protected static readonly BlobType BlobType = new BlobType(Guid.Parse("{AFDF76A7-4DEE-5333-F5B5-37B8451251CA}"), 0);
		protected StorageService StorageService => ServiceProvider.GetRequiredService<StorageService>();
		protected IStorageNamespace Store => StorageService.GetNamespace(NamespaceId);
		protected StorageConfig StorageConfig { get; private set; } = new StorageConfig();
		protected virtual int GcBatchSize => 1;

		protected GcTestSetup()
		{
			AddPlugin<StoragePlugin>();
		}

		protected async Task SetupAsync(Action<StorageConfig>? configure = null)
		{
			await StorageService.StartAsync(CancellationToken.None);
			StorageConfig storageConfig = new StorageConfig();
			storageConfig.Backends.Add(new BackendConfig { Id = BackendId, Type = StorageBackendType.Memory });
			storageConfig.Namespaces.Add(new NamespaceConfig { Id = NamespaceId, Backend = BackendId, GcDelayHrs = 0.0 });
			storageConfig.GcBatchSize = GcBatchSize;
			configure?.Invoke(storageConfig);
			GlobalConfig globalConfig = new GlobalConfig();
			globalConfig.Plugins.Add(new PluginName("storage"), storageConfig);
			await SetConfigAsync(globalConfig);
			StorageConfig = storageConfig;
		}

		protected virtual MemoryObjectStore ObjectStore
			=> (MemoryObjectStore)ServiceProvider.GetRequiredService<IObjectStoreFactory>().CreateObjectStore(StorageConfig.Backends[0]);
		protected Task TickBlobsAsync() => StorageService.TickBlobsAsync(CancellationToken.None).AsTask();
		protected Task TickRefsAsync() => StorageService.TickRefsAsync(CancellationToken.None).AsTask();
		protected async Task TickGcAsync()
		{
			Clock.UtcNow += TimeSpan.FromHours(1.0);
			await StorageService.TickGcAsync(CancellationToken.None);
		}
		protected async Task RunPipelineAsync()
		{
			await TickBlobsAsync();
			await TickRefsAsync();
			await TickGcAsync();
		}
		protected async Task AdvanceGcWatermarkAsync()
		{
			Clock.UtcNow += TimeSpan.FromHours(13.0);
			await TickBlobsAsync();
			await LoseCheckSetAsync();
		}
		internal Task<BlobInfo> AddMetadataBlobAsync(string path, params BlobLocator[] imports)
			=> StorageService.AddBlobAsync(NamespaceId, new BlobLocator(path), imports);
		// Stamps the id with the fake clock, so the blob stays inside the grace period after the clock has advanced.
		internal async Task<BlobInfo> AddYoungMetadataBlobAsync(string path)
		{
			BlobInfo blobInfo = new BlobInfo(ObjectId.GenerateNewId(Clock.UtcNow), NamespaceId, new BlobLocator(path));
			await StorageService.BlobCollection.InsertOneAsync(blobInfo);
			return blobInfo;
		}
		protected async Task<IHashedBlobRef> WriteBlobAsync(params IHashedBlobRef[] imports)
		{
			await using IBlobWriter writer = Store.CreateBlobWriter("gctest");
			foreach (IHashedBlobRef import in imports)
			{
				writer.WriteBlobRef(import);
			}
			return await writer.CompleteAsync<object>(BlobType);
		}
		protected async Task<(IHashedBlobRef Blob, ObjectId Id)> WriteBlobWithMetadataAsync(params IHashedBlobRef[] imports)
		{
			IHashedBlobRef blob = await WriteBlobAsync(imports);
			return (blob, (await FindBlobAsync(blob)).Id);
		}
		internal async Task<BlobInfo> FindBlobAsync(IHashedBlobRef handle)
		{
			BlobInfo? blobInfo = await StorageService.FindBlobAsync(NamespaceId, handle.GetLocator().BaseLocator);
			Assert.IsNotNull(blobInfo);
			return blobInfo!;
		}
		protected static ObjectKey GetObjectKey(IHashedBlobRef handle)
			=> HordeServer.Storage.StorageService.GetObjectKey(handle.GetLocator().BaseLocator);
		protected async Task<bool> BlobExistsAsync(ObjectId blobInfoId)
			=> await StorageService.BlobCollection.Find(x => x.Id == blobInfoId).AnyAsync();
		internal async Task<RefInfo?> FindRefDocumentAsync(RefName name)
			=> await StorageService.RefCollection.Find(x => x.NamespaceId == NamespaceId && x.Name == name).FirstOrDefaultAsync();
		protected Task<long> CountRefDocumentsAsync()
			=> StorageService.RefCollection.CountDocumentsAsync(x => x.NamespaceId == NamespaceId);
		protected async Task<HashSet<ObjectId>> GetCheckSetAsync()
		{
			SortedSetEntry<ObjectId>[] entries = await RedisDatabase.SortedSetRangeByRankWithScoresAsync(StorageService.GetGcCheckSet(NamespaceId), 0, -1);
			return entries.Select(x => x.Element).ToHashSet();
		}
		protected Task<double?> GetCheckScoreAsync(ObjectId blobInfoId)
			=> RedisDatabase.SortedSetScoreAsync(StorageService.GetGcCheckSet(NamespaceId), blobInfoId);
		protected async Task<double> GetRequiredCheckScoreAsync(ObjectId blobInfoId)
		{
			double? score = await GetCheckScoreAsync(blobInfoId);
			Assert.IsNotNull(score);
			return score.Value;
		}
		protected Task LoseCheckSetAsync()
			=> RedisDatabase.KeyDeleteAsync(StorageService.GetGcCheckSet(NamespaceId).Inner);
		protected async Task RequestGcResetAsync()
		{
			IMongoCollection<BsonDocument> singletons = MongoService.Database.GetCollection<BsonDocument>("SingletonsV2");
			await singletons.UpdateOneAsync(
				Builders<BsonDocument>.Filter.Eq("_id", "gc-state"),
				Builders<BsonDocument>.Update.Set("Reset", true));
		}
		protected async Task<HashSet<ObjectId>> GetDeferredSetAsync()
			=> (await RedisDatabase.SetMembersAsync(StorageService.GetDeferredScanSet(NamespaceId))).ToHashSet();
		protected IDatabase RedisDatabase => ServiceProvider.GetRequiredService<IRedisService>().GetDatabase();
	}
}
