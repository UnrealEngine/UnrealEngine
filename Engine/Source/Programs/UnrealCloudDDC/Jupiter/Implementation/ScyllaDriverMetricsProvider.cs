// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using Cassandra.Metrics;
using Cassandra.Metrics.Abstractions;

namespace Jupiter.Implementation;

/// <summary>
/// Bridges the Cassandra driver's own metrics onto the OpenTelemetry meter Jupiter already exports.
/// The driver reports connection pool depth and in-flight request counts per node, which is otherwise
/// impossible to observe from the outside - see the enabled metric list where this is registered.
/// </summary>
public sealed class ScyllaDriverMetricsProvider : IDriverMetricsProvider
{
	/// <summary>
	/// The driver names each node's bucket "&lt;session&gt;.nodes.&lt;address&gt;". We key the value providers on
	/// (metric, bucket) and expose a single observable instrument per metric, rather than one instrument per
	/// node - an ObservableGauge can never be unregistered, so a per-node instrument would leak every time a
	/// scylla node is replaced. Removing the bucket removes its measurement instead.
	/// </summary>
	private readonly ConcurrentDictionary<string, ConcurrentDictionary<string, Func<double?>>> _valueProviders = new();
	private readonly HashSet<string> _registeredInstruments = new();
	private readonly object _registrationLock = new();
	private readonly Meter _meter;

	public ScyllaDriverMetricsProvider(Meter meter)
	{
		_meter = meter;
	}

	public IDriverGauge Gauge(string bucket, IMetric metric, Func<double?> valueProvider)
	{
		ConcurrentDictionary<string, Func<double?>> providersForMetric =
			_valueProviders.GetOrAdd(metric.Name, _ => new ConcurrentDictionary<string, Func<double?>>());
		providersForMetric[bucket] = valueProvider;

		// Deliberately not GetOrAdd - ConcurrentDictionary can run the factory more than once under
		// contention, and creating the instrument twice would double report every measurement.
		lock (_registrationLock)
		{
			if (_registeredInstruments.Add(metric.Name))
			{
				string metricName = metric.Name;
				_meter.CreateObservableGauge(InstrumentName(metricName), () => Observe(metricName));
			}
		}

		return NullDriverMetric.Instance;
	}

	private IEnumerable<Measurement<double>> Observe(string metricName)
	{
		if (!_valueProviders.TryGetValue(metricName, out ConcurrentDictionary<string, Func<double?>>? providers))
		{
			yield break;
		}

		foreach (KeyValuePair<string, Func<double?>> provider in providers)
		{
			double? value = provider.Value();
			if (value.HasValue)
			{
				yield return new Measurement<double>(value.Value, new KeyValuePair<string, object?>("scylla.node", NodeFromBucket(provider.Key)));
			}
		}
	}

	public void ShutdownMetricsBucket(string bucket)
	{
		foreach (KeyValuePair<string, ConcurrentDictionary<string, Func<double?>>> providersForMetric in _valueProviders)
		{
			providersForMetric.Value.TryRemove(bucket, out _);
		}
	}

	// Only gauges are enabled today, but the driver will call these if more metrics are turned on later, so
	// they have to produce something valid rather than throwing.
	public IDriverCounter Counter(string bucket, IMetric metric) =>
		new DriverCounter(_meter.CreateCounter<long>(InstrumentName(metric.Name)), NodeFromBucket(bucket));

	public IDriverMeter Meter(string bucket, IMetric metric) =>
		new DriverMeter(_meter.CreateCounter<long>(InstrumentName(metric.Name)), NodeFromBucket(bucket));

	public IDriverTimer Timer(string bucket, IMetric metric) =>
		new DriverTimer(_meter.CreateHistogram<double>(InstrumentName(metric.Name)), NodeFromBucket(bucket));

	private static string InstrumentName(string metricName) => "scylla.driver." + metricName.Replace('-', '_');

	private static string NodeFromBucket(string bucket)
	{
		const string NodeSeparator = ".nodes.";
		int index = bucket.IndexOf(NodeSeparator, StringComparison.Ordinal);
		return index == -1 ? bucket : bucket[(index + NodeSeparator.Length)..];
	}

	private sealed class NullDriverMetric : IDriverGauge
	{
		public static readonly NullDriverMetric Instance = new NullDriverMetric();
	}

	private sealed class DriverCounter : IDriverCounter
	{
		private readonly Counter<long> _counter;
		private readonly KeyValuePair<string, object?> _nodeTag;

		public DriverCounter(Counter<long> counter, string node)
		{
			_counter = counter;
			_nodeTag = new KeyValuePair<string, object?>("scylla.node", node);
		}

		public void Increment() => _counter.Add(1, _nodeTag);
		public void Increment(long value) => _counter.Add(value, _nodeTag);
	}

	private sealed class DriverMeter : IDriverMeter
	{
		private readonly Counter<long> _counter;
		private readonly KeyValuePair<string, object?> _nodeTag;

		public DriverMeter(Counter<long> counter, string node)
		{
			_counter = counter;
			_nodeTag = new KeyValuePair<string, object?>("scylla.node", node);
		}

		public void Mark(long amount) => _counter.Add(amount, _nodeTag);
	}

	private sealed class DriverTimer : IDriverTimer
	{
		private readonly Histogram<double> _histogram;
		private readonly KeyValuePair<string, object?> _nodeTag;

		public DriverTimer(Histogram<double> histogram, string node)
		{
			_histogram = histogram;
			_nodeTag = new KeyValuePair<string, object?>("scylla.node", node);
		}

		// The driver reports nanoseconds, the rest of our timings are in milliseconds.
		public void Record(long elapsedNanoseconds) => _histogram.Record(elapsedNanoseconds / 1_000_000.0, _nodeTag);
	}
}
