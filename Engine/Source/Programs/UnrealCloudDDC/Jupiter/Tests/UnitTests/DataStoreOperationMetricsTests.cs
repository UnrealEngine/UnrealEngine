// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		public void StartupOperationKeepsBeingReportedWhenNothingElseHappens()
		{
			// The whole point of the gauge: a histogram has nothing to say about an operation that ran once at boot, so
			// its series is erased on ingest. The gauge re-reports on every collection, including collections where no
			// operation ran at all, which is what keeps the value alive.
			using GaugeProbe probe = new GaugeProbe();

			using (s_tracer.BeginDataStoreOperation("datastore.startup"))
			{
			}

			probe.Collect();
			double first = probe.ValueFor("datastore.startup");
			Assert.IsTrue(first >= 0.0, "startup should be observable straight after the operation");

			// no further operations - a histogram would report nothing here
			probe.Collect();
			Assert.AreEqual(first, probe.ValueFor("datastore.startup"), "the gauge must keep reporting the same value");
		}

		[TestMethod]
		public async Task StartupGaugeKeepsTheSlowestNotTheLatestAsync()
		{
			// A pod hydrates many partitions at boot; the slowest is the one that held up serving, so a later, faster
			// hydration must not overwrite it.
			using GaugeProbe probe = new GaugeProbe();

			using (s_tracer.BeginDataStoreOperation("datastore.hydrate"))
			{
				await Task.Delay(60);
			}
			probe.Collect();
			double slow = probe.ValueFor("datastore.hydrate");
			Assert.IsTrue(slow >= 30.0, $"expected the slow hydration to be recorded, got {slow}ms");

			using (s_tracer.BeginDataStoreOperation("datastore.hydrate"))
			{
			}
			probe.Collect();
			Assert.AreEqual(slow, probe.ValueFor("datastore.hydrate"), "a faster hydration must not lower the high water mark");
		}

		[TestMethod]
		public void StartupCountAccumulatesAndKeepsBeingReported()
		{
			// This replaces the hydrate rate that used to come from trace.datastore.hydrate.hits. A counter would be
			// diffed away exactly like the duration histogram was, so it is a running total on a gauge instead.
			using CountProbe probe = new CountProbe();

			probe.Collect();
			long before = probe.ValueFor("datastore.reconcileLocalPrefixes");

			using (s_tracer.BeginDataStoreOperation("datastore.reconcileLocalPrefixes"))
			{
			}
			using (s_tracer.BeginDataStoreOperation("datastore.reconcileLocalPrefixes"))
			{
			}

			probe.Collect();
			Assert.AreEqual(before + 2, probe.ValueFor("datastore.reconcileLocalPrefixes"), "both runs should be counted");

			// nothing further happens - the total must still be reported rather than dropping out
			probe.Collect();
			Assert.AreEqual(before + 2, probe.ValueFor("datastore.reconcileLocalPrefixes"), "the total must persist across collections");
		}

		[TestMethod]
		public void RecurringOperationsAreNotPutOnTheStartupGauge()
		{
			// The gauge exists only for operations a histogram cannot carry. Adding the high volume ones would be a
			// permanent extra series each for no benefit, since their histogram series report fine.
			using GaugeProbe probe = new GaugeProbe();

			using (s_tracer.BeginDataStoreOperation("datastore.ref_get"))
			{
			}

			probe.Collect();
			Assert.IsFalse(probe.Observed.ContainsKey("datastore.ref_get"), "ref_get is recurring and must stay histogram only");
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

		/// <summary>Drives the startup duration observable gauge on demand and keeps what it reported.</summary>
		private sealed class GaugeProbe : IDisposable
		{
			private const string GaugeName = "datastore.startup.duration";

			private readonly MeterListener _listener;

			public Dictionary<string, double> Observed { get; } = new Dictionary<string, double>();

			public GaugeProbe()
			{
				_listener = new MeterListener
				{
					InstrumentPublished = (instrument, listener) =>
					{
						if (instrument.Meter.Name == MeterName && instrument.Name == GaugeName)
						{
							listener.EnableMeasurementEvents(instrument);
						}
					}
				};
				_listener.SetMeasurementEventCallback<double>((instrument, measurement, tags, state) =>
				{
					foreach (KeyValuePair<string, object?> tag in tags)
					{
						if (tag.Key == DataStoreTelemetry.OperationTagName && tag.Value is string operation)
						{
							Observed[operation] = measurement;
						}
					}
				});
				_listener.Start();
			}

			/// <summary>Forces the gauge's callback to run, as an export would.</summary>
			public void Collect()
			{
				Observed.Clear();
				_listener.RecordObservableInstruments();
			}

			public double ValueFor(string operation) => Observed.TryGetValue(operation, out double v) ? v : -1.0;

			public void Dispose() => _listener.Dispose();
		}

		/// <summary>Drives the startup count observable gauge on demand and keeps what it reported.</summary>
		private sealed class CountProbe : IDisposable
		{
			private const string GaugeName = "datastore.startup.count";

			private readonly MeterListener _listener;

			public Dictionary<string, long> Observed { get; } = new Dictionary<string, long>();

			public CountProbe()
			{
				_listener = new MeterListener
				{
					InstrumentPublished = (instrument, listener) =>
					{
						if (instrument.Meter.Name == MeterName && instrument.Name == GaugeName)
						{
							listener.EnableMeasurementEvents(instrument);
						}
					}
				};
				_listener.SetMeasurementEventCallback<long>((instrument, measurement, tags, state) =>
				{
					foreach (KeyValuePair<string, object?> tag in tags)
					{
						if (tag.Key == DataStoreTelemetry.OperationTagName && tag.Value is string operation)
						{
							Observed[operation] = measurement;
						}
					}
				});
				_listener.Start();
			}

			public void Collect()
			{
				Observed.Clear();
				_listener.RecordObservableInstruments();
			}

			public long ValueFor(string operation) => Observed.TryGetValue(operation, out long v) ? v : 0L;

			public void Dispose() => _listener.Dispose();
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
