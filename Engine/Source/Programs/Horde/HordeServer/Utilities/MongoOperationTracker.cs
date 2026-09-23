// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using HordeServer.Telemetry;
using Microsoft.Extensions.Logging;
using MongoDB.Bson;
using MongoDB.Driver.Core.Configuration;
using MongoDB.Driver.Core.Events;

namespace HordeServer.Utilities
{
	/// <summary>
	/// A completed database operation retained because it was among the slowest in the tracking window
	/// </summary>
	/// <param name="TimeUtc">Time the operation completed</param>
	/// <param name="Duration">How long the operation took</param>
	/// <param name="Command">Command name (find, update, aggregate, ...)</param>
	/// <param name="Collection">Target collection, when the command names one</param>
	/// <param name="Attribution">Caller attribution from the operation comment, when stamped</param>
	/// <param name="User">User or service account parsed from the attribution; "(server)" for background work</param>
	/// <param name="Method">HTTP method parsed from the attribution</param>
	/// <param name="Route">Route template parsed from the attribution</param>
	/// <param name="TraceId">Trace id parsed from the attribution</param>
	public sealed record MongoSlowOperation(DateTime TimeUtc, TimeSpan Duration, string Command, string Collection, string? Attribution, string User, string Method, string Route, string TraceId);

	/// <summary>
	/// Database operations aggregated per caller, route, collection and command over one flush interval
	/// </summary>
	/// <param name="User">User or service account; "(server)" for background work</param>
	/// <param name="Method">HTTP method of the originating route</param>
	/// <param name="Route">Route template of the originating request</param>
	/// <param name="Collection">Target collection</param>
	/// <param name="Command">Command name</param>
	/// <param name="Count">Number of operations</param>
	/// <param name="TotalMs">Sum of operation durations in milliseconds</param>
	/// <param name="MaxMs">Longest single operation in milliseconds</param>
	public sealed record MongoOperationAggregate(string User, string Method, string Route, string Collection, string Command, long Count, double TotalMs, double MaxMs);

	/// <summary>
	/// Measures the duration of every database command through driver events. Retains the slowest recent
	/// operations, and aggregates all operations per caller, route, collection and command for telemetry.
	/// Caller identity comes from the comment stamped by MongoOperationComments. Unlike the currentOp sweep
	/// in MongoMaintenanceService - which only sees operations still in flight when it samples - this
	/// observes every operation on completion, so it answers "what are the slowest operations and who issues
	/// them" regardless of how briefly they run. Works identically when the database rejects operation
	/// comments; operations are then tracked without attribution.
	///
	/// The fast path is one dictionary write per command plus a short per-bucket lock on completion; the
	/// slowest-set lock is only taken for operations slower than the current slowest set.
	/// </summary>
	public sealed class MongoOperationTracker
	{
		/// <summary>
		/// Number of slowest operations retained
		/// </summary>
		public const int MaxOperations = 50;

		/// <summary>
		/// Maximum number of distinct aggregation keys per flush interval; further keys fold into a
		/// per-user overflow bucket rather than growing without bound
		/// </summary>
		public const int MaxAggregateKeys = 1000;

		/// <summary>
		/// Maximum number of per-user overflow buckets per flush interval, on top of
		/// <see cref="MaxAggregateKeys"/>; operations from further users fold into a single bucket that
		/// carries no attribution
		/// </summary>
		public const int MaxUserOverflowKeys = 1000;

		/// <summary>
		/// Placeholder recorded in place of the dimensions an overflow bucket drops: the route of a per-user
		/// overflow bucket, and the user of the unattributed one. Shared with the telemetry record so readers
		/// of the table can recognise overflow rows.
		/// </summary>
		public const string OverflowLabel = DatabaseOperationsTelemetry.OverflowLabel;

		/// <summary>
		/// How long a retained slow operation remains relevant
		/// </summary>
		public static readonly TimeSpan Window = TimeSpan.FromHours(1.0);

		/// <summary>
		/// User recorded for operations issued outside a request context
		/// </summary>
		public const string BackgroundUser = "(server)";

		/// <summary>
		/// Tracker instance registered with the database client
		/// </summary>
		public static MongoOperationTracker Instance { get; } = new MongoOperationTracker();

		// Handshake, auth, heartbeat and monitoring commands are noise rather than application operations
		static readonly HashSet<string> s_ignoredCommands = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
		{
			"hello", "isMaster", "ping", "buildInfo", "saslStart", "saslContinue", "authenticate", "getnonce", "endSessions", "killCursors",
			"dbStats", "collStats", "serverStatus", "listCollections", "listIndexes"
		};

