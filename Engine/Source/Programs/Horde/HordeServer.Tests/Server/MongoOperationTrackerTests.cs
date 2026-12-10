// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using HordeServer.Utilities;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using MongoDB.Bson;

namespace HordeServer.Tests.Server;

[TestClass]
public class MongoOperationTrackerTests
{
	static readonly DateTime s_baseTime = new DateTime(2026, 1, 1, 12, 0, 0, DateTimeKind.Utc);

	static MongoOperationTracker CreateTracker(Func<DateTime>? getUtcNow = null)
	{
		MongoOperationTracker tracker = new MongoOperationTracker();
		tracker.GetUtcNow = getUtcNow ?? (() => s_baseTime);
		return tracker;
	}

	[TestMethod]
	public void RecordsOperationWithCollectionAndAttribution()
	{
		MongoOperationTracker tracker = CreateTracker();

		BsonDocument command = new BsonDocument { { "find", "Jobs" }, { "comment", "jane.doe via GET /api/v1/jobs" } };
		tracker.OperationStarted(1, "Horde", "find", command);
		tracker.OperationCompleted(1, TimeSpan.FromMilliseconds(250.0));

		IReadOnlyList<MongoSlowOperation> ops = tracker.GetSlowOperations();
		Assert.AreEqual(1, ops.Count);
		Assert.AreEqual("find", ops[0].Command);
		Assert.AreEqual("Jobs", ops[0].Collection);
		Assert.AreEqual("jane.doe via GET /api/v1/jobs", ops[0].Attribution);
		Assert.AreEqual(250.0, ops[0].Duration.TotalMilliseconds, 0.001);
	}

	[TestMethod]
	public void ResolvesCursorCommandCollection()
	{
		MongoOperationTracker tracker = CreateTracker();

		BsonDocument command = new BsonDocument { { "getMore", new BsonInt64(12345) }, { "collection", "Leases" } };
		tracker.OperationStarted(2, "Horde", "getMore", command);
		tracker.OperationCompleted(2, TimeSpan.FromMilliseconds(50.0));

		Assert.AreEqual("Leases", tracker.GetSlowOperations().Single().Collection);
	}

	[TestMethod]
	public void IgnoresHandshakeAndAdminCommands()
	{
		MongoOperationTracker tracker = CreateTracker();

		tracker.OperationStarted(3, "Horde", "ping", new BsonDocument("ping", 1));
		tracker.OperationCompleted(3, TimeSpan.FromSeconds(5.0));

		tracker.OperationStarted(4, "admin", "aggregate", new BsonDocument("aggregate", 1));
		tracker.OperationCompleted(4, TimeSpan.FromSeconds(5.0));

		Assert.AreEqual(0, tracker.GetSlowOperations().Count);
	}

	[TestMethod]
	public void KeepsOnlySlowestOperations()
	{
		MongoOperationTracker tracker = CreateTracker();

		for (int idx = 0; idx < MongoOperationTracker.MaxOperations + 20; idx++)
		{
			tracker.OperationStarted(idx, "Horde", "find", new BsonDocument("find", $"Collection{idx}"));
			tracker.OperationCompleted(idx, TimeSpan.FromMilliseconds(idx + 1));
		}

		IReadOnlyList<MongoSlowOperation> ops = tracker.GetSlowOperations();
		Assert.AreEqual(MongoOperationTracker.MaxOperations, ops.Count);

		// The slowest survive, ordered slowest first
		Assert.AreEqual(MongoOperationTracker.MaxOperations + 20, (int)ops[0].Duration.TotalMilliseconds);
		Assert.IsTrue(ops.All(x => x.Duration.TotalMilliseconds > 20));
		CollectionAssert.AreEqual(ops.OrderByDescending(x => x.Duration).ToList(), ops.ToList());
	}

	[TestMethod]
	public void PrunesOperationsOutsideWindow()
	{
		DateTime now = s_baseTime;
		MongoOperationTracker tracker = CreateTracker(() => now);

		tracker.OperationStarted(1, "Horde", "find", new BsonDocument("find", "Old"));
		tracker.OperationCompleted(1, TimeSpan.FromSeconds(9.0));

		now = s_baseTime + MongoOperationTracker.Window + TimeSpan.FromMinutes(1.0);
		tracker.OperationStarted(2, "Horde", "find", new BsonDocument("find", "New"));
		tracker.OperationCompleted(2, TimeSpan.FromSeconds(1.0));

		IReadOnlyList<MongoSlowOperation> ops = tracker.GetSlowOperations();
		Assert.AreEqual(1, ops.Count);
		Assert.AreEqual("New", ops[0].Collection);
	}

	[TestMethod]
	public void CompletionWithoutStartIsIgnored()
	{
		MongoOperationTracker tracker = CreateTracker();
		tracker.OperationCompleted(99, TimeSpan.FromSeconds(30.0));
		Assert.AreEqual(0, tracker.GetSlowOperations().Count);
	}

