// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using Moq.Contrib.HttpClient;

namespace Jupiter.FunctionalTests.Replication;

[TestClass]
[DoNotParallelize]
public class DataStoreReplicationMetricsTests : FunctionalTestBase
{
	private const string Lag = "datastore-replication.oldest-outstanding-age";
	private const string Age = "datastore-replication.inventory-age";
	private const string Coverage = "datastore-replication.inventory-coverage";
	private const string Namespace = "datastore";
	private const string ReplicatorName = "completion-metrics-test";
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(30);
	private IHost? _host;

	[TestInitialize]
	public async Task SetupAsync()
	{
		Dictionary<string, string?> settings = new()
		{
			["UnrealCloudDDC:DataStoreImplementation"] = "Filesystem",
			["UnrealCloudDDC:EventImplementation"] = "Local",
			["UnrealCloudDDC:ReplicationLogWriterImplementation"] = "Memory",
			["DataStore:Enabled"] = "false",
			["DataStore:RootDir"] = "$(ExecutableLocation)/DataStoreReplicationMetricsTests/" + Guid.NewGuid().ToString("N"),
			["Redis:Enabled"] = "false",
		};
		IConfigurationRoot configuration = new ConfigurationBuilder().AddJsonFile("appsettings.Testing.json", true).AddInMemoryCollection(settings).Build();
		_host = TrackHost(new HostBuilder().ConfigureWebHost(web => web.UseTestServer().UseConfiguration(configuration)
			.UseEnvironment("Testing").UseStartup<JupiterStartup>().ConfigureTestServices(services =>
			{
				services.AddSingleton<IDataStoreObjectStore>(new InMemoryDataStoreObjectStore());
				services.AddSingleton<ILeaderElection>(new LeaderElectionStub(true));
			})).Build());
		await _host.StartAsync();
	}

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge)]
	[DataRow(DataStoreReplicationMode.Seed)]
	public async Task ReportsEachCompletionBeforeTheRunFinishesAsync(DataStoreReplicationMode mode)
	{
		using Meter meter = new(nameof(DataStoreReplicationMetricsTests));
		ConcurrentQueue<Measurement> measurements = new();
		ConcurrentDictionary<string, double> gauges = new();
		using MeterListener listener = Listen(meter, measurements, gauges);
		byte[] bytes = DataStoreSegmentTestData.CreateEmptySegmentBytes();
		DataStoreSegmentReplicationLogEvent first = Segment(bytes, 180);
		DataStoreSegmentReplicationLogEvent second = Segment(bytes, 120);
		Mock<HttpMessageHandler> handler = Handler(bytes, first, second);
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		handler.SetupRequest(Url(second)).Returns(async (HttpRequestMessage request, CancellationToken token) =>
		{
			entered.TrySetResult();
			await release.Task.WaitAsync(token);
			return new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(bytes) };
		});
		using DataStoreReplicator replicator = CreateReplicator(handler, mode, meter);
		Task<bool> run = replicator.TriggerNewReplicationsAsync();
		try
		{
			await entered.Task.WaitAsync(s_timeout);
			Assert.IsFalse(run.IsCompleted);
			AssertMeasurements(measurements, 1);
			listener.RecordObservableInstruments();
			Assert.IsTrue(gauges[Lag] >= 120 && gauges[Lag] < 150, "Only the second segment remains outstanding.");
			Assert.AreEqual(0, gauges[Coverage]);
			Assert.IsTrue(gauges[Age] >= 0);
		}
		finally
		{
			release.TrySetResult();
			await run.WaitAsync(s_timeout);
		}
		Assert.IsTrue(await run);
		AssertMeasurements(measurements, 2);
		Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
		AssertMeasurements(measurements, 2);
		listener.RecordObservableInstruments();
		Assert.AreEqual(0, gauges[Lag]);
		Assert.AreEqual(1, gauges[Coverage]);
		handler.VerifyRequest(Url(first), Times.Once());
		handler.VerifyRequest(Url(second), Times.Once());
		await replicator.StopReplicatingAsync();
		gauges.Clear();
		listener.RecordObservableInstruments();
		Assert.AreEqual(0, gauges.Count);
	}

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge, "missing")]
	[DataRow(DataStoreReplicationMode.Merge, "truncated")]
	[DataRow(DataStoreReplicationMode.Merge, "canceled")]
	[DataRow(DataStoreReplicationMode.Seed, "missing")]
	[DataRow(DataStoreReplicationMode.Seed, "truncated")]
	[DataRow(DataStoreReplicationMode.Seed, "canceled")]
	public async Task ExcludesFailuresAndSkipsButCountsSuccessfulRetryAsync(DataStoreReplicationMode mode, string failure)
	{
		using Meter meter = new(nameof(DataStoreReplicationMetricsTests));
		ConcurrentQueue<Measurement> measurements = new();
		ConcurrentDictionary<string, double> gauges = new();
		using MeterListener listener = Listen(meter, measurements, gauges);
		byte[] bytes = DataStoreSegmentTestData.CreateEmptySegmentBytes();
		DataStoreSegmentReplicationLogEvent segment = Segment(bytes, 180);
		Mock<HttpMessageHandler> handler = Handler(bytes, segment);
		if (failure == "missing")
		{
			handler.SetupRequest(Url(segment)).ReturnsResponse(HttpStatusCode.NotFound);
		}
		else if (failure == "truncated")
		{
			handler.SetupRequest(Url(segment)).ReturnsResponse(bytes[..^1], "application/octet-stream");
		}
		else
		{
			handler.SetupRequest(Url(segment)).ThrowsAsync(new OperationCanceledException("Simulated canceled download."));
		}
		using DataStoreReplicator replicator = CreateReplicator(handler, mode, meter);
		if (failure == "canceled")
		{
			await Assert.ThrowsAsync<OperationCanceledException>(() => replicator.TriggerNewReplicationsAsync());
		}
		else
		{
			Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
		}
		AssertMeasurements(measurements, 0);
		listener.RecordObservableInstruments();
		Assert.IsTrue(gauges[Lag] >= 180);
		Assert.AreEqual(failure == "canceled" ? 0 : 1, gauges[Coverage]);
		Assert.IsTrue(gauges[Age] >= 0);
		handler.SetupRequest(Url(segment)).ReturnsResponse(bytes, "application/octet-stream");
		Assert.IsTrue(await replicator.TriggerNewReplicationsAsync());
		AssertMeasurements(measurements, 1);
		Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
		AssertMeasurements(measurements, 1);
		listener.RecordObservableInstruments();
		Assert.AreEqual(0, gauges[Lag]);
		Assert.AreEqual(1, gauges[Coverage]);
		handler.VerifyRequest(Url(segment), Times.Exactly(2));
	}

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge, 7)]
	[DataRow(DataStoreReplicationMode.Seed, 7)]
	[DataRow(DataStoreReplicationMode.Merge, 3)]
	[DataRow(DataStoreReplicationMode.Seed, 3)]
	public async Task SkipsSegmentsOutsideTheConfiguredAgeWindowAsync(DataStoreReplicationMode mode, int maxAgeDays)
	{
		using Meter meter = new(nameof(DataStoreReplicationMetricsTests));
		ConcurrentQueue<Measurement> measurements = new();
		ConcurrentDictionary<string, double> gauges = new();
		using MeterListener listener = Listen(meter, measurements, gauges);
		ManualTimeProvider clock = new();
		byte[] bytes = DataStoreSegmentTestData.CreateEmptySegmentBytes();
		int maxAgeSeconds = maxAgeDays * 24 * 60 * 60;
		DataStoreSegmentReplicationLogEvent expired = Segment(bytes, maxAgeSeconds + 1, clock.Now);
		DataStoreSegmentReplicationLogEvent boundary = Segment(bytes, maxAgeSeconds, clock.Now);
		DataStoreSegmentReplicationLogEvent recent = Segment(bytes, maxAgeSeconds - 1, clock.Now);
		Mock<HttpMessageHandler> handler = Handler(bytes, expired, boundary, recent);
		Assert.AreEqual(TimeSpan.FromDays(7), new ReplicatorSettings().MaxSegmentAge);
		using DataStoreReplicator replicator = CreateReplicator(handler, mode, meter, clock, maxAgeDays == 7 ? null : TimeSpan.FromDays(maxAgeDays));

		Assert.IsTrue(await replicator.TriggerNewReplicationsAsync());
		AssertMeasurements(measurements, 2);
		Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
		AssertMeasurements(measurements, 2);
		handler.VerifyRequest(Url(expired), Times.Never());
		handler.VerifyRequest(Url(boundary), Times.Once());
		handler.VerifyRequest(Url(recent), Times.Once());
		listener.RecordObservableInstruments();
		Assert.AreEqual(0, gauges[Lag]);
		Assert.AreEqual(1, gauges[Coverage]);
	}

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge)]
	[DataRow(DataStoreReplicationMode.Seed)]
	public async Task RechecksSegmentAgeDuringTheSweepAsync(DataStoreReplicationMode mode)
	{
		using Meter meter = new(nameof(DataStoreReplicationMetricsTests));
		ConcurrentQueue<Measurement> measurements = new();
		ConcurrentDictionary<string, double> gauges = new();
		using MeterListener listener = Listen(meter, measurements, gauges);
		ManualTimeProvider clock = new();
		byte[] bytes = DataStoreSegmentTestData.CreateEmptySegmentBytes();
		DataStoreSegmentReplicationLogEvent first = Segment(bytes, 6 * 24 * 60 * 60, clock.Now);
		DataStoreSegmentReplicationLogEvent second = Segment(bytes, 5 * 24 * 60 * 60, clock.Now);
		Mock<HttpMessageHandler> handler = Handler(bytes, first, second);
		handler.SetupRequest(Url(first)).Returns((HttpRequestMessage request, CancellationToken token) =>
		{
			clock.Now += TimeSpan.FromDays(3);
			return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(bytes) });
		});
		using DataStoreReplicator replicator = CreateReplicator(handler, mode, meter, clock);

		Assert.IsTrue(await replicator.TriggerNewReplicationsAsync());
		AssertMeasurements(measurements, 1);
		handler.VerifyRequest(Url(first), Times.Once());
		handler.VerifyRequest(Url(second), Times.Never());
		listener.RecordObservableInstruments();
		Assert.AreEqual(0, gauges[Lag]);
		Assert.AreEqual(1, gauges[Coverage]);
	}

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge)]
	[DataRow(DataStoreReplicationMode.Seed)]
	public async Task RetiresFailedSegmentsWhenTheyAgeOutAsync(DataStoreReplicationMode mode)
	{
		using Meter meter = new(nameof(DataStoreReplicationMetricsTests));
		ConcurrentQueue<Measurement> measurements = new();
		ConcurrentDictionary<string, double> gauges = new();
		using MeterListener listener = Listen(meter, measurements, gauges);
		ManualTimeProvider clock = new();
		byte[] bytes = DataStoreSegmentTestData.CreateEmptySegmentBytes();
		DataStoreSegmentReplicationLogEvent segment = Segment(bytes, 6 * 24 * 60 * 60, clock.Now);
		Mock<HttpMessageHandler> handler = Handler(bytes, segment);
		handler.SetupRequest(Url(segment)).ReturnsResponse(HttpStatusCode.NotFound);
		using DataStoreReplicator replicator = CreateReplicator(handler, mode, meter, clock);

		Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
		listener.RecordObservableInstruments();
		Assert.AreEqual(TimeSpan.FromDays(6).TotalSeconds, gauges[Lag]);
		clock.Now += TimeSpan.FromDays(2);
		Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
		AssertMeasurements(measurements, 0);
		handler.VerifyRequest(Url(segment), Times.Once());
		listener.RecordObservableInstruments();
		Assert.AreEqual(0, gauges[Lag]);
		Assert.AreEqual(1, gauges[Coverage]);
	}

	private DataStoreReplicator CreateReplicator(Mock<HttpMessageHandler> handler, DataStoreReplicationMode mode, Meter meter, TimeProvider? clock = null, TimeSpan? maxSegmentAge = null)
	{
		ReplicatorSettings settings = new()
		{
			ConnectionString = "http://localhost",
			NamespaceToReplicate = Namespace,
			ReplicatorName = ReplicatorName,
			Version = ReplicatorVersion.DataStore,
			DataStoreReplicationMode = mode,
			DataStoreTableTypes = new[] { "Cid" },
			MaxParallelReplications = 2,
		};
		if (maxSegmentAge.HasValue)
		{
			settings.MaxSegmentAge = maxSegmentAge.Value;
		}
		return ActivatorUtilities.CreateInstance<DataStoreReplicator>(_host!.Services, settings, new ClusterSettings(), handler.CreateClientFactory(), meter, clock ?? TimeProvider.System);
	}

	private static DataStoreSegmentReplicationLogEvent Segment(byte[] bytes, int ageSeconds, DateTimeOffset? now = null)
		=> new(new KeyspaceId("default"), TableType.Cid, "ab", new DataStoreSegmentId(0, (uint)((now ?? DateTimeOffset.UtcNow).ToUnixTimeSeconds() - 1_609_459_200 - ageSeconds), 0, 0), bytes.LongLength);

	private sealed class ManualTimeProvider : TimeProvider
	{
		public DateTimeOffset Now { get; set; } = DateTimeOffset.FromUnixTimeSeconds(DateTimeOffset.UtcNow.ToUnixTimeSeconds());
		public override DateTimeOffset GetUtcNow() => Now;
	}

	private static string Url(DataStoreSegmentReplicationLogEvent segment)
		=> $"http://localhost/api/v1/replication-log/datastore/Cid/default/ab/{segment.SegmentId}";

	private static Mock<HttpMessageHandler> Handler(byte[] bytes, params DataStoreSegmentReplicationLogEvent[] segments)
	{
		Mock<HttpMessageHandler> handler = new();
		handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/Cid/prefixes?namespace={Namespace}")
			.ReturnsResponse(JsonSerializer.Serialize(new DataStoreReplicationPartitions(new List<DataStoreReplicationPartition> { new(new KeyspaceId("default"), "ab") })), "application/json");
		handler.SetupRequest("http://localhost/api/v1/replication-log/datastore/Cid/default/ab/segments")
			.ReturnsResponse(JsonSerializer.Serialize(new DataStoreSegmentReplicationLogEvents(segments.ToList())), "application/json");
		foreach (DataStoreSegmentReplicationLogEvent segment in segments)
		{
			handler.SetupRequest(Url(segment)).ReturnsResponse(bytes, "application/octet-stream");
		}
		return handler;
	}

	private static MeterListener Listen(Meter meter, ConcurrentQueue<Measurement> measurements, ConcurrentDictionary<string, double> gauges)
	{
		MeterListener listener = new();
		listener.InstrumentPublished = (instrument, subscriber) =>
		{
			if (instrument.Meter.Name == meter.Name && (instrument.Name == "datastore-replication.completed" || instrument is ObservableGauge<double>))
			{
				subscriber.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<long>((instrument, value, tags, state) => measurements.Enqueue(new(instrument, value, tags.ToArray())));
		listener.SetMeasurementEventCallback<double>((instrument, value, tags, state) => gauges[instrument.Name] = value);
		listener.Start();
		return listener;
	}

	private static void AssertMeasurements(ConcurrentQueue<Measurement> measurements, int expected)
	{
		Assert.AreEqual(expected, measurements.Count);
		foreach (Measurement measurement in measurements)
		{
			Assert.IsInstanceOfType<Counter<long>>(measurement.Instrument);
			Assert.AreEqual(1L, measurement.Value);
			Dictionary<string, object?> tags = measurement.Tags.ToDictionary(tag => tag.Key, tag => tag.Value);
			Assert.AreEqual(ReplicatorName, tags["replicator"]);
			Assert.AreEqual(Namespace, tags["namespace"]?.ToString());
		}
	}

	private sealed record Measurement(Instrument Instrument, long Value, KeyValuePair<string, object?>[] Tags);
}
