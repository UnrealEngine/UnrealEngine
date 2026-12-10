// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using EpicGames.Horde.Telemetry;
using EpicGames.Redis.Utility;
using HordeServer.Auditing;
using HordeServer.Configuration;
using HordeServer.Telemetry;
using HordeServer.Utilities;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Diagnostics.HealthChecks;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using MongoDB.Bson;
using MongoDB.Driver;
using StackExchange.Redis;

namespace HordeServer.Server
{
	/// <summary>
	/// Snapshot of a pending index update, published for the database status endpoint
	/// </summary>
	/// <param name="CollectionName">Name of the collection</param>
	/// <param name="MissingIndexes">Names of declared indexes which do not exist yet</param>
	/// <param name="FailedAttempts">Number of consecutive failed update attempts</param>
	/// <param name="LastError">Message from the most recent failure, if any</param>
	/// <param name="NextAttemptUtc">Time of the next update attempt</param>
	public record MongoIndexPendingUpdate(string CollectionName, IReadOnlyList<string> MissingIndexes, int FailedAttempts, string? LastError, DateTime? NextAttemptUtc);

	/// <summary>
	/// Published state of background index creation. Written by <see cref="MongoMaintenanceService"/> and read by
	/// the database status endpoint, so consumers do not need the hosted service itself to be resolvable.
	/// </summary>
	public sealed class MongoMaintenanceState
	{
		int _numCollections;
		IReadOnlyList<MongoIndexPendingUpdate> _pendingUpdates = Array.Empty<MongoIndexPendingUpdate>();

		/// <summary>
		/// Number of collections with declared indexes
		/// </summary>
		public int NumCollections => Volatile.Read(ref _numCollections);

		/// <summary>
		/// Registrations which have not been fully processed yet
		/// </summary>
		public IReadOnlyList<MongoIndexPendingUpdate> PendingUpdates => Volatile.Read(ref _pendingUpdates);

		internal void Update(int numCollections, IReadOnlyList<MongoIndexPendingUpdate> pendingUpdates)
		{
			Volatile.Write(ref _numCollections, numCollections);
			Volatile.Write(ref _pendingUpdates, pendingUpdates);
		}
	}

	/// <summary>
	/// Background database maintenance and diagnostics:
	///
	/// Creates collection indexes declared through <see cref="MongoService.GetCollection{T}(String, IEnumerable{MongoIndex{T}})"/>
	/// off the startup path. Collection operations are never blocked on index creation; collections declaring
	/// unique indexes are gated only by a bounded wait for those indexes
	/// (see <see cref="ServerSettings.MongoUniqueIndexWaitTime"/>), released as soon as they are confirmed to
	/// exist. Index creation runs only on instances with the Worker run mode active and read-only mode
	/// disabled; every instance reports per-collection index state through the server status service.
	///
	/// Also collects database statistics, performance and activity diagnostics on a regular cadence,
	/// emitting them to the server log and to telemetry. The database audit log carries the lifecycle of
	/// index creation as information - start, progress every
	/// <see cref="ServerSettings.MongoIndexBuildProgressInterval"/> while a build runs, and completion -
	/// plus warnings and errors: persistent index build failures, duplicate quarantines, manual-cleanup
	/// conflicts, long-running operations, repeatedly-scanned collections, index creation blocked or
	/// disabled, and unique index builds which outlast the bounded gate. Routine statistics stay in the
	/// server log. The service also probes whether the database accepts operation comments before enabling
	/// caller attribution (<see cref="MongoOperationComments"/>, <see cref="MongoOperationTracker"/>).
	/// </summary>
	public sealed class MongoMaintenanceService : BackgroundService
	{
		/// <summary>
		/// Audit log subject for database maintenance events
		/// </summary>
		public const string AuditLogSubject = "server";

		/// <summary>
		/// Bookkeeping for a registration which has not been fully processed yet
		/// </summary>
		sealed class PendingUpdate
		{
			public MongoIndexRegistration Registration { get; }
			public IReadOnlyList<string> MissingIndexes { get; set; } = Array.Empty<string>();
			public int FailedAttempts { get; set; }
			public DateTime NextAttemptUtc { get; set; }
			public Exception? LastError { get; set; }
			public bool LoggedSkip { get; set; }
			public bool LoggedSchemaSkip { get; set; }
			public bool LoggedRemoveWarnings { get; set; }

			public PendingUpdate(MongoIndexRegistration registration)
				=> Registration = registration;
		}

		static readonly RedisKey s_schemaLockKey = new RedisKey("server/schema-upgrade/lock");
		static readonly RedisKey s_diagnosticsLockKey = new RedisKey("server/database-diagnostics/lock");
		static readonly RedisKey s_collScansKey = new RedisKey("server/database-diagnostics/coll-scans");
		static readonly RedisKey s_slowOpsLockKey = new RedisKey("server/database-slowops/lock");
		static readonly TimeSpan s_slowOpsCheckInterval = TimeSpan.FromMinutes(1.0);

		/// <summary>
		/// Failed attempts at which an index build failure stops auditing as a transient warning and
		/// escalates to an error
		/// </summary>
		internal const int PersistentFailureAttempts = 3;

		/// <summary>
		/// Expiry for the cluster-wide gate on recurring audit warnings. The warnings latch once per
		/// process, but the audit log is shared, so without the gate every instance boot re-audits the
		/// same facts and a rollout floods the log with identical lines.
		/// </summary>
		static readonly TimeSpan s_recurringAuditInterval = TimeSpan.FromDays(1.0);

		readonly MongoService _mongoService;
		readonly IServerInfo _serverInfo;
		readonly IRedisService _redisService;
		readonly IAuditLogChannel<string> _auditLog;
		readonly MongoMaintenanceState _state;
		readonly IHealthMonitor _health;
		readonly ILogger _logger;

		// Registered by the Analytics plugin; null when it is disabled
		readonly ITelemetryWriter? _telemetryWriter;
		DateTime _lastSlowOpEmitUtc = DateTime.UtcNow;

		HealthStatus? _lastReportedStatus;
		string? _lastReportedMessage;

		// Latched once per service instance; only touched from the single registration-processing loop
		bool _loggedSchemaVersionBlock;

		/// <summary>
		/// Interval between passes while registrations are outstanding. Internal so tests can tighten it.
		/// </summary>
		internal TimeSpan PollInterval { get; set; } = TimeSpan.FromSeconds(15.0);

		/// <summary>
		/// Base delay before retrying a failed index update; doubles per failure up to <see cref="MaxRetryDelay"/>
		/// </summary>
		internal TimeSpan RetryBaseDelay { get; set; } = TimeSpan.FromSeconds(15.0);

		/// <summary>
		/// Upper bound on the retry delay
		/// </summary>
		internal TimeSpan MaxRetryDelay { get; set; } = TimeSpan.FromMinutes(5.0);

		/// <summary>
		/// Constructor
		/// </summary>
		public MongoMaintenanceService(MongoService mongoService, IServerInfo serverInfo, IRedisService redisService, IHttpContextAccessor httpContextAccessor, IAuditLog<string> auditLog, MongoMaintenanceState state, IHealthMonitor<MongoMaintenanceService> health, IServiceProvider serviceProvider, ILogger<MongoMaintenanceService> logger)
		{
			_mongoService = mongoService;
			_serverInfo = serverInfo;
			_redisService = redisService;
			_auditLog = auditLog[AuditLogSubject];
			_state = state;
			_health = health;
			_health.SetName("MongoIndexes");
			_telemetryWriter = serviceProvider.GetService<ITelemetryWriter>();
			_logger = logger;

			MongoOperationComments.Configure(httpContextAccessor);

			// Read the config without blocking: operations issued before it has loaded (including those issued while
			// loading it) must not wait for it, and get no time limit
			ConfigService? configService = serviceProvider.GetService<ConfigService>();
			if (configService != null)
			{
				MongoOperationComments.ConfigureDatabaseTimeout(() => configService.TryGetCurrentConfig(out GlobalConfig? globalConfig) ? globalConfig.Timeouts.Database : null);
			}

			MongoOperationTracker.Instance.Configure(mongoService.Settings.MongoSlowOperationTime, logger);
		}

		/// <inheritdoc/>
		protected override async Task ExecuteAsync(CancellationToken stoppingToken)
		{
			if (_mongoService.Settings.MongoOperationComments)
			{
				await ProbeOperationCommentsAsync(stoppingToken);
			}
			await Task.WhenAll(ProcessRegistrationsAsync(stoppingToken), RunDiagnosticsAsync(stoppingToken), RunOperationTelemetryAsync(stoppingToken), MonitorSlowOperationsAsync(stoppingToken));
		}

