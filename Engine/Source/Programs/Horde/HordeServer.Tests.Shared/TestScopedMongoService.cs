// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using HordeServer.Server;
using HordeServer.Utilities;
using Microsoft.Extensions.Diagnostics.HealthChecks;
using MongoDB.Bson;
using MongoDB.Driver;

namespace HordeServer.Tests;

/// <summary>
/// Implementation instantiated per test with a pooled database to sandbox and isolate reads/writes during a test
/// </summary>
/// <remarks>
/// Returning a database to the pool deletes its documents but keeps collections, indexes and collection options.
/// Tests that create conflicting ad-hoc indexes, change collection options, or assert that collections do not
/// exist must use a fresh database instead (see <see cref="DatabaseIntegrationTest"/>).
/// </remarks>
public sealed class TestScopedMongoService : IMongoService, IAsyncDisposable
{
	public const string PooledDatabaseNamePrefix = "HordeTestProc_";
	public const string FreshDatabaseNamePrefix = "HordeTestFresh_";

	private sealed class DatabaseSlot
	{
		public string Name { get; }
		public object IndexLock { get; } = new();

		public DatabaseSlot(string name)
		{
			Name = name;
		}
	}

	private static readonly object s_poolLock = new();
	private static readonly Stack<DatabaseSlot> s_availableDatabaseSlots = new();
	private static readonly HashSet<DatabaseSlot> s_activeDatabaseSlots = new();
	private static readonly List<DatabaseSlot> s_databaseSlots = new();
	private static readonly string s_processPoolName = $"{PooledDatabaseNamePrefix}{Guid.NewGuid().ToString("N", null)[..20]}";
	private static MongoClient? s_mongoClient;
	private static int s_nextDatabaseIndex;

	static TestScopedMongoService()
	{
		AppDomain.CurrentDomain.ProcessExit += (_, _) => CleanupAtProcessExit();
	}

	public IMongoDatabase Database { get; }
	public bool ReadOnlyMode { get; } = false;

	private readonly DatabaseSlot _databaseSlot;
	private readonly MongoClient _mongoClient;
	private readonly bool _reuseDatabase;
	private readonly Func<IMongoDatabase, Task> _deleteDocumentsAsync;
	private readonly Func<string, Task> _dropDatabaseAsync;
	private readonly IMongoCollection<BsonDocument> _singletonsV1;
	private readonly IMongoCollection<BsonDocument> _singletonsV2;
	private int _disposed;
	
	public TestScopedMongoService(MongoClient mongoClient, bool reuseDatabase = true)
		: this(mongoClient, reuseDatabase, null, null)
	{
	}

	internal TestScopedMongoService(MongoClient mongoClient, bool reuseDatabase, Func<IMongoDatabase, Task>? deleteDocumentsAsync, Func<string, Task>? dropDatabaseAsync)
	{
		_mongoClient = mongoClient;
		_reuseDatabase = reuseDatabase;
		_deleteDocumentsAsync = deleteDocumentsAsync ?? DeleteDocumentsAsync;
		_dropDatabaseAsync = dropDatabaseAsync ?? (name => _mongoClient.DropDatabaseAsync(name));
		_databaseSlot = reuseDatabase ? CheckoutDatabaseSlot(mongoClient) : CreateFreshDatabaseSlot(mongoClient);
		Database = _mongoClient.GetDatabase(_databaseSlot.Name);
		_singletonsV1 = GetCollection<BsonDocument>("Singletons");
		_singletonsV2 = GetCollection<BsonDocument>("SingletonsV2");
	}
	
	/// <inheritdoc/>
	public async ValueTask DisposeAsync()
	{
		if (Interlocked.Exchange(ref _disposed, 1) != 0)
		{
			return;
		}

		if (!_reuseDatabase)
		{
			bool dropped = false;
			try
			{
				await _dropDatabaseAsync(_databaseSlot.Name);
				dropped = true;
			}
			finally
			{
				if (dropped)
				{
					RetireDatabaseSlot(_databaseSlot);
				}
				else
				{
					QuarantineDatabaseSlot(_databaseSlot);
				}
			}
			return;
		}

		bool sanitized = false;
		Exception? deleteException = null;
		try
		{
			await _deleteDocumentsAsync(Database);
			sanitized = true;
		}
		catch (Exception ex)
		{
			deleteException = ex;
			try
			{
				await _dropDatabaseAsync(_databaseSlot.Name);
				sanitized = true;
			}
			catch (Exception dropException)
			{
				throw new AggregateException($"Unable to sanitize pooled MongoDB database {_databaseSlot.Name}", deleteException, dropException);
			}
		}
		finally
		{
			if (sanitized)
			{
				ReturnDatabaseSlot(_databaseSlot);
			}
			else
			{
				QuarantineDatabaseSlot(_databaseSlot);
			}
		}
	}