	[TestMethod]
	public void ParsesAttributionIntoParts()
	{
		Assert.IsTrue(MongoOperationTracker.TryParseAttribution("jane.doe via GET /api/v1/jobs/{jobId} (trace 4bf92f3577b34da6)", out string user, out string method, out string route, out string traceId));
		Assert.AreEqual("jane.doe", user);
		Assert.AreEqual("GET", method);
		Assert.AreEqual("/api/v1/jobs/{jobId}", route);
		Assert.AreEqual("4bf92f3577b34da6", traceId);

		Assert.IsTrue(MongoOperationTracker.TryParseAttribution("svc-account via POST /api/v2/search", out user, out method, out route, out traceId));
		Assert.AreEqual("svc-account", user);
		Assert.AreEqual("POST", method);
		Assert.AreEqual("/api/v2/search", route);
		Assert.AreEqual("", traceId);

		Assert.IsFalse(MongoOperationTracker.TryParseAttribution("not an attribution", out _, out _, out _, out _));
	}

	[TestMethod]
	public void AggregatesOperationsByCaller()
	{
		MongoOperationTracker tracker = CreateTracker();

		BsonDocument attributed = new BsonDocument { { "find", "Jobs" }, { "comment", "jane.doe via GET /api/v1/jobs" } };
		tracker.OperationStarted(1, "Horde", "find", attributed);
		tracker.OperationCompleted(1, TimeSpan.FromMilliseconds(10.0));
		tracker.OperationStarted(2, "Horde", "find", attributed);
		tracker.OperationCompleted(2, TimeSpan.FromMilliseconds(30.0));

		tracker.OperationStarted(3, "Horde", "insert", new BsonDocument("insert", "Leases"));
		tracker.OperationCompleted(3, TimeSpan.FromMilliseconds(5.0));

		(IReadOnlyList<MongoOperationAggregate> aggregates, _) = tracker.FlushAggregates();
		Assert.AreEqual(2, aggregates.Count);

		MongoOperationAggregate jobs = aggregates.Single(x => x.Collection == "Jobs");
		Assert.AreEqual("jane.doe", jobs.User);
		Assert.AreEqual("GET", jobs.Method);
		Assert.AreEqual("/api/v1/jobs", jobs.Route);
		Assert.AreEqual(2, jobs.Count);
		Assert.AreEqual(40.0, jobs.TotalMs, 0.001);
		Assert.AreEqual(30.0, jobs.MaxMs, 0.001);

		MongoOperationAggregate leases = aggregates.Single(x => x.Collection == "Leases");
		Assert.AreEqual(MongoOperationTracker.BackgroundUser, leases.User);
		Assert.AreEqual(1, leases.Count);

		// Flushing resets the aggregates
		(IReadOnlyList<MongoOperationAggregate> empty, _) = tracker.FlushAggregates();
		Assert.AreEqual(0, empty.Count);
	}

	[TestMethod]
	public void FoldsExcessKeysIntoPerUserThenGlobalOverflow()
	{
		MongoOperationTracker tracker = CreateTracker();
		int requestId = 0;

		void Record(string user, string collection, double durationMs)
		{
			BsonDocument command = new BsonDocument { { "find", collection }, { "comment", $"{user} via GET /api/v1/{collection}" } };
			tracker.OperationStarted(++requestId, "Horde", "find", command);
			tracker.OperationCompleted(requestId, TimeSpan.FromMilliseconds(durationMs));
		}

		// Fill the key limit with distinct detailed keys
		for (int idx = 0; idx < MongoOperationTracker.MaxAggregateKeys; idx++)
		{
			Record("filler", $"Collection{idx}", 1.0);
		}

		// New keys past the limit keep their user and fold into one bucket per user
		Record("jane.doe", "Jobs", 10.0);
		Record("jane.doe", "Leases", 20.0);

		// Exhaust the per-user overflow buckets; each further user gets one until the second limit
		for (int idx = 0; idx < MongoOperationTracker.MaxUserOverflowKeys - 1; idx++)
		{
			Record($"user{idx}", "Jobs", 1.0);
		}

		// A new user past both limits loses attribution, while an existing per-user bucket still accumulates
		Record("late.user", "Jobs", 5.0);
		Record("jane.doe", "Streams", 30.0);

		(IReadOnlyList<MongoOperationAggregate> aggregates, _) = tracker.FlushAggregates();

		MongoOperationAggregate jane = aggregates.Single(x => x.User == "jane.doe");
		Assert.AreEqual(MongoOperationTracker.OverflowLabel, jane.Route);
		Assert.AreEqual("", jane.Collection);
		Assert.AreEqual("", jane.Command);
		Assert.AreEqual(3, jane.Count);
		Assert.AreEqual(60.0, jane.TotalMs, 0.001);
		Assert.AreEqual(30.0, jane.MaxMs, 0.001);

		MongoOperationAggregate overflow = aggregates.Single(x => x.User == MongoOperationTracker.OverflowLabel);
		Assert.AreEqual(1, overflow.Count);
		Assert.AreEqual(5.0, overflow.TotalMs, 0.001);
		Assert.IsFalse(aggregates.Any(x => x.User == "late.user"));

		// Every operation is still counted exactly once
		int total = MongoOperationTracker.MaxAggregateKeys + MongoOperationTracker.MaxUserOverflowKeys - 1 + 4;
		Assert.AreEqual(total, aggregates.Sum(x => x.Count));
		Assert.AreEqual(MongoOperationTracker.MaxAggregateKeys + MongoOperationTracker.MaxUserOverflowKeys + 1, aggregates.Count);
	}
}
