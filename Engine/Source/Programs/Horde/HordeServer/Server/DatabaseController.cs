// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using HordeServer.Auditing;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.Options;
using MongoDB.Bson;
using MongoDB.Driver;

namespace HordeServer.Server;

/// <summary>
/// State of a collection whose declared indexes have not been fully applied yet
/// </summary>
public class GetDatabasePendingUpdateResponse
{
	/// <summary>
	/// Name of the collection
	/// </summary>
	public string CollectionName { get; set; } = String.Empty;

	/// <summary>
	/// Names of declared indexes which do not exist yet
	/// </summary>
	public List<string> MissingIndexes { get; set; } = new List<string>();

	/// <summary>
	/// Number of consecutive failed update attempts
	/// </summary>
	public int FailedAttempts { get; set; }

	/// <summary>
	/// Message from the most recent failure, if any
	/// </summary>
	public string? LastError { get; set; }

	/// <summary>
	/// Time of the next update attempt
	/// </summary>
	public DateTime? NextAttemptTime { get; set; }
}

/// <summary>
/// An index build currently running on the database server
/// </summary>
public class GetDatabaseActiveBuildResponse
{
	/// <summary>
	/// Name of the collection being indexed
	/// </summary>
	public string CollectionName { get; set; } = String.Empty;

	/// <summary>
	/// Names of the indexes being built
	/// </summary>
	public List<string> IndexNames { get; set; } = new List<string>();

	/// <summary>
	/// Build progress in the range 0-100, when reported by the database
	/// </summary>
	public double? ProgressPercent { get; set; }

	/// <summary>
	/// Description of the current build phase
	/// </summary>
	public string? Description { get; set; }
}

/// <summary>
/// Database statistics, from dbStats
/// </summary>
public class GetDatabaseStatsResponse
{
	/// <summary>
	/// Number of collections in the database
	/// </summary>
	public long NumCollections { get; set; }

	/// <summary>
	/// Number of documents in the database
	/// </summary>
	public long NumDocuments { get; set; }

	/// <summary>
	/// Total size of uncompressed document data, in bytes
	/// </summary>
	public double DataSize { get; set; }

	/// <summary>
	/// Total storage allocated to collections, in bytes
	/// </summary>
	public double StorageSize { get; set; }

	/// <summary>
	/// Number of indexes in the database
	/// </summary>
	public long NumIndexes { get; set; }

	/// <summary>
	/// Total size of all indexes, in bytes
	/// </summary>
	public double IndexSize { get; set; }
}

/// <summary>
/// Cumulative operation counters since the database server started, from serverStatus
/// </summary>
public class GetDatabaseOpCountersResponse
{
	/// <summary>
	/// Number of insert operations
	/// </summary>
	public long Insert { get; set; }

	/// <summary>
	/// Number of query operations
	/// </summary>
	public long Query { get; set; }

	/// <summary>
	/// Number of update operations
	/// </summary>
	public long Update { get; set; }

	/// <summary>
	/// Number of delete operations
	/// </summary>
	public long Delete { get; set; }

	/// <summary>
	/// Number of getMore operations
	/// </summary>
	public long GetMore { get; set; }

	/// <summary>
	/// Number of commands
	/// </summary>
	public long Command { get; set; }
}

/// <summary>
/// Database performance counters, from serverStatus (also supported by Amazon DocumentDB). Operation
/// counters are cumulative; rates can be computed by diffing successive samples.
/// </summary>
public class GetDatabasePerfResponse
{
	/// <summary>
	/// Number of open connections
	/// </summary>
	public int ConnectionsCurrent { get; set; }

	/// <summary>
	/// Number of additional connections the database can accept
	/// </summary>
	public int ConnectionsAvailable { get; set; }

	/// <summary>
	/// Database server uptime in seconds
	/// </summary>
	public double UptimeSeconds { get; set; }

	/// <summary>
	/// Cumulative operation counters
	/// </summary>
	public GetDatabaseOpCountersResponse OpCounters { get; set; } = new GetDatabaseOpCountersResponse();
}

