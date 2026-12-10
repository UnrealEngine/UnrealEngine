// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using HordeServer.Server;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using MongoDB.Bson;
using MongoDB.Driver;

namespace HordeServer.Tests.Server;

[TestClass]
[DoNotParallelize]
public class TestScopedMongoServiceTests : DatabaseIntegrationTest
{
	private sealed class ThrowOnDispose : IAsyncDisposable
	{
		public ValueTask DisposeAsync() => ValueTask.FromException(new InvalidOperationException("Service disposal failed"));
	}

	private sealed class FailingDisposeDatabaseIntegrationTest : DatabaseIntegrationTest
	{
		protected override void ConfigureServices(IServiceCollection services)
		{
			base.ConfigureServices(services);
			services.AddSingleton<ThrowOnDispose>();
		}

		public void ActivateFailingService() => ServiceProvider.GetRequiredService<ThrowOnDispose>();
	}

	[TestMethod]
	public async Task ActiveSlotsAreExclusiveAndReturnedSlotsAreEmptyAsync()
	{
		MongoClient client = GetMongoServiceSingleton().GetClient();
		string[]? expectedNames = null;
		for (int iteration = 0; iteration < 5; iteration++)
		{
			TestScopedMongoService[] owners = Enumerable.Range(0, 12).Select(_ => new TestScopedMongoService(client)).ToArray();
			string[] names = owners.Select(x => x.Database.DatabaseNamespace.DatabaseName).ToArray();
			Assert.AreEqual(names.Length, names.Distinct(StringComparer.Ordinal).Count());
			Assert.IsTrue(names.All(x => x.StartsWith(TestScopedMongoService.PooledDatabaseNamePrefix, StringComparison.Ordinal)));
			Assert.IsTrue(names.All(x => !x.StartsWith(MongoInstance.MongoDbDatabaseNamePrefix, StringComparison.Ordinal)));
			if (expectedNames == null)
			{
				expectedNames = names;
			}
			else
			{
				CollectionAssert.AreEquivalent(expectedNames, names);
			}
			foreach (TestScopedMongoService service in owners)
			{
				Assert.AreEqual(0L, await service.Database.GetCollection<BsonDocument>("Data").CountDocumentsAsync(FilterDefinition<BsonDocument>.Empty));
			}
			await Task.WhenAll(owners.Select((service, index) => service.Database.GetCollection<BsonDocument>("Data")
				.InsertOneAsync(new BsonDocument { { "iteration", iteration }, { "owner", index } })));
			await Task.WhenAll(owners.Select(x => x.DisposeAsync().AsTask()));
		}
	}

	[TestMethod]
	public async Task FailedCleanupQuarantinesDirtySlotAsync()
	{
		MongoClient client = GetMongoServiceSingleton().GetClient();
		await using TestScopedMongoService dirtyService = new(client, true, _ => Task.FromException(new InvalidOperationException("Delete failed")),
			_ => Task.FromException(new InvalidOperationException("Drop failed")));
		string dirtyName = dirtyService.Database.DatabaseNamespace.DatabaseName;
		await dirtyService.Database.GetCollection<BsonDocument>("Data").InsertOneAsync(new BsonDocument("dirty", true));

		await Assert.ThrowsExactlyAsync<AggregateException>(async () => await dirtyService.DisposeAsync());
		await using TestScopedMongoService nextService = new(client);

		Assert.AreNotEqual(dirtyName, nextService.Database.DatabaseNamespace.DatabaseName);
		Assert.AreEqual(0L, await nextService.Database.GetCollection<BsonDocument>("Data").CountDocumentsAsync(FilterDefinition<BsonDocument>.Empty));
	}

	[TestMethod]
	public async Task DeclaredNonUniqueIndexCanBeHintedAsync()
	{
		MongoClient client = GetMongoServiceSingleton().GetClient();
		await using TestScopedMongoService service = new(client);
		const string IndexName = "ProductionHintedIndex";
		MongoIndex<BsonDocument> index = MongoIndex.Create<BsonDocument>(IndexName, keys => keys.Ascending("value"));
		IMongoCollection<BsonDocument> collection = service.GetCollection("Hinted", [index]);
		await collection.InsertOneAsync(new BsonDocument("value", 1));

		FindOptions options = new() { Hint = new BsonString(IndexName) };
		List<BsonDocument> documents = await collection.Find(FilterDefinition<BsonDocument>.Empty, options).ToListAsync();

		Assert.AreEqual(1, documents.Count);
	}

