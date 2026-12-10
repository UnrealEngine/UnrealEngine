// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DataStoreReplicationProgressTests
{
	private const string Lag = "datastore-replication.oldest-outstanding-age";
	private const string Age = "datastore-replication.inventory-age";
	private const string Coverage = "datastore-replication.inventory-coverage";
	private static readonly DataStoreReplicationPartition s_first = new(new KeyspaceId("ns"), "first");
	private static readonly DataStoreReplicationPartition s_second = new(new KeyspaceId("ns"), "second");

	[TestMethod]
	public void PartialCoverageDoesNotReportZeroLagOrInventFreshness()
	{
		using Probe probe = new();
		Assert.AreEqual(0, probe.Collect().Count);
		probe.Progress.BeginSweep(TableType.Ref);
		Assert.AreEqual(0, probe.Value(Coverage));
		Assert.IsFalse(probe.Collect().ContainsKey((Lag, "Ref")));
		probe.Progress.Discover(TableType.Ref, new() { s_first, s_second }, probe.Clock.Now);
		probe.Clock.Now += TimeSpan.FromSeconds(5);
		probe.Progress.BeginInventory(TableType.Ref, s_first, Array.Empty<DataStoreSegmentReplicationLogEvent>(), probe.Clock.Now);
		probe.Progress.FinishInventory(TableType.Ref, s_first);
		Assert.AreEqual(0.5, probe.Value(Coverage));
		Assert.IsFalse(probe.Collect().ContainsKey((Lag, "Ref")));
		Assert.IsFalse(probe.Collect().ContainsKey((Age, "Ref")));

		DataStoreSegmentReplicationLogEvent segment = Segment(probe.Clock.Now - TimeSpan.FromSeconds(120), s_second);
		probe.Progress.BeginInventory(TableType.Ref, s_second, new[] { segment }, probe.Clock.Now);
		probe.Progress.Pending(segment);
		Assert.AreEqual(120, probe.Value(Lag));
		Assert.AreEqual(5, probe.Value(Age));
		probe.Progress.FinishSegment(segment, true);
		Assert.IsFalse(probe.Collect().ContainsKey((Lag, "Ref")));
		probe.Progress.FinishInventory(TableType.Ref, s_second);
		Assert.AreEqual(1, probe.Value(Coverage));
		Assert.AreEqual(0, probe.Value(Lag));
		probe.Clock.Now += TimeSpan.FromSeconds(20);
		Assert.AreEqual(25, probe.Value(Age));
	}

	[TestMethod]
	public void FailedSegmentsSurviveSweepsAndAdvanceOnlyAfterConfirmation()
	{
		using Probe probe = new();
		DataStoreSegmentReplicationLogEvent oldest = Segment(probe.Clock.Now - TimeSpan.FromSeconds(300), s_first);
		DataStoreSegmentReplicationLogEvent later = Segment(probe.Clock.Now - TimeSpan.FromSeconds(100), s_first);
		DataStoreSegmentReplicationLogEvent[] inventory = { oldest, later };
		probe.Progress.BeginSweep(TableType.Ref);
		probe.Progress.Discover(TableType.Ref, new() { s_first, s_second }, probe.Clock.Now);
		probe.Progress.BeginInventory(TableType.Ref, s_first, inventory, probe.Clock.Now);
		probe.Progress.Pending(oldest);
		probe.Progress.FinishSegment(oldest, false);
		probe.Progress.Pending(later);
		Assert.AreEqual(300, probe.Value(Lag));
		probe.Progress.FinishSegment(later, false);
		probe.Progress.FinishInventory(TableType.Ref, s_first);
		probe.Progress.BeginInventory(TableType.Ref, s_second, Array.Empty<DataStoreSegmentReplicationLogEvent>(), probe.Clock.Now);
		probe.Progress.FinishInventory(TableType.Ref, s_second);
		Assert.AreEqual(1, probe.Value(Coverage), "Coverage measures examination, not successful replication.");
		probe.Clock.Now += TimeSpan.FromSeconds(30);

		probe.Progress.BeginSweep(TableType.Ref);
		// A discovery failure must preserve known backlog and stale timestamps, but invalidate coverage.
		Assert.AreEqual(0, probe.Value(Coverage));
		Assert.AreEqual(330, probe.Value(Lag));
		Assert.AreEqual(30, probe.Value(Age));
		probe.Progress.Discover(TableType.Ref, new() { s_first }, probe.Clock.Now);
		// A partition listing failure likewise leaves the prior observation intact.
		Assert.AreEqual(330, probe.Value(Lag));
		Assert.AreEqual(30, probe.Value(Age));
		probe.Progress.BeginInventory(TableType.Ref, s_first, inventory, probe.Clock.Now);
		probe.Progress.FinishSegment(oldest, true);
		Assert.IsFalse(probe.Collect().ContainsKey((Lag, "Ref")), "Unvisited segments prevent reporting a caught-up zero.");
		probe.Progress.Pending(later);
		Assert.AreEqual(130, probe.Value(Lag));
		probe.Progress.FinishSegment(later, false);
		probe.Progress.FinishInventory(TableType.Ref, s_first);
		Assert.AreEqual(130, probe.Value(Lag));

		probe.Progress.BeginSweep(TableType.Ref);
		probe.Progress.Discover(TableType.Ref, new() { s_first }, probe.Clock.Now);
		probe.Progress.BeginInventory(TableType.Ref, s_first, inventory, probe.Clock.Now);
		probe.Progress.FinishSegment(oldest, true);
		probe.Progress.FinishSegment(later, true);
		probe.Progress.FinishInventory(TableType.Ref, s_first);
		Assert.AreEqual(0, probe.Value(Lag));
	}

	[TestMethod]
	public void SuccessfulInventoriesRemoveDisappearedSegmentsAndPartitions()
	{
		using Probe probe = new();
		DataStoreSegmentReplicationLogEvent segment = Segment(probe.Clock.Now - TimeSpan.FromHours(1), s_first);
		probe.Progress.BeginSweep(TableType.Ref);
		probe.Progress.Discover(TableType.Ref, new() { s_first }, probe.Clock.Now);
		probe.Progress.BeginInventory(TableType.Ref, s_first, new[] { segment }, probe.Clock.Now);
		probe.Progress.Pending(segment);
		probe.Progress.FinishSegment(segment, false);
		probe.Progress.FinishInventory(TableType.Ref, s_first);
		Assert.AreEqual(3600, probe.Value(Lag));
		probe.Progress.BeginSweep(TableType.Ref);
		probe.Progress.Discover(TableType.Ref, new() { s_first }, probe.Clock.Now);
		probe.Progress.BeginInventory(TableType.Ref, s_first, Array.Empty<DataStoreSegmentReplicationLogEvent>(), probe.Clock.Now);
		probe.Progress.FinishInventory(TableType.Ref, s_first);
		Assert.AreEqual(0, probe.Value(Lag));

		probe.Progress.BeginSweep(TableType.Ref);
		probe.Progress.Discover(TableType.Ref, new() { s_first }, probe.Clock.Now);
		probe.Progress.BeginInventory(TableType.Ref, s_first, new[] { segment }, probe.Clock.Now);
		probe.Progress.Pending(segment);
		probe.Progress.FinishSegment(segment, false);
		probe.Progress.BeginSweep(TableType.Ref);
		probe.Progress.Discover(TableType.Ref, new(), probe.Clock.Now);
		Assert.AreEqual(0, probe.Value(Lag));
		Assert.AreEqual(1, probe.Value(Coverage));
		Assert.AreEqual(0, probe.Value(Age));
	}

	[TestMethod]
	public void TablesStaySeparateAndNewPartitionsInvalidateFreshness()
	{
		using Probe probe = new();
		probe.Progress.BeginSweep(TableType.Ref);
		probe.Progress.Discover(TableType.Ref, new(), probe.Clock.Now);
		probe.Progress.Discover(TableType.Cid, new(), probe.Clock.Now);
		Assert.AreEqual(1, probe.Value(Coverage, "Cid"));
		probe.Progress.BeginSweep(TableType.Ref);
		probe.Progress.Discover(TableType.Ref, new() { s_first }, probe.Clock.Now);
		Assert.IsFalse(probe.Collect().ContainsKey((Age, "Ref")));
		Assert.AreEqual(1, probe.Value(Coverage, "Cid"));
		Assert.AreEqual(0, probe.Value(Lag, "Cid"));
		DataStoreSegmentReplicationLogEvent future = Segment(probe.Clock.Now + TimeSpan.FromSeconds(10), s_first);
		probe.Progress.BeginInventory(TableType.Ref, s_first, new[] { future }, probe.Clock.Now);
		probe.Progress.Pending(future);
		Assert.AreEqual(0, probe.Value(Lag), "Clock skew must not produce negative age.");
		Assert.AreEqual(0, probe.Value(Lag, "Cid"));
	}

	[TestMethod]
	public void PassMetricsRemainScopedToTheTableBeingPolled()
	{
		using Probe probe = new();
		probe.Progress.BeginSweep(TableType.Cid);
		probe.Progress.BeginSweep(TableType.Ref);
		Assert.AreEqual(1, probe.Value("datastore-replication.pass.running", "Cid"));
		probe.Progress.EndSweep(TableType.Ref, completed: true);
		probe.Clock.Now += TimeSpan.FromSeconds(20);
		Assert.AreEqual(20, probe.Value("datastore-replication.pass.completed-age"));
		Assert.IsFalse(probe.Collect().ContainsKey(("datastore-replication.pass.completed-age", "Cid")));
		probe.Progress.BeginSweep(TableType.Ref);
		Assert.AreEqual(1, probe.Value("datastore-replication.pass.running", "Cid"));
		probe.Progress.EndSweep(TableType.Ref, completed: false);
		Assert.AreEqual(20, probe.Value("datastore-replication.pass.completed-age"));
		Assert.AreEqual(0, probe.Value("datastore-replication.pass.running"));
	}

	[TestMethod]
	public void InterruptedWorkRemainsVisibleUntilStopAndCallbacksEndOnDisposal()
	{
		using Probe probe = new();
		DataStoreSegmentReplicationLogEvent segment = Segment(probe.Clock.Now - TimeSpan.FromMinutes(1), s_first);
		probe.Progress.BeginSweep(TableType.Ref);
		probe.Progress.Discover(TableType.Ref, new() { s_first }, probe.Clock.Now);
		probe.Progress.BeginInventory(TableType.Ref, s_first, new[] { segment }, probe.Clock.Now);
		probe.Progress.Pending(segment);
		probe.Progress.FinishSegment(segment, false);
		Assert.AreEqual(0, probe.Value(Coverage));
		Assert.AreEqual(60, probe.Value(Lag));
		probe.Progress.Stop();
		Assert.AreEqual(0, probe.Collect().Count);
		probe.Progress.BeginSweep(TableType.Ref);
		Assert.AreEqual(60, probe.Value(Lag));
		probe.Progress.Dispose();
		Assert.AreEqual(0, probe.Collect().Count);
	}

	private static DataStoreSegmentReplicationLogEvent Segment(DateTimeOffset created, DataStoreReplicationPartition partition)
		=> new(partition.Keyspace, TableType.Ref, partition.Prefix, new DataStoreSegmentId(0, (uint)(created.ToUnixTimeSeconds() - 1_609_459_200), 0, 0), 16);

	private sealed class Probe : IDisposable
	{
		private readonly Meter _meter = new(Guid.NewGuid().ToString());
		private readonly MeterListener _listener = new();
		private readonly Dictionary<(string Name, string Table), double> _values = new();
		public TestClock Clock { get; } = new();
		public DataStoreReplicationProgress Progress { get; }

		public Probe()
		{
			Progress = new(_meter, "replicator", "namespace", new[] { TableType.Ref, TableType.Cid }, Clock);
			_listener.InstrumentPublished = (instrument, listener) =>
			{
				if (instrument.Meter.Name == _meter.Name)
				{
					listener.EnableMeasurementEvents(instrument);
				}
			};
			_listener.SetMeasurementEventCallback<double>((instrument, value, tags, state) =>
			{
				Dictionary<string, object?> attributes = new(tags.ToArray());
				Assert.AreEqual("replicator", attributes["replicator"]);
				Assert.AreEqual("namespace", attributes["namespace"]);
				Assert.AreEqual(3, attributes.Count);
				_values[(instrument.Name, (string)attributes["datastore.table_type"]!)] = value;
			});
			_listener.Start();
		}

		public Dictionary<(string Name, string Table), double> Collect()
		{
			_values.Clear();
			_listener.RecordObservableInstruments();
			return _values;
		}

		public double Value(string name, string table = "Ref") => Collect()[(name, table)];

		public void Dispose()
		{
			Progress.Dispose();
			_listener.Dispose();
			_meter.Dispose();
		}
	}

	private sealed class TestClock : TimeProvider
	{
		public DateTimeOffset Now { get; set; } = new(2026, 11, 10, 12, 0, 0, TimeSpan.Zero);
		public override DateTimeOffset GetUtcNow() => Now;
	}
}
