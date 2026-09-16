// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using HordeServer.Auditing;
using HordeServer.Server;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Diagnostics.HealthChecks;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using MongoDB.Bson;
using MongoDB.Driver;

namespace HordeServer.Tests.Server;

/// <summary>
/// Tests for background index creation and the unique-index gate. These exercise the real
/// <see cref="MongoService"/> rather than <see cref="TestScopedMongoService"/>, which creates indexes
/// synchronously and bypasses the gating wrapper entirely. Collections live in the shared database and use
/// unique names; registrations left unprocessed by one test may be drained by the next test's service
/// instance, which is harmless. Not parallelizable: tests share the real service's registration channel and
/// mutate its settings.
/// </summary>
[TestClass]
[DoNotParallelize]
public sealed class MongoMaintenanceServiceTests : DatabaseIntegrationTest
{
	class TestDoc
	{
		public ObjectId Id { get; set; } = ObjectId.GenerateNewId();
		public int GroupId { get; set; }
		public int Value { get; set; }
		public List<int>? Tags { get; set; }
	}

	sealed class FakeServerInfo : IServerInfo
	{
		public bool WorkerModeActive { get; set; } = true;
		public bool ReadOnlyMode { get; set; }
		public SemVer Version => SemVer.Parse("1.0.0");
		public string Environment => "test";
		public string SessionId => "test-session";
		public DirectoryReference AppDir { get; } = DirectoryReference.GetCurrentDirectory();
		public DirectoryReference DataDir { get; } = DirectoryReference.GetCurrentDirectory();
		public IConfiguration Configuration { get; } = new ConfigurationBuilder().Build();
		public bool EnableDebugEndpoints => false;
		public Uri ServerUrl { get; } = new Uri("http://localhost");
		public Uri DashboardUrl { get; } = new Uri("http://localhost");
		public bool IsRunModeActive(RunMode mode) => mode != RunMode.Worker || WorkerModeActive;
	}

	sealed class FakeHealthMonitor : IHealthMonitor<MongoMaintenanceService>
	{
		readonly object _lockObject = new object();
		readonly List<(HealthStatus Status, string? Message)> _reports = new();

		public void SetName(string name)
		{
		}

		public Task UpdateAsync(HealthStatus result, string? message = null, DateTimeOffset? timestamp = null)
		{
			lock (_lockObject)
			{
				_reports.Add((result, message));
			}
			return Task.CompletedTask;
		}

		public (HealthStatus Status, string? Message)[] GetReports()
		{
			lock (_lockObject)
			{
				return _reports.ToArray();
			}
		}
	}

	sealed class FakeAuditLog : IAuditLog<string>, IAuditLogChannel<string>
	{
		readonly object _lockObject = new object();
		readonly List<(LogLevel Level, string Message)> _entries = new();

		public string Subject => MongoMaintenanceService.AuditLogSubject;

		public IAuditLogChannel<string> this[string subject] => this;

		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;

		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			lock (_lockObject)
			{
				_entries.Add((logLevel, formatter(state, exception)));
			}
		}

		public (LogLevel Level, string Message)[] GetEntries()
		{
			lock (_lockObject)
			{
				return _entries.ToArray();
			}
		}

		public async IAsyncEnumerable<IAuditLogMessage> FindAsync(DateTime? minTime = null, DateTime? maxTime = null, int? index = null, int? count = null, [System.Runtime.CompilerServices.EnumeratorCancellation] CancellationToken cancellationToken = default)
		{
			await Task.CompletedTask;
			yield break;
		}