	[TestMethod]
	public async Task DroppedCollectionHasDeclaredIndexesRestoredOnReuseAsync()
	{
		MongoClient client = GetMongoServiceSingleton().GetClient();
		const string CollectionName = "DroppedIndexedCollection";
		const string IndexName = "RestoredIndex";
		MongoIndex<BsonDocument> index = MongoIndex.Create<BsonDocument>(IndexName, keys => keys.Ascending("value"));

		await using TestScopedMongoService firstService = new(client);
		string databaseName = firstService.Database.DatabaseNamespace.DatabaseName;
		firstService.GetCollection(CollectionName, [index]);
		await firstService.Database.DropCollectionAsync(CollectionName);
		await firstService.DisposeAsync();

		await using TestScopedMongoService secondService = new(client);
		Assert.AreEqual(databaseName, secondService.Database.DatabaseNamespace.DatabaseName);
		IMongoCollection<BsonDocument> collection = secondService.GetCollection(CollectionName, [index]);
		await collection.InsertOneAsync(new BsonDocument("value", 1));

		FindOptions options = new() { Hint = new BsonString(IndexName) };
		List<BsonDocument> documents = await collection.Find(FilterDefinition<BsonDocument>.Empty, options).ToListAsync();
		Assert.AreEqual(1, documents.Count);
	}

	[TestMethod]
	public async Task TimedOutAuditWriterQuarantinesSlotBeforeLateWriteAsync()
	{
		MongoClient client = GetMongoServiceSingleton().GetClient();
		await using TestScopedMongoService firstService = new(client);
		string firstName = firstService.Database.DatabaseNamespace.DatabaseName;
		TaskCompletionSource writeStarted = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource releaseWrite = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource writeFinished = new(TaskCreationOptions.RunContinuationsAsynchronously);
		await using HordeServer.Auditing.AuditLog<int> auditLog = new(firstService, "IssuesV2.History", "IssueId", Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance,
			TimeSpan.FromMilliseconds(50.0), async _ =>
			{
				writeStarted.TrySetResult();
				await releaseWrite.Task;
				await firstService.Database.GetCollection<BsonDocument>("LateWrites").InsertOneAsync(new BsonDocument("late", true), null, CancellationToken.None);
				writeFinished.TrySetResult();
			});

		auditLog[123].LogInformation("Stalled audit message");
		await writeStarted.Task.WaitAsync(TimeSpan.FromSeconds(2.0));
		await Assert.ThrowsExactlyAsync<TimeoutException>(async () => await auditLog.DisposeAsync());
		firstService.Quarantine();

		await using TestScopedMongoService secondService = new(client);
		Assert.AreNotEqual(firstName, secondService.Database.DatabaseNamespace.DatabaseName);
		releaseWrite.TrySetResult();
		await writeFinished.Task.WaitAsync(TimeSpan.FromSeconds(2.0));
		Assert.AreEqual(0L, await secondService.Database.GetCollection<BsonDocument>("LateWrites").CountDocumentsAsync(FilterDefinition<BsonDocument>.Empty));
	}

	[TestMethod]
	public async Task FailedServiceProviderDisposalQuarantinesSlotAsync()
	{
		await using FailingDisposeDatabaseIntegrationTest owner = new();
		IMongoService mongoService = owner.GetMongoServiceSingleton();
		MongoClient client = mongoService.GetClient();
		string failedOwnerName = mongoService.Database.DatabaseNamespace.DatabaseName;
		owner.ActivateFailingService();

		await Assert.ThrowsExactlyAsync<InvalidOperationException>(async () => await owner.DisposeAsync());

		await using TestScopedMongoService nextService = new(client);
		Assert.AreNotEqual(failedOwnerName, nextService.Database.DatabaseNamespace.DatabaseName);
	}

	[TestMethod]
	public async Task AuditWriterStopsBeforeSlotIsReassignedAsync()
	{
		MongoClient client = GetMongoServiceSingleton().GetClient();
		TestScopedMongoService firstService = new(client);
		string firstName = firstService.Database.DatabaseNamespace.DatabaseName;
		await using (HordeServer.Auditing.AuditLog<int> auditLog = new(firstService, "IssuesV2.History", "IssueId", Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance))
		{
			auditLog[123].LogInformation("Audit before return");
		}
		await firstService.DisposeAsync();

		await using TestScopedMongoService secondService = new(client);
		Assert.AreEqual(firstName, secondService.Database.DatabaseNamespace.DatabaseName);
		await Task.Delay(100);
		Assert.AreEqual(0L, await secondService.Database.GetCollection<BsonDocument>("IssuesV2.History").CountDocumentsAsync(FilterDefinition<BsonDocument>.Empty));
	}
}
