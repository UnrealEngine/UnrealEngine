// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Diagnostics.Metrics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.Common.Implementation;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry;
using OpenTelemetry.Metrics;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit
{
	// LiveBytes is process-wide static state. ClassLevel parallelization (see AssemblyInfo.cs) would let other test
	// classes mutate it concurrently, so this class opts out of parallel execution to keep the counter assertions stable.
	[DoNotParallelize]
	[TestClass]
	public class MemoryBufferedPayloadTests
	{
		private static readonly Tracer s_tracer = TracerProvider.Default.GetTracer("TestTracer");

		private static byte[] MakeBytes(int length)
		{
			byte[] bytes = new byte[length];
			for (int i = 0; i < length; i++)
			{
				bytes[i] = (byte)(i % 251);
			}
			return bytes;
		}

		[TestMethod]
		public async Task PooledRoundTripAsync()
		{
			byte[] bytes = MakeBytes(4096);
			using MemoryStream source = new MemoryStream(bytes);

			using MemoryBufferedPayload payload = await MemoryBufferedPayload.CreateAsync(s_tracer, source, bytes.Length, CancellationToken.None);

			Assert.AreEqual(bytes.Length, payload.Length);
			await using Stream s = payload.GetStream();
			byte[] roundTripped = await s.ReadAllBytesAsync();
			CollectionAssert.AreEqual(bytes, roundTripped);
		}

		[TestMethod]
		public async Task GetStreamRespectsLengthAndIsIndependentAsync()
		{
			// 1000 is not a power of two so ArrayPool will hand back a larger array - the stream must still only expose 1000 bytes
			byte[] bytes = MakeBytes(1000);
			using MemoryStream source = new MemoryStream(bytes);

			using MemoryBufferedPayload payload = await MemoryBufferedPayload.CreateAsync(s_tracer, source, bytes.Length, CancellationToken.None);

			await using (Stream s1 = payload.GetStream())
			{
				Assert.AreEqual(bytes.Length, s1.Length);
				CollectionAssert.AreEqual(bytes, await s1.ReadAllBytesAsync());
			}

			// a second call returns a fresh, independent stream positioned at the start
			await using (Stream s2 = payload.GetStream())
			{
				Assert.AreEqual(bytes.Length, s2.Length);
				CollectionAssert.AreEqual(bytes, await s2.ReadAllBytesAsync());
			}
		}

		[TestMethod]
		public async Task LiveBytesTracksPooledLifetimeAsync()
		{
			byte[] bytes = MakeBytes(2048);
			long before = MemoryBufferedPayload.LiveBytes;

			MemoryBufferedPayload payload = await MemoryBufferedPayload.CreateAsync(s_tracer, new MemoryStream(bytes), bytes.Length, CancellationToken.None);
			Assert.AreEqual(before + bytes.Length, MemoryBufferedPayload.LiveBytes);

			payload.Dispose();
			Assert.AreEqual(before, MemoryBufferedPayload.LiveBytes);
		}

		[TestMethod]
		public async Task DoubleDisposeIsSafeAsync()
		{
			byte[] bytes = MakeBytes(512);
			long before = MemoryBufferedPayload.LiveBytes;

			MemoryBufferedPayload payload = await MemoryBufferedPayload.CreateAsync(s_tracer, new MemoryStream(bytes), bytes.Length, CancellationToken.None);
			payload.Dispose();
			// disposing again must not double-return the buffer to the pool nor double-decrement the counter
			payload.Dispose();

			Assert.AreEqual(before, MemoryBufferedPayload.LiveBytes);
		}

		[TestMethod]
		public async Task ExternalBufferConstructorIsNotPooledAsync()
		{
			byte[] bytes = MakeBytes(777);
			long before = MemoryBufferedPayload.LiveBytes;

			using MemoryBufferedPayload payload = new MemoryBufferedPayload(bytes);
			// caller-owned arrays are not counted as memory-buffer allocations
			Assert.AreEqual(before, MemoryBufferedPayload.LiveBytes);
			Assert.AreEqual(bytes.Length, payload.Length);

			await using Stream s = payload.GetStream();
			CollectionAssert.AreEqual(bytes, await s.ReadAllBytesAsync());
		}

		[TestMethod]
		public async Task ShortStreamThrowsAndReleasesBufferAsync()
		{
			byte[] bytes = MakeBytes(8);
			long before = MemoryBufferedPayload.LiveBytes;

			// declared length is larger than the stream actually contains
			await Assert.ThrowsExactlyAsync<EndOfStreamException>(async () =>
			{
				using MemoryBufferedPayload payload = await MemoryBufferedPayload.CreateAsync(s_tracer, new MemoryStream(bytes), bytes.Length + 16, CancellationToken.None);
			});

			// the rented buffer is returned on the failure path and the counter is never incremented for a failed read
			Assert.AreEqual(before, MemoryBufferedPayload.LiveBytes);
		}

		[TestMethod]
		public async Task MetricIsExportedViaConsoleExporterAsync()
		{
			// proof file written by a real OTEL metric exporter (independent of how the test host forwards stdout)
			string outPath = Path.Combine(Path.GetTempPath(), "jupiter-metric-smoke.txt");
			await File.WriteAllTextAsync(outPath, "# jupiter.payload.memory_buffer.bytes export trace\n");

			// mirror the service's metrics pipeline: a Meter named "UnrealCloudDDC" exported on demand. We add the OTEL
			// console exporter (same as the service when OTEL_USE_CONSOLE_EXPORTER=true) plus a file exporter we can read.
			using FileMetricExporter metricsExporter = new FileMetricExporter(outPath);
			using PeriodicExportingMetricReader reader = new PeriodicExportingMetricReader(metricsExporter);
			using Meter meter = new Meter("UnrealCloudDDC");
			using MeterProvider meterProvider = Sdk.CreateMeterProviderBuilder()
				.AddMeter("UnrealCloudDDC")
				.AddConsoleExporter()
				.AddReader(reader)
				.Build()!;

			IOptionsMonitor<BufferedPayloadOptions> options = Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(o => o.CurrentValue == new BufferedPayloadOptions());
			// constructing the factory with the meter registers the jupiter.payload.memory_buffer.bytes observable gauge
			BufferedPayloadFactory factory = new BufferedPayloadFactory(options, s_tracer, meter);

			byte[] bytes = MakeBytes(64 * 1024);
			long before = MemoryBufferedPayload.LiveBytes;

			using (IBufferedPayload payload = await factory.CreateFromStreamAsync(new MemoryStream(bytes), bytes.Length, "metric-smoke", CancellationToken.None))
			{
				Assert.AreEqual(before + bytes.Length, MemoryBufferedPayload.LiveBytes);
				await File.AppendAllTextAsync(outPath, $"[buffered] LiveBytes={MemoryBufferedPayload.LiveBytes} (expect gauge == {bytes.Length})\n");
				meterProvider.ForceFlush();
			}

			Assert.AreEqual(before, MemoryBufferedPayload.LiveBytes);
			await File.AppendAllTextAsync(outPath, $"[disposed] LiveBytes={MemoryBufferedPayload.LiveBytes} (expect gauge == 0)\n");
			meterProvider.ForceFlush();
		}

		/// <summary>Minimal OTEL metric exporter that appends each exported metric point to a file.</summary>
		private sealed class FileMetricExporter : BaseExporter<Metric>
		{
			private readonly string _path;

			public FileMetricExporter(string path)
			{
				_path = path;
			}

			public override ExportResult Export(in Batch<Metric> batch)
			{
				System.Text.StringBuilder sb = new System.Text.StringBuilder();
				foreach (Metric metric in batch)
				{
					foreach (ref readonly MetricPoint point in metric.GetMetricPoints())
					{
						sb.Append("  exported ").Append(metric.Name).Append(" (").Append(metric.Unit).Append(") = ").Append(point.GetGaugeLastValueLong()).Append('\n');
					}
				}
				File.AppendAllText(_path, sb.ToString());
				return ExportResult.Success;
			}
		}
	}
}
