// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Net;
using HordeServer.Utilities;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using MongoDB.Bson;
using MongoDB.Driver;
using MongoDB.Driver.Core.Clusters;
using MongoDB.Driver.Core.Connections;
using MongoDB.Driver.Core.Events;
using MongoDB.Driver.Core.Servers;

namespace HordeServer.Tests.Server;

[TestClass]
public sealed class MongoOperationTrackerMetricsTests : IDisposable
{
	readonly Meter _meter = new Meter("MongoOperationTrackerMetricsTests");
	readonly MetricRecorder _recorder;
	readonly MongoOperationTracker _tracker;

	public MongoOperationTrackerMetricsTests()
	{
		_recorder = new MetricRecorder(_meter, "horde.mongo.");
		_tracker = new MongoOperationTracker(_meter);
	}

	public void Dispose()
	{
		_recorder.Dispose();
		_meter.Dispose();
	}

	[TestMethod]
	public void RecordsOperationDuration()
	{
		_tracker.OperationStarted(1, "Horde", "find", new BsonDocument("find", "Jobs"));
		_tracker.OperationCompleted(1, TimeSpan.FromMilliseconds(250.0));

		RecordedMeasurement measurement = _recorder.Get("horde.mongo.operation.duration").Single();
		Assert.AreEqual(0.25, measurement.Value, 0.0001);
		Assert.AreEqual("Jobs", measurement.GetTag("collection"));
		Assert.AreEqual("find", measurement.GetTag("command"));
		Assert.AreEqual("success", measurement.GetTag("outcome"));
		Assert.AreEqual(0, _recorder.Get("horde.mongo.operation.errors").Count);
	}

	static readonly DatabaseNamespace s_database = new DatabaseNamespace("Horde");
	static readonly ConnectionId s_connectionId = new ConnectionId(new ServerId(new ClusterId(1), new DnsEndPoint("db1", 27017)));

	void StartCommand(int requestId, string commandName, string collection)
		=> _tracker.OnCommandStarted(new CommandStartedEvent(commandName, new BsonDocument(commandName, collection), s_database, null, requestId, s_connectionId));

	[TestMethod]
	public void RecordsFailedCommandFromDriverEvent()
	{
		StartCommand(2, "update", "Leases");
		_tracker.OnCommandFailed(new CommandFailedEvent("update", s_database, new MongoClientException("test failure"), null, 2, s_connectionId, TimeSpan.FromSeconds(1.0)));

		RecordedMeasurement duration = _recorder.Get("horde.mongo.operation.duration").Single();
		Assert.AreEqual("failure", duration.GetTag("outcome"));

		RecordedMeasurement error = _recorder.Get("horde.mongo.operation.errors").Single();
		Assert.AreEqual(1.0, error.Value);
		Assert.AreEqual("Leases", error.GetTag("collection"));
		Assert.AreEqual("update", error.GetTag("command"));
		Assert.AreEqual(nameof(MongoClientException), error.GetTag("error_type"));
	}

	// findAndModify reports a duplicate key as a failed command (ok: 0), which the driver raises as a MongoCommandException
	[TestMethod]
	[DataRow(11000, "duplicate_key", DisplayName = "Duplicate key from an upsert (expected in insert-if-absent patterns)")]
	[DataRow(11001, "duplicate_key", DisplayName = "Legacy duplicate key code")]
	[DataRow(2, nameof(MongoCommandException), DisplayName = "Other command error")]
	public void ClassifiesDuplicateKeyReportedAsFailedCommand(int code, string expectedErrorType)
	{
		StartCommand(5, "findAndModify", "Users");
		BsonDocument result = new BsonDocument { { "ok", 0 }, { "code", code }, { "errmsg", "test failure" } };
		MongoCommandException failure = new MongoCommandException(s_connectionId, "test failure", new BsonDocument("findAndModify", "Users"), result);
		_tracker.OnCommandFailed(new CommandFailedEvent("findAndModify", s_database, failure, null, 5, s_connectionId, TimeSpan.FromMilliseconds(5.0)));

		RecordedMeasurement error = _recorder.Get("horde.mongo.operation.errors").Single();
		Assert.AreEqual("Users", error.GetTag("collection"));
		Assert.AreEqual("findAndModify", error.GetTag("command"));
		Assert.AreEqual(expectedErrorType, error.GetTag("error_type"));
	}