		sealed record InFlightOp(string Command, string Collection, string? Attribution, string User, string Method, string Route, string TraceId);

		readonly record struct AggregateKey(string User, string Method, string Route, string Collection, string Command);

		sealed class AggregateBucket
		{
			public long Count { get; set; }
			public double TotalMs { get; set; }
			public double MaxMs { get; set; }
		}

		static readonly AggregateKey s_overflowKey = new AggregateKey(OverflowLabel, "", "", "", "");

		readonly ConcurrentDictionary<int, InFlightOp> _inFlightOps = new ConcurrentDictionary<int, InFlightOp>();
		readonly Lock _lockObject = new Lock();
		readonly List<MongoSlowOperation> _slowestOps = new List<MongoSlowOperation>();

		ConcurrentDictionary<AggregateKey, AggregateBucket> _aggregates = new ConcurrentDictionary<AggregateKey, AggregateBucket>();
		DateTime _aggregatesSinceUtc;

		// Operations at or below this duration cannot enter the slowest set, so they skip the lock entirely
		long _floorTicks;

		TimeSpan _warnThreshold;
		ILogger? _logger;

		/// <summary>
		/// Time source; replaceable for tests
		/// </summary>
		internal Func<DateTime> GetUtcNow { get; set; } = () => DateTime.UtcNow;

		internal MongoOperationTracker()
		{
			_aggregatesSinceUtc = DateTime.UtcNow;
		}

		/// <summary>
		/// Sets the threshold above which completed operations are logged as warnings, and the logger to
		/// write them to. Tracking is always active.
		/// </summary>
		public void Configure(TimeSpan warnThreshold, ILogger logger)
		{
			_warnThreshold = warnThreshold;
			_logger = logger;
		}

		/// <summary>
		/// Subscribes to command events on the database cluster
		/// </summary>
		public void Register(ClusterBuilder clusterBuilder)
		{
			clusterBuilder.Subscribe<CommandStartedEvent>(ev => OperationStarted(ev.RequestId, ev.DatabaseNamespace?.DatabaseName ?? String.Empty, ev.CommandName, ev.Command));
			clusterBuilder.Subscribe<CommandSucceededEvent>(ev => OperationCompleted(ev.RequestId, ev.Duration));
			clusterBuilder.Subscribe<CommandFailedEvent>(ev => OperationCompleted(ev.RequestId, ev.Duration));
		}

		/// <summary>
		/// Gets the slowest operations within the tracking window, slowest first
		/// </summary>
		public IReadOnlyList<MongoSlowOperation> GetSlowOperations()
		{
			DateTime minTime = GetUtcNow() - Window;
			lock (_lockObject)
			{
				return _slowestOps.Where(x => x.TimeUtc >= minTime).OrderByDescending(x => x.Duration).ToList();
			}
		}

		/// <summary>
		/// Returns the operation aggregates accumulated since the previous flush, and resets them
		/// </summary>
		public (IReadOnlyList<MongoOperationAggregate> Aggregates, TimeSpan Interval) FlushAggregates()
		{
			ConcurrentDictionary<AggregateKey, AggregateBucket> aggregates = Interlocked.Exchange(ref _aggregates, new ConcurrentDictionary<AggregateKey, AggregateBucket>());

			DateTime utcNow = GetUtcNow();
			TimeSpan interval = utcNow - _aggregatesSinceUtc;
			_aggregatesSinceUtc = utcNow;

			List<MongoOperationAggregate> results = new List<MongoOperationAggregate>(aggregates.Count);
			foreach ((AggregateKey key, AggregateBucket bucket) in aggregates)
			{
				lock (bucket)
				{
					results.Add(new MongoOperationAggregate(key.User, key.Method, key.Route, key.Collection, key.Command, bucket.Count, bucket.TotalMs, bucket.MaxMs));
				}
			}
			return (results, interval);
		}

		/// <summary>
		/// Splits an operation comment of the form "user via METHOD /route (trace id)" into its parts
		/// </summary>
		internal static bool TryParseAttribution(string attribution, out string user, out string method, out string route, out string traceId)
		{
			user = method = route = traceId = String.Empty;

			int viaIdx = attribution.IndexOf(" via ", StringComparison.Ordinal);
			if (viaIdx < 0)
			{
				return false;
			}
			user = attribution.Substring(0, viaIdx);

			string rest = attribution.Substring(viaIdx + 5);
			int traceIdx = rest.IndexOf(" (trace ", StringComparison.Ordinal);
			if (traceIdx >= 0)
			{
				traceId = rest.Substring(traceIdx + 8).TrimEnd(')');
				rest = rest.Substring(0, traceIdx);
			}

			int spaceIdx = rest.IndexOf(' ', StringComparison.Ordinal);
			if (spaceIdx < 0)
			{
				route = rest;
			}
			else
			{
				method = rest.Substring(0, spaceIdx);
				route = rest.Substring(spaceIdx + 1);
			}
			return true;
		}

