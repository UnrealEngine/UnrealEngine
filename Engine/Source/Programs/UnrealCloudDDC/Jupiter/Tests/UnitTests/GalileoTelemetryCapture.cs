// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Threading.Tasks;
using Jupiter.Implementation;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit;

internal sealed class GalileoTelemetryCapture : IAsyncDisposable
{
	private readonly Meter _meter = new Meter("UnrealCloudDDC");
	private readonly MeterListener _listener = new MeterListener();
	private readonly ConcurrentQueue<Task> _tasks = new ConcurrentQueue<Task>();
	private readonly ConcurrentQueue<(string Instrument, string Kind, string Namespace, string? Outcome)> _measurements = new();

	public GalileoRepairTelemetry Telemetry { get; }
	public int ScheduledCount => _tasks.Count;
	public bool IsCompleted => _tasks.All(task => task.IsCompleted);

	public GalileoTelemetryCapture()
	{
		_listener.InstrumentPublished = (instrument, listener) =>
		{
			if (ReferenceEquals(instrument.Meter, _meter))
			{
				Assert.IsInstanceOfType<Counter<long>>(instrument);
				Assert.AreEqual(instrument.Name == "galileo.comparison.mismatches" ? "{comparison}" : "{repair}", instrument.Unit);
				listener.EnableMeasurementEvents(instrument);
			}
		};
		_listener.SetMeasurementEventCallback<long>((instrument, value, tags, _) =>
		{
			Assert.AreEqual(1L, value);
			Dictionary<string, object?> attributes = tags.ToArray().ToDictionary(tag => tag.Key, tag => tag.Value);
			bool completed = instrument.Name == "galileo.repair.completed";
			CollectionAssert.AreEquivalent(completed ? new[] { "kind", "namespace", "outcome" } : new[] { "kind", "namespace" }, attributes.Keys.ToArray());
			string kind = (string)attributes["kind"]!;
			CollectionAssert.Contains(new[] { "blob", "cid", "ref" }, kind);
			string? outcome = completed ? (string)attributes["outcome"]! : null;
			if (completed)
			{
				CollectionAssert.Contains(new[] { "success", "failure" }, outcome);
			}
			_measurements.Enqueue((instrument.Name, kind, (string)attributes["namespace"]!, outcome));
		});
		_listener.Start();
		Telemetry = new GalileoRepairTelemetry(_meter);
	}

	public Task Run(string operation, Func<Task> callback)
	{
		Task task = BackgroundTask.Run(operation, callback);
		_tasks.Enqueue(task);
		return task;
	}

	public int Count(string instrument, string kind, string ns, string? outcome = null) =>
		_measurements.Count(measurement => measurement == (instrument, kind, ns, outcome));

	public void AssertCounts(string kind, string ns, int mismatches, int attempts, int successes, int failures)
	{
		Assert.AreEqual(mismatches, Count("galileo.comparison.mismatches", kind, ns), "Mismatches");
		Assert.AreEqual(attempts, Count("galileo.repair.attempts", kind, ns), "Attempts");
		Assert.AreEqual(successes, Count("galileo.repair.completed", kind, ns, "success"), "Successes");
		Assert.AreEqual(failures, Count("galileo.repair.completed", kind, ns, "failure"), "Failures");
	}

	public Task DrainAsync() => Task.WhenAll(_tasks.ToArray()).WaitAsync(TimeSpan.FromSeconds(10));

	public async ValueTask DisposeAsync()
	{
		try
		{
			await DrainAsync();
		}
		finally
		{
			_listener.Dispose();
			_meter.Dispose();
		}
	}
}