	// Write commands reply ok: 1 even when writes fail; the failures are only reported inside the reply
	[TestMethod]
	[DataRow("{ ok: 1, n: 0, writeErrors: [ { index: 0, code: 11000, errmsg: 'E11000 duplicate key error' } ] }", "duplicate_key", DisplayName = "Duplicate key (expected in insert-if-absent patterns)")]
	[DataRow("{ ok: 1, n: 0, writeErrors: [ { index: 0, code: 11000, errmsg: 'dup' }, { index: 1, code: 121, errmsg: 'Document failed validation' } ] }", "write_error", DisplayName = "Other write error")]
	[DataRow("{ ok: 1, n: 1, writeConcernError: { code: 64, errmsg: 'waiting for replication timed out' } }", "write_concern_error", DisplayName = "Write concern error")]
	public void RecordsWriteErrorsReportedInSuccessfulReply(string reply, string expectedErrorType)
	{
		StartCommand(3, "insert", "Jobs");
		_tracker.OnCommandSucceeded(new CommandSucceededEvent("insert", BsonDocument.Parse(reply), s_database, null, 3, s_connectionId, TimeSpan.FromMilliseconds(5.0)));

		Assert.AreEqual("failure", _recorder.Get("horde.mongo.operation.duration").Single().GetTag("outcome"));

		RecordedMeasurement error = _recorder.Get("horde.mongo.operation.errors").Single();
		Assert.AreEqual("Jobs", error.GetTag("collection"));
		Assert.AreEqual("insert", error.GetTag("command"));
		Assert.AreEqual(expectedErrorType, error.GetTag("error_type"));
	}

	[TestMethod]
	public void SuccessfulReplyWithoutWriteErrorsIsSuccess()
	{
		StartCommand(4, "insert", "Jobs");
		_tracker.OnCommandSucceeded(new CommandSucceededEvent("insert", BsonDocument.Parse("{ ok: 1, n: 1, writeErrors: [] }"), s_database, null, 4, s_connectionId, TimeSpan.FromMilliseconds(5.0)));

		Assert.AreEqual("success", _recorder.Get("horde.mongo.operation.duration").Single().GetTag("outcome"));
		Assert.AreEqual(0, _recorder.Get("horde.mongo.operation.errors").Count);
	}

	[TestMethod]
	public void CommandWithoutCollectionUsesOtherTag()
	{
		_tracker.OperationStarted(1, "Horde", "aggregate", new BsonDocument("aggregate", 1));
		_tracker.OperationCompleted(1, TimeSpan.FromMilliseconds(10.0));

		Assert.AreEqual(MongoOperationTracker.OtherTagValue, _recorder.Get("horde.mongo.operation.duration").Single().GetTag("collection"));
	}

	[TestMethod]
	public void RecordsConnectionPoolMetrics()
	{
		_tracker.ConnectionCheckedOut("db1:27017", TimeSpan.FromMilliseconds(20.0));
		_tracker.ConnectionCheckedOut("db1:27017", TimeSpan.FromMilliseconds(40.0));
		_tracker.ConnectionCheckedIn("db1:27017");
		_tracker.ConnectionCheckOutFailed("db1:27017", TimeSpan.FromSeconds(2.0), "Timeout");

		_recorder.RecordObservableInstruments();

		RecordedMeasurement checkedOut = _recorder.Get("horde.mongo.pool.checked_out").Single();
		Assert.AreEqual(1.0, checkedOut.Value);
		Assert.AreEqual("db1:27017", checkedOut.GetTag("server"));

		IReadOnlyList<RecordedMeasurement> waits = _recorder.Get("horde.mongo.pool.wait.duration");
		CollectionAssert.AreEqual(new[] { 0.02, 0.04, 2.0 }, waits.Select(x => Math.Round(x.Value, 4)).ToArray());

		RecordedMeasurement failure = _recorder.Get("horde.mongo.pool.checkout_failures").Single();
		Assert.AreEqual("Timeout", failure.GetTag("reason"));
	}

	[TestMethod]
	public void CheckedOutCountIsKeptWithoutListener()
	{
		// Checkouts made before anything listens to the meter must still be counted, so a later check-in does not go negative
		using Meter meter = new Meter("MongoOperationTrackerMetricsTests.NoListener");
		MongoOperationTracker tracker = new MongoOperationTracker(meter);
		tracker.ConnectionCheckedOut("db1:27017", TimeSpan.Zero);
		tracker.ConnectionCheckedOut("db1:27017", TimeSpan.Zero);

		using MetricRecorder recorder = new MetricRecorder(meter, "horde.mongo.");
		tracker.ConnectionCheckedIn("db1:27017");
		recorder.RecordObservableInstruments();

		Assert.AreEqual(1.0, recorder.Get("horde.mongo.pool.checked_out").Single().Value);
	}
}