		internal void OperationStarted(int requestId, string databaseName, string commandName, BsonDocument command)
		{
			if (s_ignoredCommands.Contains(commandName) || databaseName.Length == 0 || databaseName.Equals("admin", StringComparison.Ordinal) || databaseName.Equals("local", StringComparison.Ordinal) || databaseName.Equals("config", StringComparison.Ordinal))
			{
				return;
			}
			if (_inFlightOps.Count > 4096)
			{
				// Terminal events should always drain this map; guard against leaking if they do not
				_inFlightOps.Clear();
			}

			// The command's first element usually names the target collection (eg. { find: "Jobs", ... });
			// cursor commands carry it in a separate field
			string collection = String.Empty;
			if (command.TryGetValue(commandName, out BsonValue? target) && target is BsonString targetName)
			{
				collection = targetName.Value;
			}
			else if (command.TryGetValue("collection", out BsonValue? cursorTarget) && cursorTarget is BsonString cursorTargetName)
			{
				collection = cursorTargetName.Value;
			}

			string? attribution = null;
			string user = BackgroundUser, method = String.Empty, route = String.Empty, traceId = String.Empty;
			if (command.TryGetValue("comment", out BsonValue? comment) && comment.ToString() is string commentText && commentText.Length > 0)
			{
				attribution = commentText;
				if (!TryParseAttribution(commentText, out user, out method, out route, out traceId))
				{
					user = BackgroundUser;
				}
			}

			_inFlightOps.TryAdd(requestId, new InFlightOp(commandName, collection, attribution, user, method, route, traceId));
		}

		internal void OperationCompleted(int requestId, TimeSpan duration)
		{
			if (!_inFlightOps.TryRemove(requestId, out InFlightOp? op))
			{
				return;
			}

			if (_warnThreshold > TimeSpan.Zero && duration >= _warnThreshold)
			{
				_logger?.LogWarning("Slow database operation completed: {Command} on {Collection} took {Duration}{Attribution}", op.Command, op.Collection, duration, (op.Attribution != null) ? $" - {op.Attribution}" : "");
			}

			// Per-caller aggregation; the overflow buckets bound key cardinality. Past the key limit an
			// operation keeps its user and loses its route, collection and command, so per-user totals stay
			// accurate; it only loses the user once the per-user overflow buckets are exhausted too.
			AggregateKey key = new AggregateKey(op.User, op.Method, op.Route, op.Collection, op.Command);
			ConcurrentDictionary<AggregateKey, AggregateBucket> aggregates = _aggregates;
			if (!aggregates.TryGetValue(key, out AggregateBucket? bucket))
			{
				int keyCount = aggregates.Count;
				if (keyCount >= MaxAggregateKeys)
				{
					key = new AggregateKey(op.User, "", OverflowLabel, "", "");
					if (!aggregates.TryGetValue(key, out bucket) && keyCount >= MaxAggregateKeys + MaxUserOverflowKeys)
					{
						key = s_overflowKey;
					}
				}
				bucket ??= aggregates.GetOrAdd(key, _ => new AggregateBucket());
			}
			double durationMs = duration.TotalMilliseconds;
			lock (bucket)
			{
				bucket.Count++;
				bucket.TotalMs += durationMs;
				bucket.MaxMs = Math.Max(bucket.MaxMs, durationMs);
			}

			if (duration.Ticks <= Interlocked.Read(ref _floorTicks))
			{
				return;
			}

			DateTime utcNow = GetUtcNow();
			lock (_lockObject)
			{
				_slowestOps.RemoveAll(x => x.TimeUtc < utcNow - Window);
				_slowestOps.Add(new MongoSlowOperation(utcNow, duration, op.Command, op.Collection, op.Attribution, op.User, op.Method, op.Route, op.TraceId));
				if (_slowestOps.Count > MaxOperations)
				{
					_slowestOps.Sort((a, b) => b.Duration.CompareTo(a.Duration));
					_slowestOps.RemoveRange(MaxOperations, _slowestOps.Count - MaxOperations);
				}

				// Once the set is full, only operations slower than its floor need the lock. The floor resets
				// to zero as a side effect of pruning old entries keeping the set below capacity.
				Interlocked.Exchange(ref _floorTicks, (_slowestOps.Count >= MaxOperations) ? _slowestOps.Min(x => x.Duration.Ticks) : 0);
			}
		}
	}
}
