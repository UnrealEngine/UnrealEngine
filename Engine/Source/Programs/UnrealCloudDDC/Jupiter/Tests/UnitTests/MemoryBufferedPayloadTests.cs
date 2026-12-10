// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics.Metrics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.Common.Implementation;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit
{
	// The metric tests observe a process-wide Meter named "UnrealCloudDDC" via a MeterListener. ClassLevel
	// parallelization (see AssemblyInfo.cs) would let other test classes emit measurements our listener picks up, so
	// this class opts out of parallel execution to keep the counter assertions stable.
	[DoNotParallelize]
	[TestClass]
	public class MemoryBufferedPayloadTests
	{
		private const string MeterName = "UnrealCloudDDC";
		private const string MetricName = "jupiter.payload.memory_buffer.bytes";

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

			using MemoryBufferedPayload payload = await MemoryBufferedPayload.CreateAsync(s_tracer, source, bytes.Length, null, CancellationToken.None);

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

			using MemoryBufferedPayload payload = await MemoryBufferedPayload.CreateAsync(s_tracer, source, bytes.Length, null, CancellationToken.None);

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
		public async Task ExternalBufferConstructorRoundTripsAsync()
		{
			byte[] bytes = MakeBytes(777);

			// caller-owned arrays use the non-pooled constructor and are not counted by the metric
			using MemoryBufferedPayload payload = new MemoryBufferedPayload(bytes);
			Assert.AreEqual(bytes.Length, payload.Length);

			await using Stream s = payload.GetStream();
			CollectionAssert.AreEqual(bytes, await s.ReadAllBytesAsync());
		}

		[TestMethod]
		public async Task UpDownCounterTracksBufferedBytesViaFactoryAsync()
		{
			using MemoryBufferCounterProbe probe = new MemoryBufferCounterProbe();
			using Meter meter = new Meter(MeterName);

			IOptionsMonitor<BufferedPayloadOptions> options = Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(o => o.CurrentValue == new BufferedPayloadOptions());
			// constructing the factory with the meter registers the jupiter.payload.memory_buffer.bytes UpDownCounter
			BufferedPayloadFactory factory = new BufferedPayloadFactory(options, s_tracer, NullLogger<BufferedPayloadFactory>.Instance, meter);

			byte[] bytes = MakeBytes(64 * 1024);

			MemoryBufferedPayload payload = (MemoryBufferedPayload)await factory.CreateFromStreamAsync(new MemoryStream(bytes), bytes.Length, "metric-smoke", CancellationToken.None);
			// buffering records +length on the UpDownCounter
			Assert.AreEqual(bytes.Length, probe.Net);

			payload.Dispose();
			// disposing records the matching -length, returning the running total to zero
			Assert.AreEqual(0, probe.Net);

			// disposing again must not record a second -length (nor double-return the buffer to the pool)
			payload.Dispose();
			Assert.AreEqual(0, probe.Net);
		}

		[TestMethod]
		public async Task FailedReadDoesNotRecordAsync()
		{
			using MemoryBufferCounterProbe probe = new MemoryBufferCounterProbe();
			using Meter meter = new Meter(MeterName);
			UpDownCounter<long> counter = meter.CreateUpDownCounter<long>(MetricName, "By");

			byte[] bytes = MakeBytes(8);

			// declared length is larger than the stream actually contains
			await Assert.ThrowsExactlyAsync<EndOfStreamException>(async () =>
			{
				using MemoryBufferedPayload payload = await MemoryBufferedPayload.CreateAsync(s_tracer, new MemoryStream(bytes), bytes.Length + 16, counter, CancellationToken.None);
			});

			// the counter is only incremented after a successful read, so a failed read records nothing
			Assert.AreEqual(0, probe.Net);
		}

		/// <summary>Captures the net sum of all measurements recorded to the memory-buffer UpDownCounter.</summary>
		private sealed class MemoryBufferCounterProbe : IDisposable
		{
			private readonly MeterListener _listener;
			private long _net;

			public MemoryBufferCounterProbe()
			{
				_listener = new MeterListener
				{
					InstrumentPublished = (instrument, listener) =>
					{
						if (instrument.Meter.Name == MeterName && instrument.Name == MetricName)
						{
							listener.EnableMeasurementEvents(instrument);
						}
					}
				};
				_listener.SetMeasurementEventCallback<long>((instrument, measurement, tags, state) => Interlocked.Add(ref _net, measurement));
				_listener.Start();
			}

			public long Net => Interlocked.Read(ref _net);

			public void Dispose() => _listener.Dispose();
		}
	}
}