	/// <summary>
	/// Prevents this database from being reused when another test-owned service did not shut down cleanly.
	/// </summary>
	internal void Quarantine()
	{
		if (Interlocked.Exchange(ref _disposed, 1) == 0)
		{
			QuarantineDatabaseSlot(_databaseSlot);
		}
	}

	private static async Task DeleteDocumentsAsync(IMongoDatabase database)
	{
		using IAsyncCursor<string> cursor = await database.ListCollectionNamesAsync();
		List<string> collectionNames = await cursor.ToListAsync();
		await Task.WhenAll(collectionNames
			.Where(name => !name.StartsWith("system.", StringComparison.Ordinal))
			.Select(name => database.GetCollection<BsonDocument>(name).DeleteManyAsync(FilterDefinition<BsonDocument>.Empty)));
	}

	private static DatabaseSlot CheckoutDatabaseSlot(MongoClient mongoClient)
	{
		lock (s_poolLock)
		{
			SetMongoClient(mongoClient);
			if (s_availableDatabaseSlots.TryPop(out DatabaseSlot? availableSlot))
			{
				s_activeDatabaseSlots.Add(availableSlot);
				return availableSlot;
			}

			DatabaseSlot slot = new($"{s_processPoolName}_{s_nextDatabaseIndex++:D4}");
			s_databaseSlots.Add(slot);
			s_activeDatabaseSlots.Add(slot);
			return slot;
		}
	}

	private static DatabaseSlot CreateFreshDatabaseSlot(MongoClient mongoClient)
	{
		lock (s_poolLock)
		{
			SetMongoClient(mongoClient);
			DatabaseSlot slot = new($"{FreshDatabaseNamePrefix}{Guid.NewGuid().ToString("N", null)[..20]}");
			s_databaseSlots.Add(slot);
			s_activeDatabaseSlots.Add(slot);
			return slot;
		}
	}

	private static void SetMongoClient(MongoClient mongoClient)
	{
		s_mongoClient ??= mongoClient;
		if (!ReferenceEquals(s_mongoClient, mongoClient))
		{
			throw new InvalidOperationException("The process-local MongoDB pool cannot be shared by different MongoClient instances");
		}
	}

	private static void ReturnDatabaseSlot(DatabaseSlot slot)
	{
		lock (s_poolLock)
		{
			if (!s_activeDatabaseSlots.Remove(slot))
			{
				throw new InvalidOperationException($"MongoDB slot {slot.Name} is not owned by this test");
			}
			s_availableDatabaseSlots.Push(slot);
		}
	}

	private static void RetireDatabaseSlot(DatabaseSlot slot)
	{
		lock (s_poolLock)
		{
			if (!s_activeDatabaseSlots.Remove(slot))
			{
				throw new InvalidOperationException($"MongoDB slot {slot.Name} is not owned by this test");
			}
			s_databaseSlots.Remove(slot);
		}
	}

	private static void QuarantineDatabaseSlot(DatabaseSlot slot)
	{
		lock (s_poolLock)
		{
			if (!s_activeDatabaseSlots.Remove(slot))
			{
				throw new InvalidOperationException($"MongoDB slot {slot.Name} is not owned by this test");
			}
		}
	}

	/// <summary>
	/// Drops all process-local pooled databases. Called before the suite-owned Mongo process is stopped.
	/// </summary>
	public static void Cleanup()
	{
		Cleanup(requireNoActiveSlots: true);
	}

	private static void CleanupAtProcessExit()
	{
		try
		{
			Cleanup(requireNoActiveSlots: false);
		}
		catch (Exception ex)
		{
			Console.Error.WriteLine($"Unable to clean up process-local MongoDB test databases: {ex}");
		}
	}

