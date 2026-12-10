// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde.Storage;
using HordeServer.Server;
using HordeServer.Storage;
using HordeServer.Utilities;
using Microsoft.Extensions.DependencyInjection;
using MongoDB.Bson;
using MongoDB.Driver;
using MongoDB.Driver.Core.Clusters;
using MongoDB.Driver.Core.Connections;
using MongoDB.Driver.Core.Servers;
using Moq;

namespace HordeServer.Tests.Storage;
using BlobInfo = StorageService.BlobInfo;

[TestClass]
public class StorageServiceTests : ServerTestSetup
{
	private StorageService Service => ServiceProvider.GetRequiredService<StorageService>();
	private readonly NamespaceId _namespaceId = new("memory");
	
	public StorageServiceTests()
	{
		AddPlugin<StoragePlugin>();
	}
	
	[TestMethod]
	public async Task BlobCollectionTestAsync()
	{
		StorageService service = ServiceProvider.GetRequiredService<StorageService>();
		IStorageNamespace client = service.GetNamespace(new NamespaceId("memory"));
		
		BlobType type1 = new BlobType(Guid.Parse("{11C2D886-4164-3349-D1E9-6F943D2ED10B}"), 0);
		byte[] data1 = new byte[] { 1, 2, 3 };
		
		BlobType type2 = new BlobType(Guid.Parse("{6CB3A005-4787-26BA-3E79-D286CB7137D1}"), 0);
		byte[] data2 = new byte[] { 4, 5, 6 };
		
		IHashedBlobRef handle1a;
		IHashedBlobRef handle1b;
		IHashedBlobRef handle2;
		await using (IBlobWriter writer = client.CreateBlobWriter())
		{
			writer.WriteFixedLengthBytes(data1);
			writer.AddAlias("foo", 2);
			handle1a = await writer.CompleteAsync(type1);
			
			writer.WriteFixedLengthBytes(data1);
			writer.AddAlias("foo", 1);
			handle1b = await writer.CompleteAsync(type1);
			
			writer.WriteFixedLengthBytes(data2);
			writer.AddAlias("bar", 0);
			handle2 = await writer.CompleteAsync(type2);
		}
		
		BlobAlias[] aliases;
		
		aliases = await client.FindAliasesAsync("foo");
		Assert.AreEqual(2, aliases.Length);
		Assert.AreEqual(handle1a.GetLocator(), aliases[0].Target.GetLocator());
		Assert.AreEqual(handle1b.GetLocator(), aliases[1].Target.GetLocator());
		
		aliases = await client.FindAliasesAsync("bar");
		Assert.AreEqual(1, aliases.Length);
		Assert.AreEqual(handle2.GetLocator(), aliases[0].Target.GetLocator());
	}
	
	[TestMethod]
	public async Task ForwardDeclareAsync()
	{
		StorageService service = ServiceProvider.GetRequiredService<StorageService>();
		NamespaceId namespaceId = new NamespaceId("memory");
		
		BlobInfo? blobInfo = await service.FindBlobAsync(namespaceId, new BlobLocator("foo"));
		Assert.IsNull(blobInfo);
		
		blobInfo = await service.AddBlobAsync(namespaceId, new BlobLocator("foo"), [new BlobLocator("bar")]);
		Assert.AreEqual(1, blobInfo.Imports?.Count ?? 0);
		Assert.IsFalse(blobInfo.Shadow);
		
		BlobInfo? importInfo = await service.FindBlobAsync(namespaceId, new BlobLocator("bar"));
		Assert.IsNotNull(importInfo);
		Assert.IsTrue(importInfo.Shadow);
		
		BlobInfo importInfo2 = await service.AddBlobAsync(namespaceId, new BlobLocator("bar"), []);
		Assert.AreEqual(importInfo.Id, importInfo2.Id);
		Assert.IsFalse(importInfo2.Shadow);
	}
	