/// <summary>
/// State of background index creation and any in-progress index builds
/// </summary>
public class GetDatabaseStateResponse
{
	/// <summary>
	/// Number of collections with declared indexes
	/// </summary>
	public int NumCollections { get; set; }

	/// <summary>
	/// Whether background index creation is enabled (see ServerSettings.MongoIndexBuildEnabled)
	/// </summary>
	public bool IndexBuildEnabled { get; set; }

	/// <summary>
	/// Whether duplicate documents blocking a unique index build are automatically quarantined
	/// </summary>
	public bool AutoResolveDuplicates { get; set; }

	/// <summary>
	/// Collections whose declared indexes have not been fully applied yet
	/// </summary>
	public List<GetDatabasePendingUpdateResponse> PendingUpdates { get; set; } = new List<GetDatabasePendingUpdateResponse>();

	/// <summary>
	/// Index builds currently running on the database server
	/// </summary>
	public List<GetDatabaseActiveBuildResponse> ActiveBuilds { get; set; } = new List<GetDatabaseActiveBuildResponse>();

	/// <summary>
	/// Whether active build information could be queried; false when the server lacks permission to run
	/// $currentOp against the database
	/// </summary>
	public bool ActiveBuildsAvailable { get; set; }

	/// <summary>
	/// Database statistics, when available
	/// </summary>
	public GetDatabaseStatsResponse? Stats { get; set; }

	/// <summary>
	/// Database performance counters, when available
	/// </summary>
	public GetDatabasePerfResponse? Perf { get; set; }

	/// <summary>
	/// Slowest completed operations within the tracking window, slowest first
	/// </summary>
	public List<GetDatabaseSlowOperationResponse> SlowOperations { get; set; } = new List<GetDatabaseSlowOperationResponse>();
}

/// <summary>
/// A completed database operation retained because it was among the slowest in the tracking window
/// </summary>
public class GetDatabaseSlowOperationResponse
{
	/// <summary>
	/// Time the operation completed
	/// </summary>
	public DateTime Time { get; set; }

	/// <summary>
	/// Operation duration in milliseconds
	/// </summary>
	public double DurationMs { get; set; }

	/// <summary>
	/// Command name (find, update, aggregate, ...)
	/// </summary>
	public string Command { get; set; } = String.Empty;

	/// <summary>
	/// Target collection, when the command names one
	/// </summary>
	public string Collection { get; set; } = String.Empty;

	/// <summary>
	/// Caller attribution (user or service account, route, and trace id), when the operation was stamped
	/// </summary>
	public string? Attribution { get; set; }

	/// <summary>
	/// User or service account which issued the operation; "(server)" for background work
	/// </summary>
	public string User { get; set; } = String.Empty;

	/// <summary>
	/// HTTP method of the originating route, when issued from a request
	/// </summary>
	public string Method { get; set; } = String.Empty;

	/// <summary>
	/// Route template of the originating request
	/// </summary>
	public string Route { get; set; } = String.Empty;

	/// <summary>
	/// Trace id linking to the originating request's distributed trace
	/// </summary>
	public string TraceId { get; set; } = String.Empty;
}

/// <summary>
/// Exposes database maintenance state: background index creation, in-progress index builds, and the
/// database audit log
/// </summary>
[ApiController]
[Authorize]
[Tags("Server")]
public class DatabaseController : Controller
{
	private readonly IMongoService _mongoService;
	private readonly MongoMaintenanceState _indexState;
	private readonly IAuditLog<string> _auditLog;
	private readonly IOptions<ServerSettings> _settings;

	/// <summary>
	/// Constructor
	/// </summary>
	public DatabaseController(IMongoService mongoService, MongoMaintenanceState indexState, IAuditLog<string> auditLog, IOptions<ServerSettings> settings)
	{
		_mongoService = mongoService;
		_indexState = indexState;
		_auditLog = auditLog;
		_settings = settings;
	}