		public Task<long> DeleteAsync(DateTime? minTime = null, DateTime? maxTime = null, CancellationToken cancellationToken = default) => Task.FromResult(0L);
		public Task FlushAsync(CancellationToken cancellationToken = default) => Task.CompletedTask;
	}

	static readonly TimeSpan s_waitTimeout = TimeSpan.FromSeconds(30.0);

	// The shared process-wide MongoService owned and disposed by the database test base; this
	// fixture must not dispose it.
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2213:Disposable fields should be disposed", Justification = "Shared instance owned by DatabaseIntegrationTest")]
	readonly MongoService _mongoService;
	readonly FakeServerInfo _serverInfo = new();
	readonly FakeHealthMonitor _healthMonitor = new();
	readonly FakeAuditLog _auditLog = new();

	public MongoMaintenanceServiceTests()
	{
		_mongoService = GetRealMongoService();
	}

	MongoMaintenanceService CreateService()
	{
		MongoMaintenanceService service = new MongoMaintenanceService(_mongoService, _serverInfo, GetRedisServiceSingleton(), new HttpContextAccessor(), _auditLog, new MongoMaintenanceState(), _healthMonitor, new ServiceCollection().BuildServiceProvider(), NullLogger<MongoMaintenanceService>.Instance);
		service.PollInterval = TimeSpan.FromMilliseconds(50.0);
		service.RetryBaseDelay = TimeSpan.FromMilliseconds(50.0);
		return service;
	}

	static string UniqueCollectionName() => $"IndexTest_{Guid.NewGuid():N}";

	async Task<bool> IndexExistsAsync(string collectionName, string indexName)
	{
		IMongoCollection<BsonDocument> collection = _mongoService.Database.GetCollection<BsonDocument>(collectionName);
		using IAsyncCursor<BsonDocument> cursor = await collection.Indexes.ListAsync();
		List<BsonDocument> indexes = await cursor.ToListAsync();
		return indexes.Any(x => x["name"].AsString.Equals(indexName, StringComparison.Ordinal));
	}

	static async Task WaitUntilAsync(Func<Task<bool>> conditionAsync, string what)
	{
		Stopwatch timer = Stopwatch.StartNew();
		while (!await conditionAsync())
		{
			if (timer.Elapsed > s_waitTimeout)
			{
				Assert.Fail($"Timed out waiting for {what}");
			}
			await Task.Delay(50);
		}
	}

	[TestMethod]
	public async Task NonUniqueIndexes_DoNotGateOperationsAsync()
	{
		// No service running at all; operations must not wait on index creation
		string name = UniqueCollectionName();
		IMongoCollection<TestDoc> collection = _mongoService.GetCollection<TestDoc>(name, keys => keys.Ascending(x => x.Value));

		using CancellationTokenSource cts = new CancellationTokenSource(TimeSpan.FromSeconds(5.0));
		await collection.InsertOneAsync(new TestDoc { Value = 1 }, cancellationToken: cts.Token);
	}

	[TestMethod]
	public async Task UniqueIndexes_GateReleasedWhenServiceCreatesThemAsync()
	{
		MongoMaintenanceService service = CreateService();
		await service.StartAsync(CancellationToken.None);
		try
		{
			string name = UniqueCollectionName();
			IMongoCollection<TestDoc> collection = _mongoService.GetCollection<TestDoc>(name, keys => keys.Ascending(x => x.GroupId), unique: true);

			await collection.InsertOneAsync(new TestDoc { GroupId = 1 });
			await WaitUntilAsync(() => IndexExistsAsync(name, "GroupId_1"), $"unique index on {name}");
		}
		finally
		{
			await service.StopAsync(CancellationToken.None);
			service.Dispose();
		}
	}

	[TestMethod]
	public async Task UniqueIndexes_GateTimesOutWhenIndexNeverAppearsAsync()
	{
		// No service running; the bounded wait must release operations on its own
		TimeSpan prevWaitTime = _mongoService.Settings.MongoUniqueIndexWaitTime;
		_mongoService.Settings.MongoUniqueIndexWaitTime = TimeSpan.FromMilliseconds(200.0);
		try
		{
			string name = UniqueCollectionName();
			Stopwatch timer = Stopwatch.StartNew();
			IMongoCollection<TestDoc> collection = _mongoService.GetCollection<TestDoc>(name, keys => keys.Ascending(x => x.GroupId), unique: true);

			using CancellationTokenSource cts = new CancellationTokenSource(TimeSpan.FromSeconds(10.0));
			await collection.InsertOneAsync(new TestDoc { GroupId = 1 }, cancellationToken: cts.Token);

			Assert.IsTrue(timer.ElapsedMilliseconds >= 100, $"Operation completed in {timer.ElapsedMilliseconds}ms; expected it to be held by the bounded wait");
			Assert.IsFalse(await IndexExistsAsync(name, "GroupId_1"));
		}
		finally
		{
			_mongoService.Settings.MongoUniqueIndexWaitTime = prevWaitTime;
		}
	}

	[TestMethod]
	public async Task UniqueIndexes_DuplicatesAutoQuarantinedAsync()
	{
		MongoMaintenanceService service = CreateService();
		await service.StartAsync(CancellationToken.None);
		try
		{
			// Seed duplicate documents; the second is newer (later ObjectId) and must survive
			string name = UniqueCollectionName();
			IMongoCollection<TestDoc> rawCollection = _mongoService.Database.GetCollection<TestDoc>(name);
			await rawCollection.InsertOneAsync(new TestDoc { GroupId = 1, Value = 1 });
			await rawCollection.InsertOneAsync(new TestDoc { GroupId = 1, Value = 2 });
			await rawCollection.InsertOneAsync(new TestDoc { GroupId = 2, Value = 3 });

			_mongoService.GetCollection<TestDoc>(name, keys => keys.Ascending(x => x.GroupId), unique: true);

			// Wait on the outcome, not on the index appearing: listIndexes reports an index build while it
			// is still in progress - including the first, doomed one - so the name showing up says nothing
			// about the quarantine and rebuild having happened. Measured on mongod 8.2: the index was
			// visible for 14 of 17 polls during a build which then failed on duplicates and left nothing.
			await WaitUntilAsync(
				async () => await rawCollection.CountDocumentsAsync(x => x.GroupId == 1) == 1 && await IndexExistsAsync(name, "GroupId_1"),
				$"duplicate quarantined and unique index built on {name}");

			// Newest duplicate survived; the loser was moved, not destroyed
			List<TestDoc> survivors = await rawCollection.Find(x => x.GroupId == 1).ToListAsync();
			Assert.AreEqual(1, survivors.Count);
			Assert.AreEqual(2, survivors[0].Value);
			Assert.AreEqual(2, await rawCollection.CountDocumentsAsync(FilterDefinition<TestDoc>.Empty));

			IMongoCollection<TestDoc> quarantine = _mongoService.Database.GetCollection<TestDoc>(name + ".DuplicateQuarantine");
			List<TestDoc> quarantined = await quarantine.Find(FilterDefinition<TestDoc>.Empty).ToListAsync();
			Assert.AreEqual(1, quarantined.Count);
			Assert.AreEqual(1, quarantined[0].Value);

			await WaitUntilAsync(
				() => Task.FromResult(_healthMonitor.GetReports().LastOrDefault().Status == HealthStatus.Healthy),
				"healthy report after auto-quarantine");
		}
		finally
		{
			await service.StopAsync(CancellationToken.None);
			service.Dispose();
		}
	}

	[TestMethod]
	public async Task UniqueIndexes_MultikeyConflictFallsBackToManualAsync()
	{
		// Two documents conflicting on one ELEMENT of a multikey index have different whole-array group
		// keys, so quarantine finds nothing; the failure must fall back to the manual path with no
		// documents removed.
		MongoMaintenanceService service = CreateService();
		await service.StartAsync(CancellationToken.None);
		try
		{
			string name = UniqueCollectionName();
			IMongoCollection<TestDoc> rawCollection = _mongoService.Database.GetCollection<TestDoc>(name);
			await rawCollection.InsertOneAsync(new TestDoc { Value = 1, Tags = new List<int> { 1, 2 } });
			await rawCollection.InsertOneAsync(new TestDoc { Value = 2, Tags = new List<int> { 1 } });

			_mongoService.GetCollection<TestDoc>(name, keys => keys.Ascending(x => x.Tags), unique: true);

			await WaitUntilAsync(
				() => Task.FromResult(_healthMonitor.GetReports().Any(x => x.Status == HealthStatus.Unhealthy && x.Message != null && x.Message.Contains(name, StringComparison.Ordinal))),
				"unhealthy report for multikey conflict");

			Assert.AreEqual(2, await rawCollection.CountDocumentsAsync(FilterDefinition<TestDoc>.Empty));
			Assert.IsFalse(await IndexExistsAsync(name, "Tags_1"));
		}
		finally
		{
			await service.StopAsync(CancellationToken.None);
			service.Dispose();
		}
	}

	[TestMethod]
	public async Task UniqueIndexes_DuplicateKeyReportsUnhealthyWhenAutoResolveDisabledAsync()
	{
		TimeSpan prevWaitTime = _mongoService.Settings.MongoUniqueIndexWaitTime;
		_mongoService.Settings.MongoUniqueIndexWaitTime = TimeSpan.FromMilliseconds(500.0);
		_mongoService.Settings.MongoIndexAutoResolveDuplicates = false;

		MongoMaintenanceService service = CreateService();
		await service.StartAsync(CancellationToken.None);
		try
		{
			// Seed duplicate documents so the unique index build fails with E11000
			string name = UniqueCollectionName();
			IMongoCollection<TestDoc> rawCollection = _mongoService.Database.GetCollection<TestDoc>(name);
			await rawCollection.InsertOneAsync(new TestDoc { GroupId = 1, Value = 1 });
			await rawCollection.InsertOneAsync(new TestDoc { GroupId = 1, Value = 2 });

			IMongoCollection<TestDoc> collection = _mongoService.GetCollection<TestDoc>(name, keys => keys.Ascending(x => x.GroupId), unique: true);

			await WaitUntilAsync(
				() => Task.FromResult(_healthMonitor.GetReports().Any(x => x.Status == HealthStatus.Unhealthy && x.Message != null && x.Message.Contains(name, StringComparison.Ordinal))),
				"unhealthy report for failed index build");

			// The collection is degraded, not poisoned; operations still complete
			await collection.InsertOneAsync(new TestDoc { GroupId = 2, Value = 3 });

			// Removing the duplicate lets the retry succeed
			await rawCollection.DeleteOneAsync(x => x.GroupId == 1 && x.Value == 2);
			await WaitUntilAsync(() => IndexExistsAsync(name, "GroupId_1"), $"unique index on {name} after removing duplicates");
			await WaitUntilAsync(
				() => Task.FromResult(_healthMonitor.GetReports().LastOrDefault().Status == HealthStatus.Healthy),
				"healthy report after recovery");
		}
		finally
		{
			await service.StopAsync(CancellationToken.None);
			service.Dispose();
			_mongoService.Settings.MongoUniqueIndexWaitTime = prevWaitTime;
			_mongoService.Settings.MongoIndexAutoResolveDuplicates = true;
		}
	}

	[TestMethod]
	public async Task UniqueIndexes_ExistingIndexReleasesGateWithoutBuildingAsync()
	{
		// Create the unique index directly, then register it through a service that cannot build;
		// the gate must release from the index check alone, well inside the default 30s cap.
		_serverInfo.WorkerModeActive = false;

		string name = UniqueCollectionName();
		IMongoCollection<TestDoc> rawCollection = _mongoService.Database.GetCollection<TestDoc>(name);
		await rawCollection.Indexes.CreateOneAsync(new CreateIndexModel<TestDoc>(
			Builders<TestDoc>.IndexKeys.Ascending(x => x.GroupId),
			new CreateIndexOptions { Name = "GroupId_1", Unique = true }));

		MongoMaintenanceService service = CreateService();
		await service.StartAsync(CancellationToken.None);
		try
		{
			IMongoCollection<TestDoc> collection = _mongoService.GetCollection<TestDoc>(name, keys => keys.Ascending(x => x.GroupId), unique: true);

			using CancellationTokenSource cts = new CancellationTokenSource(TimeSpan.FromSeconds(10.0));
			await collection.InsertOneAsync(new TestDoc { GroupId = 1 }, cancellationToken: cts.Token);
		}
		finally
		{
			await service.StopAsync(CancellationToken.None);
			service.Dispose();
			_serverInfo.WorkerModeActive = true;
		}
	}

	[TestMethod]
	public async Task ServerRunMode_ReportsButDoesNotCreateIndexesAsync()
	{
		_serverInfo.WorkerModeActive = false;

		MongoMaintenanceService service = CreateService();
		await service.StartAsync(CancellationToken.None);
		try
		{
			string name = UniqueCollectionName();
			_mongoService.GetCollection<TestDoc>(name, keys => keys.Ascending(x => x.Value));

			await WaitUntilAsync(
				() => Task.FromResult(_healthMonitor.GetReports().Any(x => x.Status == HealthStatus.Degraded && x.Message != null && x.Message.Contains(name, StringComparison.Ordinal))),
				"degraded report for outstanding index build");

			Assert.IsFalse(await IndexExistsAsync(name, "Value_1"));
		}
		finally
		{
			await service.StopAsync(CancellationToken.None);
			service.Dispose();
			_serverInfo.WorkerModeActive = true;
		}
	}

	[TestMethod]
	public async Task Shutdown_CompletesQuicklyWithPendingUpdatesAsync()
	{
		// A non-building instance holds its registrations forever; stopping must not wait on them
		_serverInfo.WorkerModeActive = false;

		MongoMaintenanceService service = CreateService();
		await service.StartAsync(CancellationToken.None);
		try
		{
			string name = UniqueCollectionName();
			_mongoService.GetCollection<TestDoc>(name, keys => keys.Ascending(x => x.GroupId), unique: true);
			await Task.Delay(200);

			Stopwatch timer = Stopwatch.StartNew();
			await service.StopAsync(CancellationToken.None);
			Assert.IsTrue(timer.Elapsed < TimeSpan.FromSeconds(5.0), $"StopAsync took {timer.Elapsed}");
		}
		finally
		{
			service.Dispose();
			_serverInfo.WorkerModeActive = true;
		}
	}

	[TestMethod]
	public async Task IndexBuild_StartAndCompletionAuditedAsInformationAsync()
	{
		MongoMaintenanceService service = CreateService();
		await service.StartAsync(CancellationToken.None);
		try
		{
			string name = UniqueCollectionName();
			_mongoService.GetCollection<TestDoc>(name, keys => keys.Ascending(x => x.Value));

			// Wait on the terminal entry, not on the index appearing or on "Created index": both of those
			// are emitted before the batch completion line, so asserting on it straight afterwards races
			// with the service still writing it.
			await WaitUntilAsync(
				() => Task.FromResult(_auditLog.GetEntries().Any(x => x.Message.StartsWith("Finished creating 1 index(es) in collection", StringComparison.Ordinal) && x.Message.Contains(name, StringComparison.Ordinal))),
				"audit entry for the completed batch");

			(LogLevel Level, string Message)[] entries = _auditLog.GetEntries()
				.Where(x => x.Message.Contains(name, StringComparison.Ordinal))
				.ToArray();

			// The lifecycle is audited as information; only failures audit above that
			Assert.IsTrue(entries.All(x => x.Level == LogLevel.Information), $"Expected information only, got: {String.Join("; ", entries.Select(x => $"{x.Level}: {x.Message}"))}");
			Assert.IsTrue(entries.Any(x => x.Message.StartsWith("Creating 1 index(es) in collection", StringComparison.Ordinal)), "Missing batch start entry");
			Assert.IsTrue(entries.Any(x => x.Message.StartsWith("Creating index Value_1", StringComparison.Ordinal)), "Missing per-index start entry");
			Assert.IsTrue(entries.Any(x => x.Message.StartsWith("Created index Value_1", StringComparison.Ordinal)), "Missing per-index completion entry");
			Assert.IsTrue(await IndexExistsAsync(name, "Value_1"));
		}
		finally
		{
			await service.StopAsync(CancellationToken.None);
			service.Dispose();
		}
	}

	[TestMethod]
	public async Task IndexBuild_ProgressReportedAtIntervalAsync()
	{
		// A local build takes milliseconds, so the interval is set below that to get at least one tick
		TimeSpan prevInterval = _mongoService.Settings.MongoIndexBuildProgressInterval;
		_mongoService.Settings.MongoIndexBuildProgressInterval = TimeSpan.FromMilliseconds(1.0);

		MongoMaintenanceService service = CreateService();
		await service.StartAsync(CancellationToken.None);
		try
		{
			string name = UniqueCollectionName();
			IMongoCollection<TestDoc> rawCollection = _mongoService.Database.GetCollection<TestDoc>(name);
			await rawCollection.InsertManyAsync(Enumerable.Range(0, 20000).Select(x => new TestDoc { GroupId = x % 100, Value = x }));

			_mongoService.GetCollection<TestDoc>(name, keys => keys.Ascending(x => x.Value));

			await WaitUntilAsync(() => IndexExistsAsync(name, "Value_1"), $"index on {name}");
			await WaitUntilAsync(
				() => Task.FromResult(_auditLog.GetEntries().Any(x => x.Message.StartsWith("Still creating index Value_1", StringComparison.Ordinal) && x.Message.Contains(name, StringComparison.Ordinal))),
				"progress entry for the in-flight build");
		}
		finally
		{
			await service.StopAsync(CancellationToken.None);
			service.Dispose();
			_mongoService.Settings.MongoIndexBuildProgressInterval = prevInterval;
		}
	}

	[TestMethod]
	public async Task IndexBuild_ProgressDisabledByZeroIntervalAsync()
	{
		TimeSpan prevInterval = _mongoService.Settings.MongoIndexBuildProgressInterval;
		_mongoService.Settings.MongoIndexBuildProgressInterval = TimeSpan.Zero;

		MongoMaintenanceService service = CreateService();
		await service.StartAsync(CancellationToken.None);
		try
		{
			string name = UniqueCollectionName();
			IMongoCollection<TestDoc> rawCollection = _mongoService.Database.GetCollection<TestDoc>(name);
			await rawCollection.InsertManyAsync(Enumerable.Range(0, 20000).Select(x => new TestDoc { GroupId = x % 100, Value = x }));

			_mongoService.GetCollection<TestDoc>(name, keys => keys.Ascending(x => x.Value));

			// Start and completion are still reported; only the interval ticks are suppressed
			await WaitUntilAsync(
				() => Task.FromResult(_auditLog.GetEntries().Any(x => x.Message.StartsWith("Finished creating 1 index(es) in collection", StringComparison.Ordinal) && x.Message.Contains(name, StringComparison.Ordinal))),
				"audit entry for the completed batch");

			Assert.IsTrue(_auditLog.GetEntries().Any(x => x.Message.StartsWith("Created index Value_1", StringComparison.Ordinal) && x.Message.Contains(name, StringComparison.Ordinal)));
			Assert.IsFalse(_auditLog.GetEntries().Any(x => x.Message.StartsWith("Still creating index", StringComparison.Ordinal) && x.Message.Contains(name, StringComparison.Ordinal)));
		}
		finally
		{
			await service.StopAsync(CancellationToken.None);
			service.Dispose();
			_mongoService.Settings.MongoIndexBuildProgressInterval = prevInterval;
		}
	}

	[TestMethod]
	public async Task BuildDisabled_GatesNothingAsync()
	{
		_mongoService.Settings.MongoIndexBuildEnabled = false;

		MongoMaintenanceService service = CreateService();
		await service.StartAsync(CancellationToken.None);
		try
		{
			// Wait time is left at its default; the insert completing quickly proves the service released
			// the gate rather than the bounded wait expiring.
			string name = UniqueCollectionName();
			IMongoCollection<TestDoc> collection = _mongoService.GetCollection<TestDoc>(name, keys => keys.Ascending(x => x.GroupId), unique: true);

			using CancellationTokenSource cts = new CancellationTokenSource(TimeSpan.FromSeconds(10.0));
			await collection.InsertOneAsync(new TestDoc { GroupId = 1 }, cancellationToken: cts.Token);

			Assert.IsFalse(await IndexExistsAsync(name, "GroupId_1"));
		}
		finally
		{
			await service.StopAsync(CancellationToken.None);
			service.Dispose();
			_mongoService.Settings.MongoIndexBuildEnabled = true;
		}
	}
}
