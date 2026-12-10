// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry;
using OpenTelemetry.Metrics;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class BlockSharedAdmissionTests
{
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(10);

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task PayloadFifoDoesNotExcludeNonblockingMaintenanceAsync(bool fifo)
	{
		Assert.IsFalse(new BlockPayloadPagingSettings().UseFifoAdmission);
		using Fixture fixture = new(fifo);
		const long Megabyte = 1024 * 1024;
		fixture.Settings.BlockPartitions.MaintenanceBytes = 100 * Megabyte;
		fixture.Settings.BlockPartitions.MaintenanceConcurrency = 2;
		IOptionsMonitor<DataStoreSettings> monitor = Mock.Of<IOptionsMonitor<DataStoreSettings>>(o => o.CurrentValue == fixture.Settings);
		using BlockMaintenanceService first = new(monitor, NullLogger<BlockMaintenanceService>.Instance);
		Assert.IsFalse(first.Budget.UseFifoAdmission);
		using BlockMaintenanceBudget.Lease held = first.Budget.TryReserve(75 * Megabyte)!;
		Task<BlockMaintenanceBudget.Lease> construction = first.Budget.ReserveAsync(75 * Megabyte, default).AsTask();
		for (int i = 0; i < 128; i++)
		{
			using BlockMaintenanceBudget.Lease? maintenance = first.Budget.TryReserve(25 * Megabyte);
			Assert.IsNotNull(maintenance, "Fitting maintenance must retain admission opportunities while construction is queued.");
			Assert.IsFalse(construction.IsCompleted);
		}
		held.Dispose();
		using (BlockMaintenanceBudget.Lease lease = await construction.WaitAsync(s_timeout))
		{
			Assert.AreEqual((75 * Megabyte, 0L, 1), first.Budget.Usage);
		}
		Assert.AreEqual((0L, 0L, 0), first.Budget.Usage);
		Assert.AreEqual(0, first.Budget.WaitingOperations);
		fixture.Settings.BlockPartitions.PayloadPaging.UseFifoAdmission = !fifo;
		Assert.IsFalse(first.Budget.UseFifoAdmission);
		using BlockMaintenanceService second = new(monitor, NullLogger<BlockMaintenanceService>.Instance);
		Assert.IsFalse(second.Budget.UseFifoAdmission);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task JoinedReadersAndCanceledWaitsHaveProducerMetricsAsync(bool fifo)
	{
		using Fixture fixture = new(fifo);
		BlockPayloadStorage.PayloadFile file = await fixture.CreateFileAsync();
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.BeforeReadAsync = token => release.Task.WaitAsync(token);
		using CancellationTokenSource joinedCancellation = new(), queuedCancellation = new();
		Task<byte[]> first = fixture.ReadAsync(file, 0);
		Task<byte[]> joined = fixture.ReadAsync(file, 0, joinedCancellation.Token);
		Task<byte[]> queued = fixture.ReadAsync(file, 32, queuedCancellation.Token);
		Task<byte[]> queuedJoined = fixture.ReadAsync(file, 32, queuedCancellation.Token);
		fixture.Observe(1, 1);
		await joinedCancellation.CancelAsync();
		await Assert.ThrowsExactlyAsync<TaskCanceledException>(() => joined);
		Assert.IsFalse(first.IsCompleted);
		await queuedCancellation.CancelAsync();
		await Assert.ThrowsExactlyAsync<TaskCanceledException>(() => queued);
		await Assert.ThrowsExactlyAsync<TaskCanceledException>(() => queuedJoined);
		release.TrySetResult();
		CollectionAssert.AreEqual(fixture.Payload, await first.WaitAsync(s_timeout));
		await fixture.WaitForIdleAsync();
		fixture.Observe(0, 0);
		Assert.AreEqual(2, fixture.Timings.Count(m => m.Name.EndsWith("admission_duration", StringComparison.Ordinal)));
		Assert.AreEqual(1, fixture.Timings.Count(m => m.Outcome == "canceled"));
		Assert.AreEqual(1, fixture.Timings.Count(m => m.Name.EndsWith("io_duration", StringComparison.Ordinal)));
		Assert.AreEqual(4, fixture.Timings.Count(m => m.Name.EndsWith("read_duration", StringComparison.Ordinal)), "The existing duration remains per consumer.");
		Assert.IsTrue(fixture.Timings.All(m => m.Seconds >= 0 && m.Unit == "s"));
		foreach (Histogram<double> histogram in fixture.Histograms)
		{
			Assert.AreEqual("s", histogram.Unit);
			Assert.AreEqual(0.0001, histogram.Advice!.HistogramBucketBoundaries![0]);
			Assert.AreEqual(3600.0, histogram.Advice.HistogramBucketBoundaries[^1]);
		}
		Assert.AreEqual(2, fixture.Histograms.Count);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task AbandonedIoRetainsActiveReservationAsync(bool fifo)
	{
		using Fixture fixture = new(fifo);
		BlockPayloadStorage.PayloadFile file = await fixture.CreateFileAsync();
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.BeforeReadAsync = _ => release.Task; // Deliberately noncooperative I/O.
		using CancellationTokenSource cancellation = new();
		Task<byte[]> abandoned = fixture.ReadAsync(file, 0, cancellation.Token);
		Task<byte[]> next = fixture.ReadAsync(file, 32);
		await cancellation.CancelAsync();
		await Assert.ThrowsExactlyAsync<TaskCanceledException>(() => abandoned);
		fixture.Observe(1, 1);
		Assert.IsFalse(next.IsCompleted);
		file.Retire();
		fixture.Storage.Sweep();
		Assert.IsTrue(File.Exists(file.Path), "The pending producers still retain their retired file.");
		release.TrySetResult();
		CollectionAssert.AreEqual(fixture.Payload, await next.WaitAsync(s_timeout));
		await fixture.WaitForIdleAsync();
		fixture.Observe(0, 0);
		fixture.Storage.Sweep();
		Assert.IsFalse(File.Exists(file.Path));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task SharedConsumerCopiesRetainActiveReservationAsync(bool fifo)
	{
		using Fixture fixture = new(fifo);
		BlockPayloadStorage.PayloadFile file = await fixture.CreateFileAsync();
		TaskCompletionSource releaseIo = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource copying = new(TaskCreationOptions.RunContinuationsAsynchronously);
		using ManualResetEventSlim releaseCopy = new();
		fixture.Storage.BeforeReadAsync = _ => releaseIo.Task;
		int copies = 0;
		fixture.Storage.BeforeSharedReadCopy = () =>
		{
			if (Interlocked.Increment(ref copies) == 1)
			{
				copying.TrySetResult();
				Assert.IsTrue(releaseCopy.Wait(s_timeout));
			}
		};
		Task<byte[]> first = fixture.ReadAsync(file, 0);
		Task<byte[]> joined = fixture.ReadAsync(file, 0);
		releaseIo.TrySetResult();
		Task<byte[]>? queued = null;
		try
		{
			await copying.Task.WaitAsync(s_timeout);
			queued = fixture.ReadAsync(file, 32);
			fixture.Observe(1, 1);
			Assert.IsFalse(queued.IsCompleted);
		}
		finally
		{
			releaseCopy.Set();
			CollectionAssert.AreEqual(fixture.Payload, await first.WaitAsync(s_timeout));
			CollectionAssert.AreEqual(fixture.Payload, await joined.WaitAsync(s_timeout));
			if (queued != null)
			{
				CollectionAssert.AreEqual(fixture.Payload, await queued.WaitAsync(s_timeout));
			}
		}
		await fixture.WaitForIdleAsync();
		fixture.Observe(0, 0);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ReadFailureReleasesReservationAndIsNotAMissAsync(bool fifo)
	{
		using Fixture fixture = new(fifo);
		BlockPayloadStorage.PayloadFile file = await fixture.CreateFileAsync();
		await Assert.ThrowsExactlyAsync<BlockPayloadUnavailableException>(() => fixture.Storage.ReadAsync(file, 0, fixture.Payload.Length,
			new BlockPayloadChecksum(0), false, default).AsTask());
		CollectionAssert.AreEqual(fixture.Payload, await fixture.ReadAsync(file, 32).WaitAsync(s_timeout));
		await fixture.WaitForIdleAsync();
		fixture.Observe(0, 0);
		Assert.AreEqual(1, fixture.Timings.Count(m => m.Name.EndsWith("io_duration", StringComparison.Ordinal) && m.Outcome == "error"));
	}

	[TestMethod]
	public async Task PayloadModeStaysFifoAfterConfigurationChangesAsync()
	{
		using Fixture fixture = new(fifo: true, concurrency: 3, readBytes: 200);
		BlockPayloadStorage.PayloadFile file = await fixture.CreateFileAsync();
		fixture.Settings.BlockPartitions.PayloadPaging.UseFifoAdmission = false;
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Storage.BeforeReadAsync = _ => release.Task;
		Task<byte[]> first = fixture.ReadAsync(file, 0);
		byte[] large = fixture.Payload.Concat(fixture.Payload).ToArray();
		Task<byte[]> second = fixture.Storage.ReadAsync(file, 32, large.Length, BlockPayloadChecksum.Compute(large), false, default).AsTask();
		using CancellationTokenSource cancellation = new();
		Task<byte[]> third = fixture.ReadAsync(file, 64, cancellation.Token);
		fixture.Observe(2, 1); // A smaller arrival fits, but cannot bypass the older large producer.
		await cancellation.CancelAsync();
		await Assert.ThrowsExactlyAsync<TaskCanceledException>(() => third);
		fixture.Observe(1, 1);
		release.TrySetResult();
		CollectionAssert.AreEqual(fixture.Payload, await first.WaitAsync(s_timeout));
		CollectionAssert.AreEqual(large, await second.WaitAsync(s_timeout));
		await fixture.WaitForIdleAsync();
		fixture.Observe(0, 0);
	}

	[TestMethod]
	public async Task ExportedProducerHistogramsUseSecondScaleBoundariesAsync()
	{
		using TimingExporter exporter = new();
		using BaseExportingMetricReader reader = new(exporter);
		using MeterProvider provider = Sdk.CreateMeterProviderBuilder().AddMeter(DataStoreTelemetry.Name).AddReader(reader).Build();
		using Fixture fixture = new(fifo: true);
		BlockPayloadStorage.PayloadFile file = await fixture.CreateFileAsync();
		await fixture.ReadAsync(file, 0);
		Assert.IsTrue(provider.ForceFlush());
		Assert.AreEqual(2, exporter.Boundaries.Count);
		foreach ((string unit, List<double> boundaries) in exporter.Boundaries.Values)
		{
			Assert.AreEqual("s", unit);
			Assert.AreEqual(0.0001, boundaries[0]);
			Assert.AreEqual(3600.0, boundaries[^2]);
			Assert.AreEqual(double.PositiveInfinity, boundaries[^1]);
		}
	}

	private sealed class TimingExporter : BaseExporter<Metric>
	{
		internal Dictionary<string, (string Unit, List<double> Boundaries)> Boundaries { get; } = new();

		public override ExportResult Export(in Batch<Metric> batch)
		{
			foreach (Metric metric in batch)
			{
				if (metric.Name is not ("datastore.block.payload.admission_duration" or "datastore.block.payload.io_duration"))
				{
					continue;
				}
				foreach (ref readonly MetricPoint point in metric.GetMetricPoints())
				{
					List<double> boundaries = new();
					foreach (HistogramBucket bucket in point.GetHistogramBuckets())
					{
						boundaries.Add(bucket.ExplicitBound);
					}
					Boundaries[metric.Name] = (metric.Unit, boundaries);
				}
			}
			return ExportResult.Success;
		}
	}

	private sealed class Fixture : IDisposable
	{
		private readonly string _root = Path.Combine(Path.GetTempPath(), "jupiter-shared-admission", Guid.NewGuid().ToString("N"));
		private readonly List<BlockPayloadStorage.PayloadFile> _files = new();
		private readonly MeterListener _listener = new();
		private readonly ConcurrentDictionary<string, long> _gauges = new();
		internal DataStoreSettings Settings { get; }
		internal BlockPayloadStorage Storage { get; }
		internal byte[] Payload { get; } = Enumerable.Range(0, 32).Select(i => (byte)i).ToArray();
		internal ConcurrentQueue<(string Name, string? Unit, string? Outcome, double Seconds)> Timings { get; } = new();
		internal List<Histogram<double>> Histograms { get; } = new();

		internal Fixture(bool fifo, int concurrency = 1, long readBytes = 64L * 1024 * 1024)
		{
			_listener.InstrumentPublished = (instrument, listener) =>
			{
				if (instrument.Name.StartsWith("datastore.block.payload.", StringComparison.Ordinal))
				{
					listener.EnableMeasurementEvents(instrument);
					if (instrument is Histogram<double> histogram && !instrument.Name.EndsWith("read_duration", StringComparison.Ordinal))
					{
						Histograms.Add(histogram);
					}
				}
			};
			_listener.SetMeasurementEventCallback<double>((instrument, value, tags, _) =>
			{
				string? outcome = null;
				foreach (KeyValuePair<string, object?> tag in tags)
				{
					Assert.AreEqual("outcome", tag.Key);
					outcome = (string?)tag.Value;
				}
				Timings.Enqueue((instrument.Name, instrument.Unit, outcome, value));
			});
			_listener.SetMeasurementEventCallback<int>((instrument, value, _, _) => _gauges[instrument.Name] = value);
			_listener.Start();
			Settings = new()
			{
				BlockPartitions = new()
				{
					Enabled = true,
					PayloadPaging = new() { Enabled = true, UseFifoAdmission = fifo, RootDir = _root, MaxResidentBytes = 0, MaxConcurrentReads = concurrency, MaxReadBytes = readBytes },
				},
			};
			BufferedPayloadOptions buffers = new() { FilesystemTempPayloadRoot = _root + "-spools" };
			Storage = new(Mock.Of<IOptionsMonitor<DataStoreSettings>>(o => o.CurrentValue == Settings),
				Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(o => o.CurrentValue == buffers), NullLogger<BlockPayloadStorage>.Instance);
		}

		internal async Task<BlockPayloadStorage.PayloadFile> CreateFileAsync()
		{
			await using BlockPayloadStorage.Writer writer = await Storage.CreateAsync(Payload.Length * 3, default);
			for (int i = 0; i < 3; i++)
			{
				await writer.Stream.WriteAsync(Payload);
			}
			BlockPayloadStorage.PayloadFile file = await writer.CompleteAsync(default);
			_files.Add(file);
			return file;
		}

		internal Task<byte[]> ReadAsync(BlockPayloadStorage.PayloadFile file, int offset, CancellationToken token = default) =>
			Storage.ReadAsync(file, offset, Payload.Length, BlockPayloadChecksum.Compute(Payload), false, token).AsTask();

		internal void Observe(int pending, int active)
		{
			_listener.RecordObservableInstruments();
			Assert.AreEqual((long)pending, _gauges["datastore.block.payload.pending_reservations"]);
			Assert.AreEqual((long)active, _gauges["datastore.block.payload.active_reservations"]);
		}

		internal async Task WaitForIdleAsync()
		{
			using CancellationTokenSource timeout = new(s_timeout);
			while (Storage.ReadStatistics != (0, 0, 0L))
			{
				await Task.Delay(1, timeout.Token);
			}
		}

		public void Dispose()
		{
			foreach (BlockPayloadStorage.PayloadFile file in _files)
			{
				file.Retire();
			}
			Storage.Sweep();
			Storage.Dispose();
			_listener.Dispose();
			Directory.Delete(_root, true);
		}
	}
}