	/// <summary>
	/// Gets the state of background index creation and any in-progress index builds
	/// </summary>
	[HttpGet]
	[Route("/api/v1/server/database")]
	[ProducesResponseType(typeof(GetDatabaseStateResponse), 200)]
	public async Task<ActionResult<GetDatabaseStateResponse>> GetDatabaseStateAsync(CancellationToken cancellationToken)
	{
		GetDatabaseStateResponse response = new GetDatabaseStateResponse();
		response.NumCollections = _indexState.NumCollections;
		response.IndexBuildEnabled = _settings.Value.MongoIndexBuildEnabled;
		response.AutoResolveDuplicates = _settings.Value.MongoIndexAutoResolveDuplicates;
		response.PendingUpdates = _indexState.PendingUpdates.Select(x => new GetDatabasePendingUpdateResponse
		{
			CollectionName = x.CollectionName,
			MissingIndexes = x.MissingIndexes.ToList(),
			FailedAttempts = x.FailedAttempts,
			LastError = x.LastError,
			NextAttemptTime = x.NextAttemptUtc
		}).ToList();

		(response.ActiveBuilds, response.ActiveBuildsAvailable) = await GetActiveIndexBuildsAsync(cancellationToken);
		response.Stats = await GetDatabaseStatsAsync(cancellationToken);
		response.Perf = await GetDatabasePerfAsync(cancellationToken);
		response.SlowOperations = MongoOperationTracker.Instance.GetSlowOperations().Take(10).Select(x => new GetDatabaseSlowOperationResponse
		{
			Time = x.TimeUtc,
			DurationMs = Math.Round(x.Duration.TotalMilliseconds, 1),
			Command = x.Command,
			Collection = x.Collection,
			Attribution = x.Attribution,
			User = x.User,
			Method = x.Method,
			Route = x.Route,
			TraceId = x.TraceId
		}).ToList();
		return response;
	}

	/// <summary>
	/// Queries performance counters via serverStatus (also supported by Amazon DocumentDB); null on failure
	/// </summary>
	async Task<GetDatabasePerfResponse?> GetDatabasePerfAsync(CancellationToken cancellationToken)
	{
		try
		{
			BsonDocument status = await _mongoService.Database.RunCommandAsync<BsonDocument>(new BsonDocument("serverStatus", 1), null, cancellationToken);

			GetDatabasePerfResponse perf = new GetDatabasePerfResponse();
			if (status.TryGetValue("uptime", out BsonValue? uptime))
			{
				perf.UptimeSeconds = uptime.ToDouble();
			}
			if (status.TryGetValue("connections", out BsonValue? connections) && connections is BsonDocument connectionsDoc)
			{
				perf.ConnectionsCurrent = (int)GetStatValue(connectionsDoc, "current");
				perf.ConnectionsAvailable = (int)GetStatValue(connectionsDoc, "available");
			}
			if (status.TryGetValue("opcounters", out BsonValue? opCounters) && opCounters is BsonDocument opCountersDoc)
			{
				perf.OpCounters.Insert = (long)GetStatValue(opCountersDoc, "insert");
				perf.OpCounters.Query = (long)GetStatValue(opCountersDoc, "query");
				perf.OpCounters.Update = (long)GetStatValue(opCountersDoc, "update");
				perf.OpCounters.Delete = (long)GetStatValue(opCountersDoc, "delete");
				perf.OpCounters.GetMore = (long)GetStatValue(opCountersDoc, "getmore");
				perf.OpCounters.Command = (long)GetStatValue(opCountersDoc, "command");
			}
			return perf;
		}
		catch (MongoException)
		{
			return null;
		}
	}

	static double GetStatValue(BsonDocument document, string name)
		=> document.TryGetValue(name, out BsonValue? value) ? value.ToDouble() : 0.0;

	/// <summary>
	/// Queries database statistics via dbStats (also supported by Amazon DocumentDB); null on failure
	/// </summary>
	async Task<GetDatabaseStatsResponse?> GetDatabaseStatsAsync(CancellationToken cancellationToken)
	{
		try
		{
			BsonDocument stats = await _mongoService.Database.RunCommandAsync<BsonDocument>(new BsonDocument("dbStats", 1), null, cancellationToken);
			double GetStat(string name) => stats.TryGetValue(name, out BsonValue? value) ? value.ToDouble() : 0.0;

			return new GetDatabaseStatsResponse
			{
				NumCollections = (long)GetStat("collections"),
				NumDocuments = (long)GetStat("objects"),
				DataSize = GetStat("dataSize"),
				StorageSize = GetStat("storageSize"),
				NumIndexes = (long)GetStat("indexes"),
				IndexSize = GetStat("indexSize")
			};
		}
		catch (MongoException)
		{
			return null;
		}
	}

