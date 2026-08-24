// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry;
using OpenTelemetry.Metrics;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit
{
	// Observes the process-wide "DataStore" meter through a MeterListener. ClassLevel parallelization (see
	// AssemblyInfo.cs) would let other classes emit measurements this listener picks up, so opt out of parallel
	// execution to keep the assertions stable - same reasoning as MemoryBufferedPayloadTests.
	[DoNotParallelize]
	[TestClass]
	public class DataStoreOperationMetricsTests
	{
		private const string MeterName = DataStoreTelemetry.Name;
		private const string MetricName = "datastore.operation.duration";

		private static readonly Tracer s_tracer = TracerProvider.Default.GetTracer("TestTracer");

		[TestMethod]
		public void OperationIsRecordedWithTracingDisabled()
		{
			// Nothing subscribes the DataStore trace source here, which is the normal production configuration with
			// OTEL_TRACE_DATASTORE_REQUESTS off. The duration still has to be recorded - that is the whole point of
			// the metric existing separately from the span.
			using DurationProbe probe = new DurationProbe();

			using (s_tracer.BeginDataStoreOperation("datastore.ref_get"))
			{
			}

			IReadOnlyList<(string? Operation, double Value)> measurements = probe.Measurements;
			Assert.AreEqual(1, measurements.Count);
			Assert.AreEqual("datastore.ref_get", measurements[0].Operation);
			Assert.IsTrue(measurements[0].Value >= 0.0, "duration should be a non negative number of milliseconds");
		}

		[TestMethod]
		public void EachOperationIsTaggedWithItsOwnName()
		{
			using DurationProbe probe = new DurationProbe();

			using (s_tracer.BeginDataStoreOperation("datastore.ref_put"))
			{
			}
			using (s_tracer.BeginDataStoreOperation("datastore.blob_exists"))
			{
			}
			using (s_tracer.BeginDataStoreOperation("datastore.ref_put"))
			{
			}

			CollectionAssert.AreEquivalent(
				new[] { "datastore.ref_put", "datastore.blob_exists", "datastore.ref_put" },
				probe.Measurements.Select(m => m.Operation).ToArray());
		}

		[TestMethod]
		public void ChainedSetAttributeStillRecords()
		{
			// The partition call sites chain SetAttribute onto the scope, so the value those calls return has to be a
			// scope that still records on dispose rather than a bare span.
			using DurationProbe probe = new DurationProbe();

			using (s_tracer.BeginDataStoreOperation("datastore.hydrate")
				.SetAttribute("type", "Ref")
				.SetAttribute("prefix", "ab"))
			{
			}

			IReadOnlyList<(string? Operation, double Value)> measurements = probe.Measurements;
			Assert.AreEqual(1, measurements.Count);
			Assert.AreEqual("datastore.hydrate", measurements[0].Operation);
		}

		[TestMethod]
		public async Task DurationCoversAnAwaitedBodyAsync()
		{
			// The recorded duration is only meaningful if the scope outlives the awaited work. A call site that returns an
			// un-awaited Task disposes the scope at method return and books ~0ms instead - that is a real bug this CL had
			// in DeleteBucketAsync - so pin that dispose measures the whole awaited body. Task.Delay only ever overshoots,
			// so the lower bound cannot flake.
			using DurationProbe probe = new DurationProbe();

			using (s_tracer.BeginDataStoreOperation("datastore.ref_drop_bucket"))
			{
				await Task.Delay(50);
			}

			IReadOnlyList<(string? Operation, double Value)> measurements = probe.Measurements;
			Assert.AreEqual(1, measurements.Count);
			Assert.IsTrue(measurements[0].Value >= 25.0, $"expected the awaited delay to be inside the measurement, got {measurements[0].Value}ms");
		}

		[TestMethod]
		public void MeterIsExportedByAProviderConfiguredTheWayBaseStartupDoes()
		{
			// Everything under datastore.* is created from DataStoreTelemetry.Meter, and BaseStartup subscribes it by
			// name alone. If the name and the meter ever drift apart, or the AddMeter call goes back behind the tracing
			// flag, every datastore.* metric silently stops exporting - which is the state this whole change replaced,
			// so pin the wiring rather than trusting it.
			// the provider disposes the reader and the reader the exporter, but both are also scoped here so the
			// analyzer can see it - the second dispose of each is a no-op
			using CollectingExporter exporter = new CollectingExporter();
			using BaseExportingMetricReader reader = new BaseExportingMetricReader(exporter);
			using MeterProvider provider = Sdk.CreateMeterProviderBuilder()
				.AddMeter(DataStoreTelemetry.Name)
				.AddReader(reader)
				.Build();

			using (s_tracer.BeginDataStoreOperation("datastore.ref_get"))
			{
			}

			reader.Collect();

			CollectionAssert.Contains(exporter.MetricNames, MetricName);
		}

		/// <summary>Captures the name of every metric a MeterProvider exports.</summary>
		private sealed class CollectingExporter : BaseExporter<Metric>
		{
			public List<string> MetricNames { get; } = new List<string>();

			public override ExportResult Export(in Batch<Metric> batch)
			{
				foreach (Metric metric in batch)
				{
					MetricNames.Add(metric.Name);
				}

				return ExportResult.Success;
			}
		}

		/// <summary>Captures every measurement recorded to the DataStore operation duration histogram.</summary>
		private sealed class DurationProbe : IDisposable
		{
			private readonly MeterListener _listener;
			private readonly List<(string? Operation, double Value)> _measurements = new List<(string? Operation, double Value)>();

			public DurationProbe()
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
				_listener.SetMeasurementEventCallback<double>((instrument, measurement, tags, state) =>
				{
					string? operation = null;
					foreach (KeyValuePair<string, object?> tag in tags)
					{
						if (tag.Key == DataStoreTelemetry.OperationTagName)
						{
							operation = tag.Value as string;
						}
					}

					lock (_measurements)
					{
						_measurements.Add((operation, measurement));
					}
				});
				_listener.Start();
			}

			public IReadOnlyList<(string? Operation, double Value)> Measurements
			{
				get
				{
					lock (_measurements)
					{
						return _measurements.ToArray();
					}
				}
			}

			public void Dispose() => _listener.Dispose();
		}
	}
}