	[TestMethod]
	[DataRow(11000, "Duplicate key", 1)]
	[DataRow(11000, "Duplicate key", 2)]
	[DataRow(11001, "Duplicate key", 1)]
	[DataRow(0, "E11000 duplicate key error collection: Storage.Blobs index: ns_1_blob_1.", 1)]
	public async Task AddBlobAsync_RetriesDuplicateKeyAsync(int code, string message, int failures)
	{
		BlobLocator target = new("retry-target");
		BlobLocator dependency = new("retry-dependency");
		BlobInfo parent = await Service.AddBlobAsync(_namespaceId, new BlobLocator("retry-parent"), [target]);
		BlobInfo import = await Service.AddBlobAsync(_namespaceId, dependency, []);
		BlobInfo? shadow = await Service.FindBlobAsync(_namespaceId, target);
		Assert.IsNotNull(shadow);
		Assert.IsTrue(shadow.Shadow);

		TestBlobCollection collection = new(Service.BlobCollection, CreateCommandException(code, message), failures);
		await using StorageService service = CreateServiceWithBlobs(collection);
		List<StorageService.AliasInfo> aliases = [new StorageService.AliasInfo("retry-alias", "fragment", new byte[] { 1, 2 }, 2)];
		BlobInfo result = await service.AddBlobAsync(_namespaceId, target, [dependency, dependency], aliases);

		Assert.AreEqual(failures + 1, collection.Attempts);
		Assert.AreEqual(shadow.Id, result.Id);
		Assert.AreEqual(parent.Imports![0], result.Id);
		Assert.IsFalse(result.Shadow);
		CollectionAssert.AreEqual(new[] { import.Id }, result.Imports);
		Assert.AreEqual("retry-alias", result.Aliases![0].Name);
		Assert.AreEqual(2, result.Aliases[0].Rank);
		CollectionAssert.AreEqual(new byte[] { 1, 2 }, result.Aliases[0].Data);
	}

	[TestMethod]
	[DataRow(11000, 3)]
	[DataRow(13, 1)]
	public async Task AddBlobAsync_PropagatesCommandFailureAsync(int code, int expectedAttempts)
	{
		MongoCommandException failure = CreateCommandException(code, "Injected command failure");
		TestBlobCollection collection = new(Service.BlobCollection, failure, Int32.MaxValue);
		await using StorageService service = CreateServiceWithBlobs(collection);

		MongoCommandException result = await Assert.ThrowsExactlyAsync<MongoCommandException>(() => service.AddBlobAsync(_namespaceId, new BlobLocator("failed-upsert"), []));

		Assert.AreSame(failure, result);
		Assert.AreEqual(expectedAttempts, collection.Attempts);
	}

	[TestMethod]
	public async Task AddBlobAsync_CancellationStopsRetryAsync()
	{
		using CancellationTokenSource cancellation = new();
		TestBlobCollection collection = new(Service.BlobCollection, CreateCommandException(11000, "Duplicate key"), 1, cancellation.Cancel);
		await using StorageService service = CreateServiceWithBlobs(collection);

		await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => service.AddBlobAsync(_namespaceId, new BlobLocator("cancelled-upsert"), [], cancellationToken: cancellation.Token));