	/// <summary>
	/// Gets the audit log for database maintenance events (index creation, quarantined duplicates, failures)
	/// </summary>
	/// <param name="minTime">Minimum time for records to return</param>
	/// <param name="maxTime">Maximum time for records to return</param>
	/// <param name="index">Offset of the first result</param>
	/// <param name="count">Number of records to return</param>
	[HttpGet]
	[Route("/api/v1/server/database/history")]
	public async Task<ActionResult> GetDatabaseHistoryAsync([FromQuery] DateTime? minTime = null, [FromQuery] DateTime? maxTime = null, [FromQuery] int index = 0, [FromQuery] int count = 50)
	{
		IAuditLogChannel channel = _auditLog[MongoMaintenanceService.AuditLogSubject];

		Response.ContentType = "application/json";
		Response.StatusCode = 200;
		await Response.StartAsync();
		await channel.FindAsync(Response.BodyWriter, minTime, maxTime, index, count);
		await Response.CompleteAsync();

		return Empty;
	}

	/// <summary>
	/// Queries the database server for in-progress index builds via $currentOp. Requires the inprog
	/// privilege; returns an empty list with available=false when the query is not permitted.
	/// </summary>
	async Task<(List<GetDatabaseActiveBuildResponse> Builds, bool Available)> GetActiveIndexBuildsAsync(CancellationToken cancellationToken)
	{
		List<GetDatabaseActiveBuildResponse> builds = new List<GetDatabaseActiveBuildResponse>();
		try
		{
			IMongoDatabase adminDatabase = _mongoService.GetClient().GetDatabase("admin");
			PipelineDefinition<NoPipelineInput, BsonDocument> pipeline = new BsonDocument[]
			{
				new BsonDocument("$currentOp", new BsonDocument("allUsers", true)),
				new BsonDocument("$match", new BsonDocument
				{
					{ "command.createIndexes", new BsonDocument("$exists", true) },
					{ "command.$db", _mongoService.Database.DatabaseNamespace.DatabaseName }
				})
			};

			using (IAsyncCursor<BsonDocument> cursor = await adminDatabase.AggregateAsync(pipeline, cancellationToken: cancellationToken))
			{
				while (await cursor.MoveNextAsync(cancellationToken))
				{
					foreach (BsonDocument op in cursor.Current)
					{
						GetDatabaseActiveBuildResponse build = new GetDatabaseActiveBuildResponse();

						if (op.TryGetValue("command", out BsonValue? command) && command is BsonDocument commandDoc)
						{
							if (commandDoc.TryGetValue("createIndexes", out BsonValue? target))
							{
								build.CollectionName = target.ToString() ?? String.Empty;
							}
							if (commandDoc.TryGetValue("indexes", out BsonValue? indexes) && indexes is BsonArray indexArray)
							{
								build.IndexNames = indexArray.OfType<BsonDocument>().Where(x => x.Contains("name")).Select(x => x["name"].ToString() ?? String.Empty).ToList();
							}
						}
						if (op.TryGetValue("progress", out BsonValue? progress) && progress is BsonDocument progressDoc
							&& progressDoc.TryGetValue("done", out BsonValue? done) && progressDoc.TryGetValue("total", out BsonValue? total) && total.ToDouble() > 0)
						{
							build.ProgressPercent = Math.Round(done.ToDouble() * 100.0 / total.ToDouble(), 1);
						}
						if (op.TryGetValue("msg", out BsonValue? message))
						{
							build.Description = message.ToString();
						}

						builds.Add(build);
					}
				}
			}
			return (builds, true);
		}
		catch (MongoException)
		{
			// $currentOp requires the inprog privilege, which restricted deployment credentials may lack
			return (builds, false);
		}
	}
}
