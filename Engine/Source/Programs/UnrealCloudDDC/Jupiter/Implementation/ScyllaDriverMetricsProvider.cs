// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/// <summary>
	/// Counters and histograms are cached by metric name for the same reason the gauges are registered once:
	/// the driver asks for an instrument per node, so creating one each time would leave several instruments
	/// sharing a name on the meter, and the OTel SDK is free to drop the duplicates. The node is carried as a
	/// tag on each measurement instead.
	/// </summary>
	private readonly Dictionary<string, Counter<long>> _counters = new();
	private readonly Dictionary<string, Histogram<double>> _histograms = new();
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
				yield return new Measurement<double>(value.Value, NodeTags(NodeFromBucket(provider.Key)));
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

	public IDriverCounter Counter(string bucket, IMetric metric) =>
		new DriverCounter(GetOrCreateCounter(metric.Name), NodeFromBucket(bucket));

	public IDriverMeter Meter(string bucket, IMetric metric) =>
		new DriverMeter(GetOrCreateCounter(metric.Name), NodeFromBucket(bucket));

	public IDriverTimer Timer(string bucket, IMetric metric) =>
		new DriverTimer(GetOrCreateHistogram(metric.Name), NodeFromBucket(bucket));

	private Counter<long> GetOrCreateCounter(string metricName)
	{
		lock (_registrationLock)
		{
			if (!_counters.TryGetValue(metricName, out Counter<long>? counter))
			{
				counter = _meter.CreateCounter<long>(InstrumentName(metricName));
				_counters[metricName] = counter;
			}

			return counter;
		}
	}

	private Histogram<double> GetOrCreateHistogram(string metricName)
	{
		lock (_registrationLock)
		{
			if (!_histograms.TryGetValue(metricName, out Histogram<double>? histogram))
			{
				histogram = _meter.CreateHistogram<double>(InstrumentName(metricName));
				_histograms[metricName] = histogram;
			}

			return histogram;
		}
	}

	private static string InstrumentName(string metricName) => "scylla.driver." + metricName.Replace('-', '_');

	/// <summary>
	/// Node buckets are "&lt;session&gt;.nodes.&lt;address&gt;", session level buckets are just the session name.
	/// Returns null for the latter so that session metrics are not mislabelled with a scylla.node tag holding
	/// the session name.
	/// </summary>
	private static string? NodeFromBucket(string bucket)
	{
		const string NodeSeparator = ".nodes.";
		int index = bucket.IndexOf(NodeSeparator, StringComparison.Ordinal);
		return index == -1 ? null : bucket[(index + NodeSeparator.Length)..];
	}

	private static KeyValuePair<string, object?>[] NodeTags(string? node) =>
		node == null ? Array.Empty<KeyValuePair<string, object?>>() : new[] { new KeyValuePair<string, object?>("scylla.node", node) };

	private sealed class NullDriverMetric : IDriverGauge
	{
		public static readonly NullDriverMetric Instance = new NullDriverMetric();
	}

	private sealed class DriverCounter : IDriverCounter
	{
		private readonly Counter<long> _counter;
		private readonly KeyValuePair<string, object?>[] _tags;

		public DriverCounter(Counter<long> counter, string? node)
		{
			_counter = counter;
			_tags = NodeTags(node);
		}

		public void Increment() => _counter.Add(1, _tags);
		public void Increment(long value) => _counter.Add(value, _tags);
	}

	private sealed class DriverMeter : IDriverMeter
	{
		private readonly Counter<long> _counter;
		private readonly KeyValuePair<string, object?>[] _tags;

		public DriverMeter(Counter<long> counter, string? node)
		{
			_counter = counter;
			_tags = NodeTags(node);
		}

		public void Mark(long amount) => _counter.Add(amount, _tags);
	}

	private sealed class DriverTimer : IDriverTimer
	{
		private readonly Histogram<double> _histogram;
		private readonly KeyValuePair<string, object?>[] _tags;

		public DriverTimer(Histogram<double> histogram, string? node)
		{
			_histogram = histogram;
			_tags = NodeTags(node);
		}

		// The driver reports nanoseconds, the rest of our timings are in milliseconds.
		public void Record(long elapsedNanoseconds) => _histogram.Record(elapsedNanoseconds / 1_000_000.0, _tags);
	}
}