		Assert.AreEqual(1, collection.Attempts);
	}

	StorageService CreateServiceWithBlobs(IMongoCollection<BlobInfo> blobs)
	{
		Mock<IMongoService> mongo = new();
		mongo.Setup(x => x.GetCollection<BlobInfo>("Storage.Blobs", It.IsAny<IEnumerable<MongoIndex<BlobInfo>>>())).Returns(blobs);
		mongo.Setup(x => x.GetCollection<StorageService.RefInfo>("Storage.Refs", It.IsAny<IEnumerable<MongoIndex<StorageService.RefInfo>>>())).Returns(Service.RefCollection);
		return ActivatorUtilities.CreateInstance<StorageService>(ServiceProvider, mongo.Object);
	}

	static MongoCommandException CreateCommandException(int code, string message)
	{
		ConnectionId connectionId = new(new ServerId(new ClusterId(), new System.Net.DnsEndPoint("localhost", 27017)));
		return new MongoCommandException(connectionId, message, new BsonDocument("findAndModify", "Storage.Blobs"), new BsonDocument("code", code));
	}

	sealed class TestBlobCollection(IMongoCollection<BlobInfo> inner, MongoCommandException failure, int failures, Action? beforeFailure = null)
		: MongoTracingCollection<BlobInfo>(inner, Task.CompletedTask), IMongoCollection<BlobInfo>
	{
		public int Attempts { get; private set; }

		Task<TProjection> IMongoCollection<BlobInfo>.FindOneAndUpdateAsync<TProjection>(FilterDefinition<BlobInfo> filter, UpdateDefinition<BlobInfo> update,
			FindOneAndUpdateOptions<BlobInfo, TProjection> options, CancellationToken cancellationToken)
		{
			Attempts++;
			if (Attempts <= failures)
			{
				beforeFailure?.Invoke();
				throw failure;
			}
			return base.FindOneAndUpdateAsync(filter, update, options, cancellationToken);
		}
	}

	[TestMethod]
	public async Task AddBlobAsync_DuplicateKey_RaceConditionAsync()
	{
		// Step 1: Create a blob that references another blob, creating a shadow
		BlobLocator mainBlob = new("main");
		BlobLocator referencedBlob = new("referenced");
		
		BlobInfo mainInfo = await Service.AddBlobAsync(_namespaceId, mainBlob, [referencedBlob]);
		Assert.AreEqual(1, mainInfo.Imports?.Count ?? 0);
		Assert.IsFalse(mainInfo.Shadow);
		
		// Verify the shadow blob was created
		BlobInfo? shadowInfo = await Service.FindBlobAsync(_namespaceId, referencedBlob);
		Assert.IsNotNull(shadowInfo);
		Assert.IsTrue(shadowInfo.Shadow);
		
		// Step 2: Convert the shadow blob to a real blob (simulating a normal upload)
		BlobInfo realBlobInfo = await Service.AddBlobAsync(_namespaceId, referencedBlob, []);
		Assert.AreEqual(shadowInfo.Id, realBlobInfo.Id);
		Assert.IsFalse(realBlobInfo.Shadow);
		
		// Step 3: Try to add the same blob again (this would cause the duplicate key error)
		// This simulates a race condition where multiple processes try to upload the same blob
		BlobInfo duplicateAttempt = await Service.AddBlobAsync(_namespaceId, referencedBlob, []);
		
		// Verify it returns the same blob without error
		Assert.AreEqual(realBlobInfo.Id, duplicateAttempt.Id);
		Assert.IsFalse(duplicateAttempt.Shadow);
	}
	
	[TestMethod]
	public async Task AddBlobAsync_MultipleConcurrentShadowConversionsAsync()
	{
		// Step 1: Create multiple blobs that all reference the same shadow blob
		BlobLocator sharedDependency = new("shared-dependency");
		
		for (int i = 0; i < 5; i++)
		{
			BlobLocator parentBlob = new ($"parent-{i}");
			await Service.AddBlobAsync(_namespaceId, parentBlob, [sharedDependency]);
		}
		
		// Verify shadow blob exists
		BlobInfo? shadowInfo = await Service.FindBlobAsync(_namespaceId, sharedDependency);
		Assert.IsNotNull(shadowInfo);
		Assert.IsTrue(shadowInfo.Shadow);
		
		// Step 2: Simulate multiple concurrent attempts to convert the shadow to a real blob
		// This would happen in a distributed system where multiple workers process the upload
		Task<BlobInfo>[] tasks = new Task<BlobInfo>[10];
		for (int i = 0; i < tasks.Length; i++)
		{
			tasks[i] = Service.AddBlobAsync(_namespaceId, sharedDependency, []);
		}
		
		// All tasks should complete without throwing duplicate key errors
		BlobInfo[] results = await Task.WhenAll(tasks);
		
		// Verify all results point to the same blob
		ObjectId expectedId = results[0].Id;
		foreach (BlobInfo result in results)
		{
			Assert.AreEqual(expectedId, result.Id);
			Assert.IsFalse(result.Shadow);
		}
		
		// Verify there's still only one blob in the database
		BlobInfo? finalBlob = await Service.FindBlobAsync(_namespaceId, sharedDependency);
		Assert.IsNotNull(finalBlob);
		Assert.AreEqual(expectedId, finalBlob.Id);
		Assert.IsFalse(finalBlob.Shadow);
	}
	
	[TestMethod]
	public async Task AddBlobAsync_ImportsAreAppendOnlyAndDistinctAsync()
	{
		BlobLocator target = new("append-only-target");
		BlobLocator first = new("append-only-first");
		BlobLocator second = new("append-only-second");
		BlobLocator third = new("append-only-third");
		BlobInfo firstInfo = await Service.AddBlobAsync(_namespaceId, first, []);
		BlobInfo secondInfo = await Service.AddBlobAsync(_namespaceId, second, []);
		BlobInfo thirdInfo = await Service.AddBlobAsync(_namespaceId, third, []);

		BlobInfo original = await Service.AddBlobAsync(_namespaceId, target, [first, first, second]);
		CollectionAssert.AreEquivalent(new[] { firstInfo.Id, secondInfo.Id }, original.Imports);
		Assert.AreEqual(2, original.Imports!.Count);

		BlobInfo updated = await Service.AddBlobAsync(_namespaceId, target, [second, third]);
		Assert.AreEqual(original.Id, updated.Id);
		CollectionAssert.AreEquivalent(new[] { firstInfo.Id, secondInfo.Id, thirdInfo.Id }, updated.Imports);

		BlobInfo unchanged = await Service.AddBlobAsync(_namespaceId, target, []);
		CollectionAssert.AreEquivalent(updated.Imports, unchanged.Imports);
	}

	[TestMethod]
	public async Task AddBlobAsync_ConcurrentImportUpdates_PreserveEveryEdgeAsync()
	{
		BlobLocator target = new("concurrent-import-target");
		BlobLocator[] imports = Enumerable.Range(0, 12).Select(idx => new BlobLocator($"concurrent-import-{idx}")).ToArray();
		await Service.AddBlobAsync(_namespaceId, target, []);

		await Task.WhenAll(imports.Select(import => Service.AddBlobAsync(_namespaceId, target, [import])));

		BlobInfo final = Deref(await Service.FindBlobAsync(_namespaceId, target));
		Assert.IsNotNull(final.Imports);
		Assert.AreEqual(imports.Length, final.Imports!.Count);
		Assert.AreEqual(imports.Length, final.Imports.Distinct().Count());
	}

	[TestMethod]
	public async Task AddBlobAsync_ShadowConversion_PreservesAppendOnlyImportsAsync()
	{
		BlobLocator parent = new("shadow-union-parent");
		BlobLocator target = new("shadow-union-target");
		BlobLocator first = new("shadow-union-first");
		BlobLocator second = new("shadow-union-second");

		await Service.AddBlobAsync(_namespaceId, parent, [target]);
		BlobInfo shadow = Deref(await Service.FindBlobAsync(_namespaceId, target));
		Assert.IsTrue(shadow.Shadow);

		BlobInfo converted = await Service.AddBlobAsync(_namespaceId, target, [first]);
		BlobInfo updated = await Service.AddBlobAsync(_namespaceId, target, [second]);

		Assert.AreEqual(shadow.Id, converted.Id);
		Assert.AreEqual(converted.Id, updated.Id);
		Assert.IsFalse(updated.Shadow);
		Assert.IsNotNull(updated.Imports);
		Assert.AreEqual(2, updated.Imports!.Count);
	}
}