	private static void Cleanup(bool requireNoActiveSlots)
	{
		lock (s_poolLock)
		{
			if (requireNoActiveSlots && s_activeDatabaseSlots.Count > 0)
			{
				throw new InvalidOperationException($"Cannot clean up the MongoDB pool while {s_activeDatabaseSlots.Count} slots are active");
			}

			List<Exception> exceptions = new();
			HashSet<DatabaseSlot> failedSlots = new();
			if (s_mongoClient != null)
			{
				foreach (DatabaseSlot slot in s_databaseSlots)
				{
					try
					{
						s_mongoClient.DropDatabase(slot.Name);
					}
					catch (Exception ex)
					{
						failedSlots.Add(slot);
						exceptions.Add(new InvalidOperationException($"Unable to drop MongoDB test database {slot.Name}", ex));
					}
				}
			}
			s_availableDatabaseSlots.Clear();
			s_activeDatabaseSlots.RemoveWhere(slot => !failedSlots.Contains(slot));
			s_databaseSlots.RemoveAll(slot => !failedSlots.Contains(slot));
			if (s_databaseSlots.Count == 0)
			{
				s_mongoClient = null;
			}

			if (exceptions.Count > 0)
			{
				throw new AggregateException("Unable to clean up all process-local MongoDB test databases", exceptions);
			}
		}
	}

	/// <inheritdoc/>
	public MongoClient GetClient()
	{
		return _mongoClient;
	}

	/// <inheritdoc/>
	public IMongoCollection<T> GetCollection<T>(string name)
	{
		return Database.GetCollection<T>(name);
	}

	/// <inheritdoc/>
	public IMongoCollection<T> GetCollection<T>(string name, Func<IndexKeysDefinitionBuilder<T>, IndexKeysDefinition<T>> keysFunc, bool unique = false)
	{
		return GetCollection(name, [MongoIndex.Create<T>(keysFunc, unique)]);
	}

	/// <inheritdoc/>
	public IMongoCollection<T> GetCollection<T>(string name, IEnumerable<MongoIndex<T>> indexes)
	{
		IMongoCollection<T> collection = GetCollection<T>(name);
		AddIndexes(collection, indexes);
		return collection;
	}

	private void AddIndexes<T>(IMongoCollection<T> collection, IEnumerable<MongoIndex<T>> indexes)
	{
		MongoIndex<T>[] indexesArray = indexes.ToArray();
		if (indexesArray.Length == 0)
		{
			return;
		}

		lock (_databaseSlot.IndexLock)
		{
			IEnumerable<CreateIndexModel<T>> models = indexesArray.Select(index => new CreateIndexModel<T>(index.Keys, new CreateIndexOptions<T>
			{
				Name = index.Name,
				Unique = index.Unique,
				Sparse = index.Sparse,
				Background = true
			}));
			collection.Indexes.CreateMany(models);
		}
	}

	/// <inheritdoc/>
	public Task<T> GetSingletonAsync<T>(CancellationToken cancellationToken) where T : SingletonBase, new()
	{
		return GetSingletonAsync(() => new T(), cancellationToken);
	}

	/// <inheritdoc/>
	public Task<T> GetSingletonAsync<T>(Func<T> constructor, CancellationToken cancellationToken) where T : SingletonBase, new()
	{
		return MongoService.GetSingletonStaticAsync(_singletonsV1, _singletonsV2, constructor, cancellationToken);
	}

	/// <inheritdoc/>
	public Task UpdateSingletonAsync<T>(Action<T> updater, CancellationToken cancellationToken) where T : SingletonBase, new()
	{
		bool Update(T instance)
		{
			updater(instance);
			return true;
		}
		return UpdateSingletonAsync<T>(Update, cancellationToken);
	}

	/// <inheritdoc/>
    public async Task UpdateSingletonAsync<T>(Func<T, bool> updater, CancellationToken cancellationToken) where T : SingletonBase, new()
	{
		for (; ; )
		{
			T document = await GetSingletonAsync(() => new T(), cancellationToken);
			if (!updater(document))
			{
				break;
			}
			if (await TryUpdateSingletonAsync(document, cancellationToken))
			{
				break;
			}
		}
	}

	/// <inheritdoc/>
    public Task<bool> TryUpdateSingletonAsync<T>(T singletonObject, CancellationToken cancellationToken) where T : SingletonBase
    {
	    return MongoService.TryUpdateSingletonStaticAsync(_singletonsV2, singletonObject, cancellationToken);
	}
	
	/// <inheritdoc/>
	public Task<HealthCheckResult> CheckHealthAsync(HealthCheckContext context, CancellationToken cancellationToken = new CancellationToken())
	{
		return Task.FromResult(HealthCheckResult.Healthy());
	}
}
