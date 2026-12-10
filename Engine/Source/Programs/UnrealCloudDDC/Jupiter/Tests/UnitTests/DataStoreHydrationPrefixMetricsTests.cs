// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class DataStoreHydrationPrefixMetricsTests
{
	private const string Namespace = "hydration-prefix-tests";
	private const string Encounters = "datastore.partition.hydration.waits";
	private const string SlowWaits = "datastore.partition.hydration.slow_waits";
	private const string Duration = "datastore.partition.hydration.wait.duration";
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(10);

	[TestMethod]
	[DataRow("success")]
	[DataRow("error")]
	[DataRow("canceled")]
	public async Task RefWaitsOmitPrefixesAndRetainCallerRolesAsync(string outcome)
	{
		using Probe probe = new();
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		await using ServiceProvider services = CreateServices(release.Task);
		using DataStoreTablePartition<DataStoreRefRecord> first = new(services, new KeyspaceId(Namespace), TableType.Ref, "first-bucket", false);
		using DataStoreTablePartition<DataStoreRefRecord> second = new(services, new KeyspaceId(Namespace), TableType.Ref, "second-bucket", false);
		using CancellationTokenSource cancellation = new();
		Task<bool>[] callers =
		{
			first.EnsureHydrationAsync(cancellation.Token),
			first.EnsureHydrationAsync(cancellation.Token),
			second.EnsureHydrationAsync(cancellation.Token),
		};
		try
		{
			await Task.Delay(150);
			if (outcome == "canceled")
			{
				await cancellation.CancelAsync();
			}
			else if (outcome == "error")
			{
				release.SetException(new InvalidOperationException("replay failed"));
			}
			else
			{
				release.SetResult();
			}
			foreach (Task<bool> caller in callers)
			{
				if (outcome == "canceled")
				{
					await Assert.ThrowsExactlyAsync<TaskCanceledException>(() => caller.WaitAsync(s_timeout));
				}
				else if (outcome == "error")
				{
					await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => caller.WaitAsync(s_timeout));
				}
				else
				{
					await caller.WaitAsync(s_timeout);
				}
			}

			foreach (string name in new[] { Encounters, SlowWaits, Duration })
			{
				Measurement[] measurements = probe.Measurements.Where(m => m.Name == name).ToArray();
				Assert.AreEqual(3, measurements.Length);
				Assert.IsTrue(measurements.All(m => !m.Tags.ContainsKey("datastore.prefix")));
				Assert.IsTrue(measurements.All(m => Equals(m.Tags["datastore.table_type"], "Ref")));
				if (name != Encounters)
				{
					Assert.IsTrue(measurements.All(m => Equals(m.Tags["datastore.hydration.outcome"], outcome)));
					Assert.AreEqual(1, measurements.Count(m => Equals(m.Tags["datastore.hydration.role"], "joiner")));
					Assert.AreEqual(2, measurements.Count(m => Equals(m.Tags["datastore.hydration.role"], "initiator")));
				}
			}
			Assert.IsFalse(probe.Measurements.Where(m => m.Name == "datastore.partition.load.duration").Any(m => m.Tags.ContainsKey("datastore.prefix")));
		}
		finally
		{
			release.TrySetResult();
			// Caller cancellation must not outlive the shared hydration's owned partition resources.
			if (!release.Task.IsFaulted)
			{
				await first.EnsureHydrationAsync(default, onRequestPath: false).WaitAsync(s_timeout);
				await second.EnsureHydrationAsync(default, onRequestPath: false).WaitAsync(s_timeout);
			}
		}
	}

	[TestMethod]
	public async Task HashPartitionWaitsOmitPrefixesAsync()
	{
		using Probe probe = new();
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		await using ServiceProvider services = CreateServices(release.Task);
		using DataStoreTablePartition<DataStoreBlobRecord> blob = new(services, new KeyspaceId(Namespace), TableType.Blob, "ab", false);
		using DataStoreTablePartition<DataStoreCidRecord> cid = new(services, new KeyspaceId(Namespace), TableType.Cid, "cd", false);
		Task<bool> blobWait = blob.EnsureHydrationAsync(default);
		Task<bool> cidWait = cid.EnsureHydrationAsync(default);
		try
		{
			await Task.Delay(150);
			release.SetResult();
			await Task.WhenAll(blobWait, cidWait).WaitAsync(s_timeout);
			foreach (string name in new[] { Encounters, SlowWaits, Duration })
			{
				Measurement[] measurements = probe.Measurements.Where(m => m.Name == name).ToArray();
				Assert.AreEqual(2, measurements.Length);
				CollectionAssert.AreEquivalent(new[] { "Blob", "Cid" }, measurements.Select(m => m.Tags["datastore.table_type"]).ToArray());
				Assert.IsTrue(measurements.All(m => !m.Tags.ContainsKey("datastore.prefix")));
			}
			Assert.IsFalse(probe.Measurements.Where(m => m.Name == "datastore.partition.load.duration").Any(m => m.Tags.ContainsKey("datastore.prefix")));
		}
		finally
		{
			release.TrySetResult();
			await Task.WhenAll(blobWait, cidWait).WaitAsync(s_timeout);
		}
	}

	private static ServiceProvider CreateServices(Task release)
	{
		Mock<IDataStoreTableLog> log = new();
		log.Setup(x => x.GetEntriesAsync(It.IsAny<DataStoreSegmentId?>(), It.IsAny<Action<DataStoreSegmentId, Exception>?>(), It.IsAny<CancellationToken>()))
			.Returns(() => ReadAsync(release));
		Mock<IDataStoreTableLogService> logs = new();
		logs.Setup(x => x.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>())).Returns(log.Object);
		Mock<IOptionsMonitor<DataStoreSettings>> settings = new();
		settings.SetupGet(x => x.CurrentValue).Returns(new DataStoreSettings { CompactPartitionsEnabled = false });
		ServiceCollection services = new();
		services.AddLogging();
		services.AddSingleton(logs.Object);
		services.AddSingleton(settings.Object);
		services.AddSingleton(TracerProvider.Default.GetTracer(Namespace));
		return services.BuildServiceProvider();
	}

	private static async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> ReadAsync(Task release)
	{
		await release.WaitAsync(s_timeout);
		yield break;
	}

	private sealed record Measurement(string Name, Dictionary<string, object?> Tags);

	private sealed class Probe : IDisposable
	{
		private readonly MeterListener _listener = new();
		public ConcurrentQueue<Measurement> Measurements { get; } = new();

		public Probe()
		{
			_listener.InstrumentPublished = (instrument, listener) =>
			{
				if (instrument.Meter.Name == DataStoreTelemetry.Name)
				{
					listener.EnableMeasurementEvents(instrument);
				}
			};
			_listener.SetMeasurementEventCallback<long>((instrument, _, tags, _) => Record(instrument, tags));
			_listener.SetMeasurementEventCallback<double>((instrument, _, tags, _) => Record(instrument, tags));
			_listener.Start();
		}

		private void Record(Instrument instrument, ReadOnlySpan<KeyValuePair<string, object?>> tags)
		{
			Dictionary<string, object?> values = tags.ToArray().ToDictionary(t => t.Key, t => t.Value);
			if (values.TryGetValue("datastore.keyspace", out object? keyspace) && Equals(keyspace, Namespace))
			{
				Measurements.Enqueue(new Measurement(instrument.Name, values));
			}
		}

		public void Dispose() => _listener.Dispose();
	}
}
