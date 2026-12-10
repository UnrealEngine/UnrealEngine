// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using Moq.Contrib.HttpClient;

namespace Jupiter.FunctionalTests.Replication;

[TestClass]
[DoNotParallelize]
public class DataStoreReplicationMetricsTests : FunctionalTestBase
{
	private const string MergeRecords = "datastore-replication.merge.records";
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
			["DataStore:RefMergeWritesEnabled"] = "true",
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
		Assert.AreEqual(0, gauges[Coverage], "A failed segment leaves the prefix incompletely examined.");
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

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge)]
	[DataRow(DataStoreReplicationMode.Seed)]
	public async Task CountsRecordOutcomesOnlyForMergeModeAsync(DataStoreReplicationMode mode)
	{
		using Meter meter = new(nameof(DataStoreReplicationMetricsTests));
		ConcurrentQueue<Measurement> measurements = new();
		using MeterListener listener = Listen(meter, measurements, new(), MergeRecords);
		byte[] bytes = CidSegment(malformed: false);
		DataStoreSegmentReplicationLogEvent segment = Segment(bytes, 180);
		Mock<HttpMessageHandler> handler = Handler(bytes, segment);
		using DataStoreReplicator replicator = CreateReplicator(handler, mode, meter);
		Assert.IsTrue(await replicator.TriggerNewReplicationsAsync());
		Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
		if (mode == DataStoreReplicationMode.Seed)
		{
			Assert.HasCount(0, measurements);
		}
		else
		{
			AssertMergeMeasurements(measurements, TableType.Cid, "inserted", "noop");
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CompletesMergeAndReceiptWhenMetricListenerThrowsAsync(bool cancellationException)
	{
		using Meter meter = new(nameof(DataStoreReplicationMetricsTests));
		ConcurrentQueue<Measurement> measurements = new();
		using MeterListener listener = Listen(meter, measurements, new(), MergeRecords);
		listener.SetMeasurementEventCallback<long>((instrument, value, tags, state) =>
		{
			measurements.Enqueue(new(instrument, value, tags.ToArray()));
			throw cancellationException ? new OperationCanceledException("Metric listener failed.") : new InvalidOperationException("Metric listener failed.");
		});
		byte[] bytes = CidSegment(malformed: false);
		DataStoreSegmentReplicationLogEvent segment = Segment(bytes, 180);
		Mock<HttpMessageHandler> handler = Handler(bytes, segment);
		using DataStoreReplicator replicator = CreateReplicator(handler, DataStoreReplicationMode.Merge, meter);

		Assert.IsTrue(await replicator.TriggerNewReplicationsAsync());
		AssertMergeMeasurements(measurements, TableType.Cid, "inserted", "noop");
		Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
		AssertMergeMeasurements(measurements, TableType.Cid, "inserted", "noop");
		handler.VerifyRequest(Url(segment), Times.Once());
	}

	[TestMethod]
	public async Task ReportsRecordsBeforeALaterRecordFailsAsync()
	{
		using Meter meter = new(nameof(DataStoreReplicationMetricsTests));
		ConcurrentQueue<Measurement> measurements = new();
		using MeterListener listener = Listen(meter, measurements, new(), MergeRecords);
		byte[] bytes = CidSegment(malformed: true);
		DataStoreSegmentReplicationLogEvent segment = Segment(bytes, 180);
		Mock<HttpMessageHandler> handler = Handler(bytes, segment);
		using DataStoreReplicator replicator = CreateReplicator(handler, DataStoreReplicationMode.Merge, meter);
		Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
		AssertMergeMeasurements(measurements, TableType.Cid, "inserted");
		Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
		AssertMergeMeasurements(measurements, TableType.Cid, "inserted", "noop");
	}

	[TestMethod]
	public async Task CountsRefInsertionUpdateAndNoOpAsync()
	{
		using Meter meter = new(nameof(DataStoreReplicationMetricsTests));
		ConcurrentQueue<Measurement> measurements = new();
		using MeterListener listener = Listen(meter, measurements, new(), MergeRecords);
		DataStoreRefRecord original = new(BlobId.FromBlob(new byte[] { 1 }), new byte[] { 1 })
		{
			Metadata = new(CbObjectId.Parse("000000000000000000000001"), DateTime.UtcNow.Ticks, false, false),
		};
		DataStoreRefRecord updated = original with { Metadata = original.Metadata with { IsFinalized = true } };
		byte[] bytes = RecordSegment(DataStoreRefRecord.Serialize(original), DataStoreRefRecord.Serialize(updated), DataStoreRefRecord.Serialize(updated));
		DataStoreSegmentReplicationLogEvent segment = Segment(bytes, 180);
		segment.Type = TableType.Ref;
		segment.Keyspace = new KeyspaceId(Namespace);
		Mock<HttpMessageHandler> handler = Handler(bytes, segment);
		using DataStoreReplicator replicator = CreateReplicator(handler, DataStoreReplicationMode.Merge, meter, tableType: TableType.Ref);
		Assert.IsTrue(await replicator.TriggerNewReplicationsAsync());
		AssertMergeMeasurements(measurements, TableType.Ref, "inserted", "updated", "noop");
	}

	private static byte[] CidSegment(bool malformed)
	{
		byte[] payload = DataStoreCidRecord.Serialize(new(BlobId.FromBlob(new byte[] { 1 })));
		return RecordSegment(payload, malformed ? new byte[1] : payload);
	}

	private static byte[] RecordSegment(params byte[][] records)
	{
		using MemoryStream stream = new();
		new CbObjectStreamHeader().WriteToStream(stream);
		using BinaryWriter writer = new(stream);
		foreach (byte[] record in records)
		{
			writer.Write(new byte[20]);
			writer.Write(record.Length);
			writer.Write(record);
		}
		return stream.ToArray();
	}

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge)]
	[DataRow(DataStoreReplicationMode.Seed)]
	public async Task ServiceImportsSecondRefSegmentBeforeCidPassEndsAsync(DataStoreReplicationMode mode)
	{
		using Meter meter = new(nameof(ServiceImportsSecondRefSegmentBeforeCidPassEndsAsync));
		TaskCompletionSource firstRef = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource secondRef = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource cidEntered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource releaseCid = new(TaskCreationOptions.RunContinuationsAsynchronously);
		int completions = 0;
		using MeterListener listener = new();
		listener.InstrumentPublished = (instrument, subscriber) =>
		{
			if (instrument.Meter.Name == meter.Name && instrument.Name == "datastore-replication.completed")
			{
				subscriber.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<long>((instrument, count, tags, state) =>
		{
			if (Interlocked.Increment(ref completions) == 1)
			{
				firstRef.TrySetResult();
			}
			else
			{
				secondRef.TrySetResult();
			}
		});
		listener.Start();
		byte[] bytes = DataStoreSegmentTestData.CreateEmptySegmentBytes();
		DataStoreSegmentReplicationLogEvent cid = Segment(bytes, 120);
		Mock<HttpMessageHandler> handler = Handler(bytes, cid);
		handler.SetupRequest(Url(cid)).Returns(async (HttpRequestMessage request, CancellationToken token) =>
		{
			cidEntered.TrySetResult();
			await releaseCid.Task.WaitAsync(token);
			return new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(bytes) };
		});
		KeyspaceId keyspace = new(Namespace);
		byte[] refBytes = RefSegmentBytes(1);
		DataStoreSegmentReplicationLogEvent current = new(keyspace, TableType.Ref, "ab", DataStoreSegmentId.NewId(), refBytes.Length);
		handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/Ref/prefixes?namespace={Namespace}")
			.ReturnsResponse(JsonSerializer.Serialize(new DataStoreReplicationPartitions(new() { new(keyspace, "ab") })), "application/json");
		handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/Ref/{keyspace}/ab/segments")
			.Returns(() => Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = new StringContent(JsonSerializer.Serialize(new DataStoreSegmentReplicationLogEvents(new() { current }))) }));
		handler.SetupRequest(Url(current)).ReturnsResponse(refBytes, "application/octet-stream");
		using DataStoreReplicator owner = ActivatorUtilities.CreateInstance<DataStoreReplicator>(_host!.Services,
			new ReplicatorSettings { Version = ReplicatorVersion.DataStore, NamespaceToReplicate = Namespace, ReplicatorName = ReplicatorName,
				ConnectionString = "http://localhost", DataStoreReplicationMode = mode, DataStoreTableTypes = new[] { "Ref", "Cid" }, MaxParallelReplications = 2 },
			new ClusterSettings(), handler.CreateClientFactory(), meter);
		await using ReplicationService service = new(
			Mock.Of<IOptionsMonitor<ReplicationSettings>>(options => options.CurrentValue == new ReplicationSettings { Enabled = true }),
			Mock.Of<IOptionsMonitor<ClusterSettings>>(options => options.CurrentValue == new ClusterSettings()), _host.Services,
			Mock.Of<ILeaderElection>(leader => leader.IsThisInstanceLeader()), NullLogger<ReplicationService>.Instance);
		service.State.Replicators.Add(owner);
		try
		{
			await service.OnPollAsync(service.State, default);
			await Task.WhenAll(cidEntered.Task, firstRef.Task).WaitAsync(s_timeout);
			refBytes = RefSegmentBytes(2);
			current = new(keyspace, TableType.Ref, "ab", DataStoreSegmentId.NewId(), refBytes.Length);
			handler.SetupRequest(Url(current)).ReturnsResponse(refBytes, "application/octet-stream");
			// Completion telemetry precedes the pass returning. Poll until its next eligible pass without sleeping.
			using CancellationTokenSource deadline = new(TimeSpan.FromSeconds(5));
			while (!secondRef.Task.IsCompleted)
			{
				deadline.Token.ThrowIfCancellationRequested();
				await service.OnPollAsync(service.State, default);
				await Task.Yield();
			}
			Assert.IsFalse(releaseCid.Task.IsCompleted, "A second Ref import must finish while CID remains blocked.");
			if (mode == DataStoreReplicationMode.Merge)
			{
				DataStorePartitionValue? value = await _host.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreRefRecord>()
					.ReadWithoutRefreshAsync(keyspace, "ab", DataStoreRefRecord.GetPartitionKey(RefId.FromName("progress")), default);
				Assert.IsTrue(value.HasValue);
				value.Value.AsObject(out DataStoreRefRecord record);
				Assert.AreEqual((byte)2, record.Metadata.MutationId.ToByteArray()[^1]);
			}
		}
		finally
		{
			releaseCid.TrySetResult();
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	private static byte[] RefSegmentBytes(byte version)
	{
		byte[] mutation = new byte[12];
		mutation[^1] = version;
		byte[] blob = CbObject.Empty.GetView().ToArray();
		DataStoreRefRecord record = new(BlobId.FromBlob(blob), blob) { Metadata = new(new CbObjectId(mutation), DateTime.UtcNow.Ticks, false, true) };
		return DataStoreSegmentTestData.CreateRecordSegmentBytes(DataStoreRefRecord.GetPartitionKey(RefId.FromName("progress")), DataStoreRefRecord.Serialize(record));
	}

	[TestMethod]
	public async Task StopClearsAnAdmittedPassBeforeItsWorkerStartsAsync()
	{
		using Meter meter = new(nameof(StopClearsAnAdmittedPassBeforeItsWorkerStartsAsync));
		ConcurrentQueue<Measurement> measurements = new();
		ConcurrentDictionary<string, double> gauges = new();
		using MeterListener listener = Listen(meter, measurements, gauges);
		byte[] bytes = DataStoreSegmentTestData.CreateEmptySegmentBytes();
		Mock<HttpMessageHandler> handler = Handler(bytes, Segment(bytes, 120));
		GatedClock clock = new();
		using DataStoreReplicator owner = CreateReplicator(handler, DataStoreReplicationMode.Merge, meter, clock);
		Task<bool> run = owner.TriggerNewReplicationsAsync();
		Task stop = Task.CompletedTask;
		try
		{
			await clock.Entered.Task.WaitAsync(s_timeout);
			listener.RecordObservableInstruments();
			Assert.IsTrue(gauges.TryGetValue("datastore-replication.pass.running", out double running));
			Assert.AreEqual(1, running);
			stop = owner.StopReplicatingAsync();
			gauges.Clear();
			listener.RecordObservableInstruments();
			Assert.IsEmpty(gauges);
			clock.Release.SetResult();
			await Assert.ThrowsAsync<OperationCanceledException>(() => run.WaitAsync(s_timeout));
			await stop.WaitAsync(s_timeout);
			listener.RecordObservableInstruments();
			Assert.IsEmpty(gauges);
		}
		finally
		{
			clock.Release.TrySetResult();
			await stop.WaitAsync(s_timeout);
		}
	}

	private sealed class GatedClock : TimeProvider
	{
		public TaskCompletionSource Entered { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		public TaskCompletionSource Release { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		public override long GetTimestamp()
		{
			Entered.TrySetResult();
			Release.Task.GetAwaiter().GetResult();
			return base.GetTimestamp();
		}
	}

	private static void AssertMergeMeasurements(ConcurrentQueue<Measurement> measurements, TableType tableType, params string[] outcomes)
	{
		AssertMeasurements(measurements, outcomes.Length);
		int index = 0;
		foreach (Measurement measurement in measurements)
		{
			Assert.AreEqual(MergeRecords, measurement.Instrument.Name);
			Assert.AreEqual("{record}", measurement.Instrument.Unit);
			Dictionary<string, object?> tags = measurement.Tags.ToDictionary(tag => tag.Key, tag => tag.Value);
			Assert.HasCount(5, tags);
			Assert.AreEqual(tableType.ToString(), tags["datastore.table_type"]);
			Assert.AreEqual(tableType == TableType.Ref ? Namespace : "default", tags["keyspace"]);
			Assert.AreEqual(outcomes[index++], tags["outcome"]);
		}
	}

	private DataStoreReplicator CreateReplicator(Mock<HttpMessageHandler> handler, DataStoreReplicationMode mode, Meter meter, TimeProvider? clock = null, TimeSpan? maxSegmentAge = null, TableType tableType = TableType.Cid)
	{
		ReplicatorSettings settings = new()
		{
			ConnectionString = "http://localhost",
			NamespaceToReplicate = Namespace,
			ReplicatorName = ReplicatorName,
			Version = ReplicatorVersion.DataStore,
			DataStoreReplicationMode = mode,
			DataStoreTableTypes = new[] { tableType.ToString() },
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
		=> $"http://localhost/api/v1/replication-log/datastore/{segment.Type}/{segment.Keyspace}/{segment.Prefix}/{segment.SegmentId}";

	private static Mock<HttpMessageHandler> Handler(byte[] bytes, params DataStoreSegmentReplicationLogEvent[] segments)
	{
		Mock<HttpMessageHandler> handler = new();
		handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{segments[0].Type}/prefixes?namespace={Namespace}")
			.ReturnsResponse(JsonSerializer.Serialize(new DataStoreReplicationPartitions(new List<DataStoreReplicationPartition> { new(segments[0].Keyspace, segments[0].Prefix) })), "application/json");
		handler.SetupRequest($"http://localhost/api/v1/replication-log/datastore/{segments[0].Type}/{segments[0].Keyspace}/{segments[0].Prefix}/segments")
			.ReturnsResponse(JsonSerializer.Serialize(new DataStoreSegmentReplicationLogEvents(segments.ToList())), "application/json");
		foreach (DataStoreSegmentReplicationLogEvent segment in segments)
		{
			handler.SetupRequest(Url(segment)).ReturnsResponse(bytes, "application/octet-stream");
		}
		return handler;
	}

	private static MeterListener Listen(Meter meter, ConcurrentQueue<Measurement> measurements, ConcurrentDictionary<string, double> gauges, string counter = "datastore-replication.completed")
	{
		MeterListener listener = new();
		listener.InstrumentPublished = (instrument, subscriber) =>
		{
			if (instrument.Meter.Name == meter.Name && (instrument.Name == counter || instrument is ObservableGauge<double>))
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