		/// <summary>
		/// Cluster-wide gate for recurring audit warnings: returns true at most once per
		/// <see cref="s_recurringAuditInterval"/> across all instances. Fails open, so a Redis problem
		/// cannot suppress a warning.
		/// </summary>
		async Task<bool> ShouldAuditRecurringWarningAsync(string key)
		{
			try
			{
				return await _redisService.GetDatabase().StringSetAsync($"server/database-audit-warned/{key}", RedisValue.EmptyString, s_recurringAuditInterval, When.NotExists);
			}
			catch (Exception)
			{
				return true;
			}
		}

		/// <summary>
		/// Activates operation comments once the database is confirmed to accept them. Amazon DocumentDB
		/// support for command comments is not guaranteed, and stamping without this check would fail every
		/// operation on an incompatible server.
		/// </summary>
		async Task ProbeOperationCommentsAsync(CancellationToken cancellationToken)
		{
			try
			{
				IMongoCollection<BsonDocument> collection = _mongoService.Database.GetCollection<BsonDocument>("Singletons");
				await collection.Find(FilterDefinition<BsonDocument>.Empty, new FindOptions { Comment = "horde-operation-comment-probe" }).Limit(1).FirstOrDefaultAsync(cancellationToken);

				MongoOperationComments.Enable();
				_logger.LogInformation("Database operation comments enabled; request-issued operations are attributed in currentOp");
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Database does not accept operation comments; request attribution in currentOp is disabled: {Message}", ex.Message);
				if (await ShouldAuditRecurringWarningAsync("operation-comments-unsupported"))
				{
					_auditLog.LogWarning("Database does not accept operation comments; request attribution in currentOp is disabled: {Message}", ex.Message);
				}
			}
		}

		/// <summary>
		/// Reports database operations running longer than <see cref="ServerSettings.MongoSlowOperationTime"/>
		/// to the audit log, using the $currentOp pattern Amazon DocumentDB documents for finding
		/// long-running queries. One instance cluster-wide sweeps per check interval. This catches operations
		/// still in flight - including ones that never complete; completed operations are measured by
		/// <see cref="MongoOperationTracker"/>, which feeds the slowest-operations rollup.
		/// </summary>
		async Task MonitorSlowOperationsAsync(CancellationToken stoppingToken)
		{
			TimeSpan threshold = _mongoService.Settings.MongoSlowOperationTime;
			if (threshold <= TimeSpan.Zero)
			{
				return;
			}

			try
			{
				for (; ; )
				{
					try
					{
						await using RedisLock slowOpsLock = new(_redisService.GetDatabase(), s_slowOpsLockKey);
						if (await slowOpsLock.AcquireAsync(s_slowOpsCheckInterval, releaseOnDispose: false))
						{
							await CheckSlowOperationsAsync(threshold, stoppingToken);
						}
					}
					catch (OperationCanceledException) when (stoppingToken.IsCancellationRequested)
					{
						throw;
					}
					catch (Exception ex)
					{
						_logger.LogDebug(ex, "Unable to check for slow database operations: {Message}", ex.Message);
					}

					await Task.Delay(s_slowOpsCheckInterval, stoppingToken);
				}
			}
			catch (OperationCanceledException) when (stoppingToken.IsCancellationRequested)
			{
				// Application is shutting down
			}
		}

		async Task CheckSlowOperationsAsync(TimeSpan threshold, CancellationToken cancellationToken)
		{
			string namespacePrefix = _mongoService.Database.DatabaseNamespace.DatabaseName + ".";

			IMongoDatabase adminDatabase = _mongoService.GetClient().GetDatabase("admin");
			PipelineDefinition<NoPipelineInput, BsonDocument> pipeline = new BsonDocument[]
			{
				new BsonDocument("$currentOp", new BsonDocument { { "allUsers", true }, { "idleConnections", false } }),
				new BsonDocument("$match", new BsonDocument("secs_running", new BsonDocument("$gte", threshold.TotalSeconds)))
			};

			using (IAsyncCursor<BsonDocument> cursor = await adminDatabase.AggregateAsync(pipeline, cancellationToken: cancellationToken))
			{
				while (await cursor.MoveNextAsync(cancellationToken))
				{
					foreach (BsonDocument op in cursor.Current)
					{
						string ns = op.TryGetValue("ns", out BsonValue? nsValue) ? (nsValue.ToString() ?? String.Empty) : String.Empty;
						if (!ns.StartsWith(namespacePrefix, StringComparison.Ordinal))
						{
							continue;
						}

						// This service's own builds run for as long as the build takes, and are already reported
						// with progress by CreateIndexWithProgressAsync; warning about them here says nothing new.
						if (IsIndexBuildOp(op))
						{
							continue;
						}

						// Only report operations just past the threshold; the sweep lock rotates between
						// instances, so this window keeps a long operation from being re-reported every sweep
						// without needing shared dedup state.
						double secsRunning = GetStat(op, "secs_running");
						if (secsRunning >= threshold.TotalSeconds + (2.0 * s_slowOpsCheckInterval.TotalSeconds))
						{
							continue;
						}

						string opType = op.TryGetValue("op", out BsonValue? opValue) ? (opValue.ToString() ?? "?") : "?";
						string opId = op.TryGetValue("opid", out BsonValue? opIdValue) ? (opIdValue.ToString() ?? "?") : "?";

						// Operations stamped by MongoOperationComments carry their caller in the comment
						string attribution = "";
						if (op.TryGetValue("command", out BsonValue? command) && command is BsonDocument commandDoc
							&& commandDoc.TryGetValue("comment", out BsonValue? comment) && comment.ToString() is string commentText && commentText.Length > 0)
						{
							attribution = $" - {commentText}";
						}

						_logger.LogWarning("Slow database operation on {Namespace}: {OpType} running for {RunningTime}s (opid {OpId}){Attribution}", ns, opType, (long)secsRunning, opId, attribution);
						_auditLog.LogWarning("Slow database operation on {Namespace}: {OpType} running for {RunningTime}s (opid {OpId}){Attribution}", ns, opType, (long)secsRunning, opId, attribution);
					}
				}
			}
		}

		/// <summary>
		/// Writes database statistics, performance and activity entries to the server log and telemetry on a
		/// regular cadence (<see cref="ServerSettings.MongoDiagnosticsInterval"/>). Acquiring a non-renewing Redis lock whose
		/// expiry is the cadence means one instance cluster-wide emits per interval. Every command used
		/// (dbStats, serverStatus, collStats, currentOp) is also supported by Amazon DocumentDB.
		/// </summary>
		async Task RunDiagnosticsAsync(CancellationToken stoppingToken)
		{
			TimeSpan interval = _mongoService.Settings.MongoDiagnosticsInterval;
			if (interval <= TimeSpan.Zero)
			{
				return;
			}

			try
			{
				for (; ; )
				{
					try
					{
						await using RedisLock diagnosticsLock = new(_redisService.GetDatabase(), s_diagnosticsLockKey);
						if (await diagnosticsLock.AcquireAsync(interval, releaseOnDispose: false))
						{
							BsonDocument stats = await _mongoService.Database.RunCommandAsync<BsonDocument>(new BsonDocument("dbStats", 1), null, stoppingToken);
							// Routine snapshots go to the server log and telemetry; the audit log carries warnings and errors only
							_logger.LogInformation("Database stats: {NumCollections} collections, {NumDocuments} documents, {DataSize} data, {StorageSize} storage, {NumIndexes} indexes using {IndexSize}, {NumPendingUpdates} pending index update(s)",
								(long)GetStat(stats, "collections"), (long)GetStat(stats, "objects"), FormatSize(GetStat(stats, "dataSize")), FormatSize(GetStat(stats, "storageSize")), (long)GetStat(stats, "indexes"), FormatSize(GetStat(stats, "indexSize")), _state.PendingUpdates.Count);

							await CollectPerfDiagnosticsAsync(stats, stoppingToken);
						}
					}
					catch (OperationCanceledException) when (stoppingToken.IsCancellationRequested)
					{
						throw;
					}
					catch (Exception ex)
					{
						_logger.LogWarning(ex, "Unable to collect database diagnostics: {Message}", ex.Message);
					}

					await Task.Delay(interval, stoppingToken);
				}
			}
			catch (OperationCanceledException) when (stoppingToken.IsCancellationRequested)
			{
				// Application is shutting down
			}
		}

		/// <summary>
		/// Flushes and emits this instance's operation aggregates on their own cadence
		/// (<see cref="ServerSettings.MongoOperationTelemetryInterval"/>). Aggregates are per-process, so every
		/// instance emits its own, independent of the cluster-wide diagnostics lock. The cadence is kept apart
		/// from the diagnostics pass because the aggregates hold a bounded number of keys per interval, and an
		/// hour of traffic exhausts them.
		/// </summary>
		async Task RunOperationTelemetryAsync(CancellationToken stoppingToken)
		{
			TimeSpan interval = _mongoService.Settings.MongoOperationTelemetryInterval;
			if (interval <= TimeSpan.Zero)
			{
				return;
			}

			try
			{
				for (; ; )
				{
					await Task.Delay(interval, stoppingToken);
					try
					{
						EmitOperationTelemetry();
					}
					catch (Exception ex)
					{
						_logger.LogDebug(ex, "Unable to emit operation telemetry: {Message}", ex.Message);
					}
				}
			}
			catch (OperationCanceledException) when (stoppingToken.IsCancellationRequested)
			{
				// Application is shutting down
			}
		}

		/// <summary>
		/// Writes a performance entry to the server log: operation rates from two serverStatus samples,
		/// connection counts, and the busiest collections from a collStats sweep. Amazon DocumentDB reports
		/// per-collection collScans/idxScans counters through collStats; when they are absent (plain MongoDB),
		/// collections are ranked by size instead. Emits database and per-collection statistics as telemetry
		/// events when <see cref="ServerSettings.MongoTelemetryEnabled"/> is set and the Analytics plugin is
		/// available. Failures are logged and skipped - perf data is best-effort.
		/// </summary>
		async Task CollectPerfDiagnosticsAsync(BsonDocument dbStats, CancellationToken cancellationToken)
		{
			try
			{
				// Sample operation counters over a short window to compute rates
				TimeSpan sampleWindow = TimeSpan.FromSeconds(5.0);
				BsonDocument statusBefore = await _mongoService.Database.RunCommandAsync<BsonDocument>(new BsonDocument("serverStatus", 1), null, cancellationToken);
				await Task.Delay(sampleWindow, cancellationToken);
				BsonDocument statusAfter = await _mongoService.Database.RunCommandAsync<BsonDocument>(new BsonDocument("serverStatus", 1), null, cancellationToken);

				double OpRate(string name)
				{
					double before = (statusBefore.GetValue("opcounters", null) as BsonDocument)?.GetValue(name, 0)?.ToDouble() ?? 0.0;
					double after = (statusAfter.GetValue("opcounters", null) as BsonDocument)?.GetValue(name, 0)?.ToDouble() ?? 0.0;
					return Math.Max(0.0, (after - before) / sampleWindow.TotalSeconds);
				}

				BsonDocument? connections = statusAfter.GetValue("connections", null) as BsonDocument;
				long connectionsCurrent = (long)(connections?.GetValue("current", 0)?.ToDouble() ?? 0.0);
				long connectionsAvailable = (long)(connections?.GetValue("available", 0)?.ToDouble() ?? 0.0);

				// Rank collections by collection scans when the counters exist, otherwise by size
				List<(string Name, double CollScans, double Size)> collectionStats = new List<(string, double, double)>();
				using (IAsyncCursor<string> cursor = await _mongoService.Database.ListCollectionNamesAsync(cancellationToken: cancellationToken))
				{
					foreach (string collectionName in await cursor.ToListAsync(cancellationToken))
					{
						try
						{
							BsonDocument collStats = await _mongoService.Database.RunCommandAsync<BsonDocument>(new BsonDocument("collStats", collectionName), null, cancellationToken);
							collectionStats.Add((collectionName, GetStat(collStats, "collScans"), GetStat(collStats, "size")));
						}
						catch (MongoException)
						{
							// Views and virtual collections may reject collStats
						}
					}
				}

				bool hasCollScans = collectionStats.Any(x => x.CollScans > 0.0);
				string topMetric = hasCollScans ? "collection scans" : "size";
				string topCollections = String.Join(", ", collectionStats
					.OrderByDescending(x => hasCollScans ? x.CollScans : x.Size)
					.Take(5)
					.Select(x => hasCollScans ? $"{x.Name} ({(long)x.CollScans})" : $"{x.Name} ({FormatSize(x.Size)})"));

				_logger.LogInformation("Database perf: {ConnectionsCurrent} connections ({ConnectionsAvailable} available), ops/sec {InsertRate} insert, {QueryRate} query, {UpdateRate} update, {DeleteRate} delete, {CommandRate} command; top collections by {TopMetric}: {TopCollections}",
					connectionsCurrent, connectionsAvailable, OpRate("insert").ToString("n1"), OpRate("query").ToString("n1"), OpRate("update").ToString("n1"), OpRate("delete").ToString("n1"), OpRate("command").ToString("n1"), topMetric, topCollections);

				if (_mongoService.Settings.MongoTelemetryEnabled && _telemetryWriter is { Enabled: true })
				{
					_telemetryWriter.WriteEvent(TelemetryStoreId.Default, new DatabaseStatsTelemetry
					{
						NumCollections = (long)GetStat(dbStats, "collections"),
						NumDocuments = (long)GetStat(dbStats, "objects"),
						DataSize = GetStat(dbStats, "dataSize"),
						StorageSize = GetStat(dbStats, "storageSize"),
						NumIndexes = (long)GetStat(dbStats, "indexes"),
						IndexSize = GetStat(dbStats, "indexSize"),
						Connections = connectionsCurrent,
						InsertRate = OpRate("insert"),
						QueryRate = OpRate("query"),
						UpdateRate = OpRate("update"),
						DeleteRate = OpRate("delete"),
						CommandRate = OpRate("command"),
						PendingIndexUpdates = _state.PendingUpdates.Count
					});
				}

				await CollectActivitySnapshotAsync(cancellationToken);
				ReportSlowestOperations();
				await EmitCollectionStatsAsync(collectionStats, hasCollScans);
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch (Exception ex)
			{
				_logger.LogDebug(ex, "Unable to collect database perf diagnostics: {Message}", ex.Message);
			}
		}

		/// <summary>
		/// Writes a breakdown of currently active operations by type, collection, and wait state to the
		/// server log. WaitState is reported by Amazon DocumentDB and explains what operations are blocked on;
		/// $currentOp enumerates the in-memory operation table, so this costs milliseconds.
		/// </summary>
		async Task CollectActivitySnapshotAsync(CancellationToken cancellationToken)
		{
			Dictionary<string, int> opsByType = new Dictionary<string, int>(StringComparer.Ordinal);
			Dictionary<string, int> opsByCollection = new Dictionary<string, int>(StringComparer.Ordinal);
			Dictionary<string, int> opsByWaitState = new Dictionary<string, int>(StringComparer.Ordinal);
			double longestRunningSecs = 0.0;
			int numActiveOps = 0;

			string namespacePrefix = _mongoService.Database.DatabaseNamespace.DatabaseName + ".";
			IMongoDatabase adminDatabase = _mongoService.GetClient().GetDatabase("admin");
			PipelineDefinition<NoPipelineInput, BsonDocument> activeOpsPipeline = new BsonDocument[]
			{
				new BsonDocument("$currentOp", new BsonDocument { { "allUsers", true }, { "idleConnections", false } })
			};
			using (IAsyncCursor<BsonDocument> opsCursor = await adminDatabase.AggregateAsync(activeOpsPipeline, cancellationToken: cancellationToken))
			{
				while (await opsCursor.MoveNextAsync(cancellationToken))
				{
					foreach (BsonDocument op in opsCursor.Current)
					{
						string ns = op.TryGetValue("ns", out BsonValue? nsValue) ? (nsValue.ToString() ?? String.Empty) : String.Empty;
						if (!ns.StartsWith(namespacePrefix, StringComparison.Ordinal))
						{
							continue;
						}

						numActiveOps++;
						string opType = op.TryGetValue("op", out BsonValue? opValue) ? (opValue.ToString() ?? "?") : "?";
						opsByType[opType] = opsByType.GetValueOrDefault(opType) + 1;

						string collectionName = ns.Substring(namespacePrefix.Length);
						opsByCollection[collectionName] = opsByCollection.GetValueOrDefault(collectionName) + 1;

						if (op.TryGetValue("WaitState", out BsonValue? waitState) && waitState.ToString() is string waitStateName && waitStateName.Length > 0)
						{
							opsByWaitState[waitStateName] = opsByWaitState.GetValueOrDefault(waitStateName) + 1;
						}

						longestRunningSecs = Math.Max(longestRunningSecs, GetStat(op, "secs_running"));
					}
				}
			}

			string opTypes = opsByType.Count > 0 ? String.Join(", ", opsByType.OrderByDescending(x => x.Value).Select(x => $"{x.Value} {x.Key}")) : "none";
			string busiestCollections = opsByCollection.Count > 0 ? String.Join(", ", opsByCollection.OrderByDescending(x => x.Value).Take(5).Select(x => $"{x.Key} ({x.Value})")) : "none";
			string waitStates = opsByWaitState.Count > 0 ? $"; wait states: {String.Join(", ", opsByWaitState.OrderByDescending(x => x.Value).Select(x => $"{x.Key} ({x.Value})"))}" : "";

			_logger.LogInformation("Database activity: {NumActiveOps} active operation(s) - {OpTypes}; busiest collections: {BusiestCollections}; longest running {LongestRunningSecs}s{WaitStates}",
				numActiveOps, opTypes, busiestCollections, longestRunningSecs.ToString("n1"), waitStates);
		}

		/// <summary>
		/// Writes the slowest completed operations in the tracking window to the server log, with caller
		/// attribution where operations were stamped. Individual operations also flow to telemetry; the
		/// audit log carries warnings and errors only.
		/// </summary>
		void ReportSlowestOperations()
		{
			IReadOnlyList<MongoSlowOperation> slowestOps = MongoOperationTracker.Instance.GetSlowOperations();
			if (slowestOps.Count > 0)
			{
				string summary = String.Join("; ", slowestOps.Take(5).Select(x => $"{x.Duration.TotalSeconds:n2}s {x.Command} on {x.Collection}{((x.Attribution != null) ? $" ({x.Attribution})" : "")}"));
				_logger.LogInformation("Slowest operations (last hour): {SlowestOperations}", summary);
			}
		}

		/// <summary>
		/// Emits per-collection statistics as telemetry, and warns on sizable collections which were scanned
		/// since the previous diagnostics pass. Amazon DocumentDB reports per-collection collScans counters;
		/// plain MongoDB does not, and the counters read as zero. The previous counters live in Redis because
		/// the diagnostics lock rotates between instances, and the first pass only records a baseline.
		/// </summary>
		async Task EmitCollectionStatsAsync(List<(string Name, double CollScans, double Size)> collectionStats, bool hasCollScans)
		{
			const double MinSizeForScanWarning = 10.0 * 1024.0 * 1024.0;
			const int MaxScanWarnings = 3;

			IDatabase redis = _redisService.GetDatabase();
			Dictionary<string, double> prevCollScans = (await redis.HashGetAllAsync(s_collScansKey)).ToDictionary(x => x.Name.ToString(), x => (double)x.Value, StringComparer.Ordinal);

			int numWarnings = 0;
			foreach ((string name, double collScans, double size) in collectionStats.OrderByDescending(x => x.CollScans))
			{
				double scansDelta = prevCollScans.TryGetValue(name, out double prevScans) ? Math.Max(0.0, collScans - prevScans) : 0.0;

				if (_mongoService.Settings.MongoTelemetryEnabled && _telemetryWriter is { Enabled: true })
				{
					_telemetryWriter.WriteEvent(TelemetryStoreId.Default, new DatabaseCollectionStatsTelemetry
					{
						Collection = name,
						Size = size,
						CollScansTotal = (long)collScans,
						CollScansDelta = (long)scansDelta
					});
				}

				if (hasCollScans && numWarnings < MaxScanWarnings && size >= MinSizeForScanWarning && scansDelta > 0.0)
				{
					_logger.LogWarning("Collection {CollectionName} ({Size}) was scanned {ScanCount} times since the last diagnostics pass; queries may be missing an index.", name, FormatSize(size), (long)scansDelta);
					_auditLog.LogWarning("Collection {CollectionName} ({Size}) was scanned {ScanCount} times since the last diagnostics pass; queries may be missing an index.", name, FormatSize(size), (long)scansDelta);
					numWarnings++;
				}
			}

			await redis.HashSetAsync(s_collScansKey, collectionStats.Select(x => new HashEntry(x.Name, x.CollScans)).ToArray());
		}

		/// <summary>
		/// Emits this instance's operation aggregates and newly-recorded slow operations as telemetry.
		/// Aggregates are flushed regardless so they cannot grow across intervals when telemetry is disabled.
		/// </summary>
		void EmitOperationTelemetry()
		{
			(IReadOnlyList<MongoOperationAggregate> aggregates, TimeSpan interval) = MongoOperationTracker.Instance.FlushAggregates();
			if (!_mongoService.Settings.MongoTelemetryEnabled || _telemetryWriter is not { Enabled: true })
			{
				return;
			}

			foreach (MongoOperationAggregate aggregate in aggregates)
			{
				_telemetryWriter.WriteEvent(TelemetryStoreId.Default, new DatabaseOperationsTelemetry
				{
					User = aggregate.User,
					Method = aggregate.Method,
					Route = aggregate.Route,
					Collection = aggregate.Collection,
					Command = aggregate.Command,
					OpCount = aggregate.Count,
					TotalDurationMs = aggregate.TotalMs,
					MaxDurationMs = aggregate.MaxMs,
					IntervalSeconds = interval.TotalSeconds
				});
			}

			foreach (MongoSlowOperation slowOp in MongoOperationTracker.Instance.GetSlowOperations().Where(x => x.TimeUtc > _lastSlowOpEmitUtc))
			{
				_telemetryWriter.WriteEvent(TelemetryStoreId.Default, new DatabaseSlowOperationTelemetry
				{
					CompletedAt = slowOp.TimeUtc,
					DurationMs = slowOp.Duration.TotalMilliseconds,
					Command = slowOp.Command,
					Collection = slowOp.Collection,
					User = slowOp.User,
					Method = slowOp.Method,
					Route = slowOp.Route,
					TraceId = slowOp.TraceId
				});
				_lastSlowOpEmitUtc = (slowOp.TimeUtc > _lastSlowOpEmitUtc) ? slowOp.TimeUtc : _lastSlowOpEmitUtc;
			}
		}

		static double GetStat(BsonDocument stats, string name)
			=> stats.TryGetValue(name, out BsonValue? value) ? value.ToDouble() : 0.0;

		static string FormatSize(double sizeBytes)
		{
			if (sizeBytes >= 1024.0 * 1024.0 * 1024.0)
			{
				return $"{sizeBytes / (1024.0 * 1024.0 * 1024.0):n1}gb";
			}
			if (sizeBytes >= 1024.0 * 1024.0)
			{
				return $"{sizeBytes / (1024.0 * 1024.0):n1}mb";
			}
			return $"{sizeBytes / 1024.0:n1}kb";
		}

		/// <summary>
		/// Drains index registrations and brings collection indexes up to date
		/// </summary>
		async Task ProcessRegistrationsAsync(CancellationToken stoppingToken)
		{
			List<PendingUpdate> pendingUpdates = new List<PendingUpdate>();
			ChannelReader<MongoIndexRegistration> reader = _mongoService.IndexRegistrations;

			Task<bool>? waitForRegistrationTask = null;
			try
			{
				for (; ; )
				{
					// Wait for a new registration; while updates are outstanding, also wake up on the poll interval
					waitForRegistrationTask ??= reader.WaitToReadAsync(stoppingToken).AsTask();
					if (pendingUpdates.Count == 0)
					{
						if (!await waitForRegistrationTask)
						{
							break;
						}
						waitForRegistrationTask = null;
					}
					else
					{
						Task completedTask = await Task.WhenAny(waitForRegistrationTask, Task.Delay(PollInterval, stoppingToken));
						if (completedTask == waitForRegistrationTask)
						{
							if (!await waitForRegistrationTask)
							{
								break;
							}
							waitForRegistrationTask = null;
						}
					}

					int numNewRegistrations = 0;
					while (reader.TryRead(out MongoIndexRegistration? registration))
					{
						pendingUpdates.Add(new PendingUpdate(registration));
						numNewRegistrations++;
					}
					if (numNewRegistrations > 0)
					{
						// Registrations are processed one collection at a time behind a cluster-wide lock, so
						// the depth of the queue explains how long a collection at the back may wait before
						// its build even starts. The collections themselves are not named here - each one
						// already logged its declared indexes as it was queued.
						_logger.LogInformation("Processing index registrations for {NumNewCollections} newly declared collection(s); {NumPendingCollections} collection(s) outstanding in total",
							numNewRegistrations, pendingUpdates.Count);
					}

					// Release unique-index gates before any (potentially slow) builds below; a long build for
					// one collection must not leave operations on every collection queued behind it waiting out
					// the full bounded gate.
					foreach (PendingUpdate pendingUpdate in pendingUpdates)
					{
						if (!pendingUpdate.Registration.UniqueIndexesReady.Task.IsCompleted)
						{
							try
							{
								await TryReleaseUniqueIndexGateAsync(pendingUpdate.Registration, stoppingToken);
							}
							catch (OperationCanceledException) when (stoppingToken.IsCancellationRequested)
							{
								throw;
							}
							catch (Exception ex)
							{
								// The full update pass below owns failure handling and reporting
								_logger.LogDebug(ex, "Unable to check unique indexes for collection {CollectionName}: {Message}", pendingUpdate.Registration.CollectionName, ex.Message);
							}
						}
					}

					DateTime utcNow = DateTime.UtcNow;
					foreach (PendingUpdate pendingUpdate in pendingUpdates.Where(x => x.NextAttemptUtc <= utcNow).ToList())
					{
						try
						{
							if (await TryUpdateIndexesAsync(pendingUpdate, stoppingToken))
							{
								pendingUpdates.Remove(pendingUpdate);
							}
							else
							{
								// A pass which completes without throwing clears any earlier failure, so a
								// transient error cannot leave the subsystem reported unhealthy indefinitely.
								pendingUpdate.FailedAttempts = 0;
								pendingUpdate.LastError = null;
								pendingUpdate.NextAttemptUtc = DateTime.UtcNow + PollInterval;
							}
						}
						catch (OperationCanceledException) when (stoppingToken.IsCancellationRequested)
						{
							throw;
						}
						catch (Exception ex)
						{
							pendingUpdate.FailedAttempts++;
							pendingUpdate.LastError = ex;

							TimeSpan retryDelay = TimeSpan.FromTicks(Math.Min(RetryBaseDelay.Ticks << Math.Min(pendingUpdate.FailedAttempts - 1, 30), MaxRetryDelay.Ticks));
							pendingUpdate.NextAttemptUtc = DateTime.UtcNow + retryDelay;

							// The first couple of failures are usually transient (elections, timeouts) and the
							// retry absorbs them, so they audit as warnings; a build still failing on the third
							// attempt is a persistent problem and escalates to an error.
							if (pendingUpdate.FailedAttempts >= PersistentFailureAttempts)
							{
								_logger.LogError(ex, "Error updating indexes for collection {CollectionName} (attempt {Attempt}); retrying in {RetryDelay}: {Message}", pendingUpdate.Registration.CollectionName, pendingUpdate.FailedAttempts, retryDelay, ex.Message);
								_auditLog.LogError("Error updating indexes for collection {CollectionName} (attempt {Attempt}); retrying in {RetryDelay}: {Message}", pendingUpdate.Registration.CollectionName, pendingUpdate.FailedAttempts, retryDelay, ex.Message);
							}
							else
							{
								_logger.LogWarning(ex, "Error updating indexes for collection {CollectionName} (attempt {Attempt}); retrying in {RetryDelay}: {Message}", pendingUpdate.Registration.CollectionName, pendingUpdate.FailedAttempts, retryDelay, ex.Message);
								_auditLog.LogWarning("Error updating indexes for collection {CollectionName} (attempt {Attempt}); retrying in {RetryDelay}: {Message}", pendingUpdate.Registration.CollectionName, pendingUpdate.FailedAttempts, retryDelay, ex.Message);
							}
						}
					}

					// A failed status report must never fault this service; the default BackgroundService
					// exception behavior stops the entire host.
					try
					{
						await ReportHealthAsync(pendingUpdates);
					}
					catch (Exception ex)
					{
						_logger.LogWarning(ex, "Unable to report index state: {Message}", ex.Message);
					}

					_state.Update(_mongoService.RegisteredCollectionCount, pendingUpdates.ConvertAll(x => new MongoIndexPendingUpdate(x.Registration.CollectionName, x.MissingIndexes, x.FailedAttempts, x.LastError?.Message, (x.NextAttemptUtc == default) ? null : x.NextAttemptUtc)));
				}
			}
			catch (OperationCanceledException) when (stoppingToken.IsCancellationRequested)
			{
				// Application is shutting down; any in-flight index build continues server-side.
			}
		}

		/// <summary>
		/// Completes a registration's unique-index gate if all its unique indexes already exist
		/// </summary>
		async Task TryReleaseUniqueIndexGateAsync(MongoIndexRegistration registration, CancellationToken cancellationToken)
		{
			if (await _mongoService.UniqueIndexesExistAsync(registration, cancellationToken))
			{
				// Releasing is not logged here: MongoService owns the gate and reports entering it, releasing
				// it, and timing out, all with elapsed time. A collection released by this pre-pass shows up
				// there as a sub-second release.
				registration.UniqueIndexesReady.TrySetResult();
			}
		}

		/// <summary>
		/// Attempts to bring a collection's indexes up to date, releasing the unique-index gate as soon as
		/// possible. Returns true once the registration is fully processed; false to poll again later.
		/// </summary>
		async Task<bool> TryUpdateIndexesAsync(PendingUpdate pendingUpdate, CancellationToken cancellationToken)
		{
			MongoIndexRegistration registration = pendingUpdate.Registration;

			if (!_mongoService.Settings.MongoIndexBuildEnabled)
			{
				// Emergency off-switch; must never leave operations gated, and must not touch the database.
				// A warning because indexes the code declares are not being built while it is set.
				registration.UniqueIndexesReady.TrySetResult();
				_logger.LogWarning("Index creation is disabled ({Setting}); skipping index update for collection {CollectionName}", nameof(ServerSettings.MongoIndexBuildEnabled), registration.CollectionName);
				if (await ShouldAuditRecurringWarningAsync($"index-build-disabled/{registration.CollectionName}"))
				{
					_auditLog.LogWarning("Index creation is disabled ({Setting}); skipping index update for collection {CollectionName}", nameof(ServerSettings.MongoIndexBuildEnabled), registration.CollectionName);
				}
				return true;
			}

			Dictionary<string, MongoIndex> nameToExistingIndex = await _mongoService.GetExistingIndexesAsync(registration.CollectionName, cancellationToken);

			// Figure out which indexes are missing
			List<MongoIndex> createIndexes = new List<MongoIndex>();
			HashSet<string> removeIndexNames = new HashSet<string>(nameToExistingIndex.Keys, StringComparer.Ordinal);
			foreach (MongoIndex newIndex in registration.Indexes)
			{
				MongoIndex? existingIndex;
				if (nameToExistingIndex.TryGetValue(newIndex.Name, out existingIndex) && existingIndex.Equals(newIndex))
				{
					removeIndexNames.Remove(newIndex.Name);
					continue;
				}
				createIndexes.Add(newIndex);
			}

			// Unique indexes first. Only they gate operations, so building a slow non-unique index ahead of
			// one leaves the gate expired and the collection un-gated for the whole of that build.
			// OrderByDescending is stable, so indexes keep their declared order within each group.
			createIndexes = createIndexes.OrderByDescending(x => x.Unique).ToList();

			pendingUpdate.MissingIndexes = createIndexes.ConvertAll(x => x.Name);

			// Release the unique-index gate as soon as the unique indexes exist, even if non-unique indexes
			// are still outstanding or this instance is not the one that builds them.
			if (!createIndexes.Any(x => x.Unique))
			{
				registration.UniqueIndexesReady.TrySetResult();
			}

			if (removeIndexNames.Count == 0 && createIndexes.Count == 0)
			{
				return true;
			}

			// Drop nothing automatically; flag indexes that are not declared. They may be leftovers from
			// an older declaration, or added by hand on purpose - only a human can tell. Logged once per
			// registration - this path repeats on every poll or retry pass.
			if (!pendingUpdate.LoggedRemoveWarnings)
			{
				foreach (string removeIndexName in removeIndexNames)
				{
					_logger.LogWarning("Collection {CollectionName} has undeclared index {IndexName}. If it was created by hand on purpose it should be declared in code; otherwise it is likely left over from an older declaration and can be removed.", registration.CollectionName, removeIndexName);
					if (await ShouldAuditRecurringWarningAsync($"undeclared-index/{registration.CollectionName}/{removeIndexName}"))
					{
						_auditLog.LogWarning("Collection {CollectionName} has undeclared index {IndexName}. If it was created by hand on purpose it should be declared in code; otherwise it is likely left over from an older declaration and can be removed.", registration.CollectionName, removeIndexName);
					}
				}
				pendingUpdate.LoggedRemoveWarnings = true;
			}

			if (createIndexes.Count == 0)
			{
				return true;
			}

			// Check we're allowed to upgrade the DB
			if (!await _mongoService.SchemaVersionTask)
			{
				// Silent before: a server older than the recorded schema version - or one in read-only mode -
				// polls forever and the indexes never appear, with nothing in the log saying why. Common when
				// running a dev build against a restored production snapshot. Warned once for the process,
				// not once per collection: the cause is the server, and every collection with missing indexes
				// takes this path at startup.
				if (!_loggedSchemaVersionBlock)
				{
					_loggedSchemaVersionBlock = true;

					// Audit entries are echoed to the server log, so the recurring-audit gate chooses which
					// of the two the warning lands in: the shared audit log at most once a day across the
					// fleet, the local server log every time. Both paths use the same template, so it is a
					// constant rather than the same sentence written twice.
					const string BlockedMessage = "Index creation is blocked on this instance: server version {Version} is not permitted to upgrade the database schema, because the database records a newer schema version or the server is in read-only mode. Declared indexes which do not exist yet will not be created here; missing indexes are reported per collection through the server status service.";
					if (await ShouldAuditRecurringWarningAsync("schema-version-blocked"))
					{
						_auditLog.LogWarning(BlockedMessage, _serverInfo.Version);
					}
					else
					{
						_logger.LogWarning(BlockedMessage, _serverInfo.Version);
					}
				}
				if (!pendingUpdate.LoggedSchemaSkip)
				{
					_logger.LogDebug("Not creating {NumIndexes} missing index(es) in collection {CollectionName} [{IndexNames}]: this server is not permitted to upgrade the database schema.",
						createIndexes.Count, registration.CollectionName, String.Join(", ", createIndexes.Select(x => x.Name)));
					pendingUpdate.LoggedSchemaSkip = true;
				}
				return false;
			}

			// Only worker-mode, writable instances create indexes; everyone else polls until they appear
			if (_serverInfo.ReadOnlyMode || !_serverInfo.IsRunModeActive(RunMode.Worker))
			{
				if (!pendingUpdate.LoggedSkip)
				{
					foreach (MongoIndex createIndex in createIndexes)
					{
						// Server log only, and information rather than a warning: on a split deployment every
						// non-worker instance takes this path while the worker fleet builds, so it is expected
						// topology, not a fault. Indexes that stay missing surface through the health report.
						_logger.LogInformation("Would create index {CollectionName}.{IndexName} - skipping on this instance ({Reason}).", registration.CollectionName, createIndex.Name, _serverInfo.ReadOnlyMode ? "read-only mode" : "worker run mode inactive");
					}
					pendingUpdate.LoggedSkip = true;
				}
				return false;
			}

			// Acquire the cluster-wide lock for updating the DB
			Stopwatch lockTimer = Stopwatch.StartNew();
			await using RedisLock schemaLock = new(_redisService.GetDatabase(), s_schemaLockKey);
			bool loggedLockWait = false;
			while (!await schemaLock.AcquireAsync(TimeSpan.FromMinutes(5.0)))
			{
				if (!loggedLockWait)
				{
					// Once, not once per attempt: another collection's build holds this for as long as it runs,
					// and the line below reports how long the wait actually was.
					_logger.LogDebug("Waiting for the cluster-wide schema lock before updating indexes for collection {CollectionName}; retrying every 1s", registration.CollectionName);
					loggedLockWait = true;
				}
				await Task.Delay(TimeSpan.FromSeconds(1.0), cancellationToken);
			}
			if (lockTimer.Elapsed > TimeSpan.FromSeconds(1.0))
			{
				// Only one collection cluster-wide is indexed at a time, and the lock is renewed for as long
				// as a build runs. A long wait here means another collection's build was in front of this
				// one, not that this collection is slow to index.
				_logger.LogInformation("Waited {ElapsedTime} for the cluster-wide schema lock before updating indexes for collection {CollectionName}", lockTimer.Elapsed, registration.CollectionName);
			}

			IMongoCollection<BsonDocument> collection = _mongoService.Database.GetCollection<BsonDocument>(registration.CollectionName);

			// Scale of the collection being indexed. Build cost is driven by it, so without it there is no
			// way to tell from the log whether a build running for an hour is expected or stuck.
			(long numDocuments, double dataSize) = await TryGetCollectionScaleAsync(registration.CollectionName, cancellationToken);
			string indexNames = String.Join(", ", createIndexes.Select(x => x.Name));

			// Audit entries are echoed to the server log by the audit channel, so the build lifecycle below
			// is written to the audit log only - logging it twice would duplicate every line, and the
			// progress entries are the most frequent thing this service writes.
			Stopwatch batchTimer = Stopwatch.StartNew();
			_auditLog.LogInformation("Creating {NumIndexes} index(es) in collection {CollectionName} ({NumDocuments} documents, {DataSize}) [{IndexNames}]", createIndexes.Count, registration.CollectionName, numDocuments, FormatSize(dataSize), indexNames);

			// Counts down to the gate release below, which with unique indexes built first happens as early
			// as it can rather than at the end of the batch.
			int numUniqueIndexesOutstanding = createIndexes.Count(x => x.Unique);

			for (int idx = 0; idx < createIndexes.Count; idx++)
			{
				MongoIndex createIndex = createIndexes[idx];
				cancellationToken.ThrowIfCancellationRequested();

				CreateIndexOptions options = new CreateIndexOptions();
				options.Name = createIndex.Name;
				options.Unique = createIndex.Unique;
				options.Sparse = createIndex.Sparse;
				options.Background = true;

				CreateIndexModel<BsonDocument> model = new CreateIndexModel<BsonDocument>(createIndex.KeysDocument, options);

				// Indexes in a batch are built one at a time, so the position says how much is still to come
				string description = $"{idx + 1} of {createIndexes.Count}, {DescribeIndex(createIndex)}";

				Stopwatch timer = Stopwatch.StartNew();
				try
				{
					string result = await CreateIndexWithProgressAsync(collection, registration.CollectionName, createIndex, model, description, timer, cancellationToken);
					await ReportIndexCreatedAsync(registration.CollectionName, result, description, timer.Elapsed, cancellationToken);
				}
				catch (Exception ex) when (ex.IsDuplicateKeyError() && _mongoService.Settings.MongoIndexAutoResolveDuplicates)
				{
					// The build hit documents that conflict on the unique key. Quarantine all but the newest
					// duplicate of each key and retry the build once; a race with a concurrent writer falls
					// back to the normal retry path, which quarantines again on the next attempt.
					long quarantinedCount = await QuarantineDuplicatesAsync(registration.CollectionName, createIndex, cancellationToken);
					if (quarantinedCount == 0)
					{
						_logger.LogError(ex, "Unique index {IndexName} in {CollectionName} conflicts with existing documents, but no duplicate key groups were found (conflict between elements of a multikey index?). Manual cleanup is required: {Message}", createIndex.Name, registration.CollectionName, ex.Message);
						_auditLog.LogError("Unique index {IndexName} in {CollectionName} conflicts with existing documents, but no duplicate key groups were found (conflict between elements of a multikey index?). Manual cleanup is required: {Message}", createIndex.Name, registration.CollectionName, ex.Message);
						throw;
					}

					_logger.LogWarning("Quarantined {Count} duplicate document(s) from {CollectionName} to {QuarantineCollection}, keeping the newest per key, after unique index {IndexName} failed to build; retrying the build.", quarantinedCount, registration.CollectionName, registration.CollectionName + ".DuplicateQuarantine", createIndex.Name);
					_auditLog.LogWarning("Quarantined {Count} duplicate document(s) from {CollectionName} to {QuarantineCollection}, keeping the newest per key, after unique index {IndexName} failed to build; retrying the build.", quarantinedCount, registration.CollectionName, registration.CollectionName + ".DuplicateQuarantine", createIndex.Name);

					timer.Restart();
					string result = await CreateIndexWithProgressAsync(collection, registration.CollectionName, createIndex, model, description, timer, cancellationToken);
					await ReportIndexCreatedAsync(registration.CollectionName, result, description, timer.Elapsed, cancellationToken);
				}
				catch (Exception ex) when (ex is not OperationCanceledException)
				{
					// How long the build ran before failing is the useful part: an immediate rejection is a
					// bad declaration, a failure hours in is a resource or timeout problem. The caller logs
					// the exception itself along with the attempt count and retry delay.
					_auditLog.LogWarning("Index {IndexName} in {CollectionName} ({Description}) failed after {ElapsedTime}: {Message}", createIndex.Name, registration.CollectionName, description, timer.Elapsed, ex.Message);
					throw;
				}

				// Only reached once the index exists - every catch above either rethrows or has already
				// retried the build. Releasing here rather than after the batch means non-unique indexes
				// still to come do not extend the window in which the collection runs un-gated.
				if (createIndex.Unique && --numUniqueIndexesOutstanding == 0)
				{
					TimeSpan readyAfter = DateTime.UtcNow - registration.RegisteredUtc;
					registration.UniqueIndexesReady.TrySetResult();

					// The gate held operations for at most MongoUniqueIndexWaitTime, so anything past that is
					// the window in which conflicting documents could have been written. Measured from
					// declaration, because that is when the wait started, and reported here rather than after
					// the batch so a non-unique index failing later cannot discard it.
					TimeSpan uniqueIndexWaitTime = _mongoService.Settings.MongoUniqueIndexWaitTime;
					if (readyAfter > uniqueIndexWaitTime)
					{
						_auditLog.LogWarning("Unique index(es) on collection {CollectionName} were not in place until {ElapsedTime} after the collection was declared, longer than the {WaitTime} bounded wait ({Setting}); operations on the collection ran un-gated for {UngatedTime}.", registration.CollectionName, readyAfter, uniqueIndexWaitTime, nameof(ServerSettings.MongoUniqueIndexWaitTime), readyAfter - uniqueIndexWaitTime);
					}
				}
			}

			// Backstop for a collection already released above, by the gate's own check or the pre-pass, or
			// which declared no unique indexes; TrySetResult makes the repeat harmless.
			registration.UniqueIndexesReady.TrySetResult();
			_auditLog.LogInformation("Finished creating {NumIndexes} index(es) in collection {CollectionName} in {ElapsedTime} [{IndexNames}]", createIndexes.Count, registration.CollectionName, batchTimer.Elapsed, indexNames);
			return true;
		}

		/// <summary>
		/// Creates a single index, reporting progress to the database audit log every
		/// <see cref="ServerSettings.MongoIndexBuildProgressInterval"/> until it completes or fails. The
		/// audit channel echoes each entry to the server log, so these are not logged separately.
		/// </summary>
		async Task<string> CreateIndexWithProgressAsync(IMongoCollection<BsonDocument> collection, string collectionName, MongoIndex index, CreateIndexModel<BsonDocument> model, string description, Stopwatch timer, CancellationToken cancellationToken)
		{
			_auditLog.LogInformation("Creating index {IndexName} in {CollectionName} ({Description})", index.Name, collectionName, description);

			using CancellationTokenSource progressCancellationSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			Task progressTask = MonitorIndexBuildProgressAsync(collectionName, index, description, timer, progressCancellationSource.Token);
			try
			{
				return await collection.Indexes.CreateOneAsync(model, cancellationToken: cancellationToken);
			}
			finally
			{
				await progressCancellationSource.CancelAsync();
				await progressTask;
			}
		}

		/// <summary>
		/// Reports an in-flight index build at a regular interval until cancelled. Never throws: this
		/// reports on a build, it must not be able to break one.
		/// </summary>
		async Task MonitorIndexBuildProgressAsync(string collectionName, MongoIndex index, string description, Stopwatch timer, CancellationToken cancellationToken)
		{
			TimeSpan interval = _mongoService.Settings.MongoIndexBuildProgressInterval;
			if (interval <= TimeSpan.Zero)
			{
				return;
			}

			try
			{
				for (; ; )
				{
					await Task.Delay(interval, cancellationToken);

					// Client-side elapsed time is always available; the server's own view of the build is
					// best-effort and says whether it is actually making progress. A failed probe is
					// reported in place of that view rather than thrown: it must not end progress
					// reporting, or one transient error would silence the rest of a multi-hour build.
					string serverState;
					try
					{
						serverState = await DescribeServerIndexBuildAsync(collectionName, index.Name, cancellationToken);
					}
					catch (OperationCanceledException)
					{
						throw;
					}
					catch (Exception ex)
					{
						serverState = $"unable to query the server for build state ({ex.Message})";
					}

					_auditLog.LogInformation("Still creating index {IndexName} in {CollectionName} ({Description}): {ElapsedTime} elapsed; {ServerState}", index.Name, collectionName, description, timer.Elapsed, serverState);
				}
			}
			catch (OperationCanceledException)
			{
				// The build completed or failed, or the server is shutting down
			}
			catch (Exception ex)
			{
				_logger.LogDebug(ex, "Unable to report progress for index build {CollectionName}.{IndexName}: {Message}", collectionName, index.Name, ex.Message);
			}
		}

		/// <summary>
		/// Describes the database server's view of an in-flight index build, via the $currentOp pattern
		/// Amazon DocumentDB documents for finding long-running operations. Percent-complete is only
		/// reported by servers which expose it; the absence of an operation is not an error.
		/// </summary>
		async Task<string> DescribeServerIndexBuildAsync(string collectionName, string indexName, CancellationToken cancellationToken)
		{
			try
			{
				IMongoDatabase adminDatabase = _mongoService.GetClient().GetDatabase("admin");
				PipelineDefinition<NoPipelineInput, BsonDocument> pipeline = new BsonDocument[]
				{
					new BsonDocument("$currentOp", new BsonDocument { { "allUsers", true }, { "idleConnections", false } }),
					new BsonDocument("$match", new BsonDocument
					{
						{ "command.createIndexes", collectionName },
						{ "command.$db", _mongoService.Database.DatabaseNamespace.DatabaseName }
					})
				};

				using (IAsyncCursor<BsonDocument> cursor = await adminDatabase.AggregateAsync(pipeline, cancellationToken: cancellationToken))
				{
					while (await cursor.MoveNextAsync(cancellationToken))
					{
						foreach (BsonDocument op in cursor.Current.Where(x => MatchesIndexBuild(x, indexName)))
						{
							List<string> parts = new List<string>();
							parts.Add($"server reports the build running for {(long)GetStat(op, "secs_running")}s");

							if (op.TryGetValue("progress", out BsonValue? progress) && progress is BsonDocument progressDoc
								&& progressDoc.TryGetValue("done", out BsonValue? done) && progressDoc.TryGetValue("total", out BsonValue? total) && total.ToDouble() > 0.0)
							{
								parts.Add($"{(done.ToDouble() * 100.0 / total.ToDouble()).ToString("n1")}% complete ({(long)done.ToDouble()} of {(long)total.ToDouble()})");
							}
							if (op.TryGetValue("msg", out BsonValue? message) && message.ToString() is string messageText && messageText.Length > 0)
							{
								parts.Add(messageText);
							}
							if (op.TryGetValue("WaitState", out BsonValue? waitState) && waitState.ToString() is string waitStateName && waitStateName.Length > 0)
							{
								parts.Add($"waiting on {waitStateName}");
							}
							return String.Join(", ", parts);
						}
					}
				}

				// Expected on servers which do not surface a running createIndexes through $currentOp, and in
				// the window where the build has finished server-side but the driver is still waiting on the
				// reply. Distinguishable from a permissions failure below.
				return "no matching createIndexes operation visible in $currentOp";
			}
			catch (MongoException ex)
			{
				// Reading other users' operations requires the inprog privilege, which restricted deployment
				// credentials may lack. On Amazon DocumentDB a bare $currentOp without it quietly degrades to
				// the caller's own operations, but any stage after it - the $match above - fails outright
				// with an authorization error, so this is the path a read-only account takes.
				return $"unable to query $currentOp ({ex.Message})";
			}
		}

		/// <summary>
		/// Checks whether a $currentOp entry is an index build. Not interchangeable with
		/// <see cref="MatchesIndexBuild"/>, which assumes the op is one already and returns true for any
		/// entry whose index list the server does not echo.
		/// </summary>
		internal static bool IsIndexBuildOp(BsonDocument op)
		{
			return op.TryGetValue("command", out BsonValue? command) && command is BsonDocument commandDoc
				&& commandDoc.Contains("createIndexes");
		}

		/// <summary>
		/// Checks whether a $currentOp entry for a createIndexes command covers the given index. Servers which
		/// do not echo the index list match on collection and database alone.
		/// </summary>
		static bool MatchesIndexBuild(BsonDocument op, string indexName)
		{
			if (op.TryGetValue("command", out BsonValue? command) && command is BsonDocument commandDoc
				&& commandDoc.TryGetValue("indexes", out BsonValue? indexes) && indexes is BsonArray indexArray && indexArray.Count > 0)
			{
				return indexArray.OfType<BsonDocument>().Any(x => x.TryGetValue("name", out BsonValue? name) && String.Equals(name.ToString(), indexName, StringComparison.Ordinal));
			}
			return true;
		}

		/// <summary>
		/// Reports a completed index build, with the storage it occupies where the server reports it
		/// </summary>
		async Task ReportIndexCreatedAsync(string collectionName, string indexName, string description, TimeSpan elapsed, CancellationToken cancellationToken)
		{
			double indexSize = await TryGetIndexSizeAsync(collectionName, indexName, cancellationToken);
			string indexSizeText = (indexSize > 0.0) ? FormatSize(indexSize) : "size unavailable";

			_auditLog.LogInformation("Created index {IndexName} in {CollectionName} ({Description}) in {ElapsedTime}, using {IndexSize}", indexName, collectionName, description, elapsed, indexSizeText);
		}

		/// <summary>
		/// Document count and data size for a collection; zeroes if collStats is unavailable
		/// </summary>
		async Task<(long NumDocuments, double DataSize)> TryGetCollectionScaleAsync(string collectionName, CancellationToken cancellationToken)
		{
			try
			{
				BsonDocument stats = await _mongoService.Database.RunCommandAsync<BsonDocument>(new BsonDocument("collStats", collectionName), null, cancellationToken);
				return ((long)GetStat(stats, "count"), GetStat(stats, "size"));
			}
			catch (Exception ex)
			{
				// Best-effort context for the caller's audit entry; never worth failing a build over. Zeroes
				// are also the honest answer for a collection which createIndexes is about to create.
				_logger.LogDebug(ex, "Unable to read collStats for {CollectionName}: {Message}", collectionName, ex.Message);
				return (0, 0.0);
			}
		}

		/// <summary>
		/// Storage occupied by a single index; zero if collStats does not report it
		/// </summary>
		async Task<double> TryGetIndexSizeAsync(string collectionName, string indexName, CancellationToken cancellationToken)
		{
			try
			{
				BsonDocument stats = await _mongoService.Database.RunCommandAsync<BsonDocument>(new BsonDocument("collStats", collectionName), null, cancellationToken);
				if (stats.TryGetValue("indexSizes", out BsonValue? indexSizes) && indexSizes is BsonDocument indexSizesDoc
					&& indexSizesDoc.TryGetValue(indexName, out BsonValue? indexSize))
				{
					return indexSize.ToDouble();
				}
			}
			catch (Exception ex)
			{
				_logger.LogDebug(ex, "Unable to read the size of index {CollectionName}.{IndexName}: {Message}", collectionName, indexName, ex.Message);
			}
			return 0.0;
		}

		/// <summary>
		/// Renders an index declaration for the log: its keys and any flags which affect how it is built
		/// </summary>
		static string DescribeIndex(MongoIndex index)
		{
			string keys = String.Join(", ", index.KeysDocument.Elements.Select(x => $"{x.Name}: {x.Value}"));
			return $"keys {{{keys}}}{(index.Unique ? ", unique" : "")}{(index.Sparse ? ", sparse" : "")}";
		}

		/// <summary>
		/// Reports the aggregate index state to the server status service, on state changes only
		/// </summary>
		async Task ReportHealthAsync(List<PendingUpdate> pendingUpdates)
		{
			HealthStatus status;
			string? message;

			PendingUpdate[] failedUpdates = pendingUpdates.Where(x => x.LastError != null).ToArray();
			if (failedUpdates.Length > 0)
			{
				status = HealthStatus.Unhealthy;
				message = String.Join("; ", failedUpdates.Select(x => $"{x.Registration.CollectionName}: {DescribeError(x.LastError!)}"));
			}
			else if (pendingUpdates.Count > 0)
			{
				status = HealthStatus.Degraded;
				message = $"Index updates outstanding for: {String.Join(", ", pendingUpdates.Select(x => x.Registration.CollectionName))}";
			}
			else
			{
				status = HealthStatus.Healthy;
				message = null;
			}

			bool statusChanged = status != _lastReportedStatus;
			if (statusChanged || !String.Equals(message, _lastReportedMessage, StringComparison.Ordinal))
			{
				// Logged as well as reported: the status service only exposes the current value on
				// /api/v1/server/status, so a build which stalls or fails leaves nothing to alert on. On a
				// change of status only - the degraded message names every outstanding collection, so it
				// changes as each one completes and would otherwise log a line per collection.
				if (statusChanged)
				{
					if (status == HealthStatus.Healthy)
					{
						_logger.LogInformation("Index state is now {Status}: all declared indexes are in place", status);
					}
					else
					{
						_logger.LogWarning("Index state is now {Status}: {Reason}", status, message);
					}
				}

				await _health.UpdateAsync(status, message);
				_lastReportedStatus = status;
				_lastReportedMessage = message;
			}
		}

		/// <summary>
		/// Moves all but the newest document of each duplicate key group to a sibling .DuplicateQuarantine
		/// collection, so a failed unique index build can be retried. Documents are copied before they are
		/// deleted and are never destroyed. Returns the number of documents quarantined. Groups are computed
		/// per whole-document key value, so a conflict between elements of a multikey (array) index may not
		/// be found; those return zero and require manual cleanup.
		/// </summary>
		async Task<long> QuarantineDuplicatesAsync(string collectionName, MongoIndex index, CancellationToken cancellationToken)
		{
			IMongoCollection<BsonDocument> collection = _mongoService.Database.GetCollection<BsonDocument>(collectionName);
			IMongoCollection<BsonDocument> quarantineCollection = _mongoService.Database.GetCollection<BsonDocument>(collectionName + ".DuplicateQuarantine");

			string[] keyFields = index.KeysDocument.Names.ToArray();

			// Group documents by the index key fields and find groups with more than one document. Field
			// paths may contain dots, which are not valid element names, so group keys use sanitized names.
			List<BsonDocument> pipeline = new List<BsonDocument>();
			if (index.Sparse)
			{
				// A sparse index only indexes documents containing at least one of the key fields
				pipeline.Add(new BsonDocument("$match", new BsonDocument("$or", new BsonArray(keyFields.Select(x => new BsonDocument(x, new BsonDocument("$exists", true)))))));
			}
			pipeline.Add(new BsonDocument("$group", new BsonDocument
			{
				{ "_id", new BsonDocument(keyFields.Select(x => new BsonElement(x.Replace('.', '_'), $"${x}"))) },
				{ "count", new BsonDocument("$sum", 1) },
				{ "ids", new BsonDocument("$push", "$_id") }
			}));
			pipeline.Add(new BsonDocument("$match", new BsonDocument("count", new BsonDocument("$gt", 1))));

			long quarantinedCount = 0;
			using (IAsyncCursor<BsonDocument> cursor = await collection.AggregateAsync<BsonDocument>(pipeline, new AggregateOptions { AllowDiskUse = true }, cancellationToken))
			{
				while (await cursor.MoveNextAsync(cancellationToken))
				{
					foreach (BsonDocument duplicateGroup in cursor.Current)
					{
						List<BsonValue> ids = duplicateGroup["ids"].AsBsonArray.ToList();

						// Keep the newest document; ObjectIds embed their creation time, and other id types
						// get a deterministic choice via canonical BSON ordering.
						BsonValue survivorId = ids.Max()!;
						List<BsonValue> quarantineIds = ids.Where(x => !x.Equals(survivorId)).ToList();

						FilterDefinition<BsonDocument> quarantineFilter = Builders<BsonDocument>.Filter.In("_id", quarantineIds);
						List<BsonDocument> quarantineDocs = await collection.Find(quarantineFilter).ToListAsync(cancellationToken);
						foreach (BsonDocument quarantineDoc in quarantineDocs)
						{
							await quarantineCollection.InsertOneIgnoreDuplicatesAsync(quarantineDoc, cancellationToken);
						}

						DeleteResult deleteResult = await collection.DeleteManyAsync(quarantineFilter, cancellationToken);
						quarantinedCount += deleteResult.DeletedCount;
					}
				}
			}
			return quarantinedCount;
		}

		static string DescribeError(Exception ex)
		{
			if (ex.IsDuplicateKeyError())
			{
				return $"unique index build failed on duplicate documents which must be removed manually ({ex.Message})";
			}
			return ex.Message;
		}
	}
}
