// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Diagnostics.Metrics;
using HordeServer.Utilities;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry;
using OpenTelemetry.Metrics;

namespace HordeServer.Tests.Server;

[TestClass]
public class OpenTelemetryMetricsConfigTests
{
	[TestMethod]
	public void SecondsHistogramsOnHordeMeterUseSecondsBuckets()
	{
		using Meter hordeMeter = new Meter(OpenTelemetryMeters.HordeName);
		using Meter otherMeter = new Meter("Microsoft.AspNetCore.Hosting");

		// Horde histograms in seconds get the seconds-scale buckets
		ExplicitBucketHistogramConfiguration? config = OpenTelemetryHelper.GetMetricStreamConfiguration(hordeMeter.CreateHistogram<double>("test.duration", unit: "s")) as ExplicitBucketHistogramConfiguration;
		Assert.IsNotNull(config);
		CollectionAssert.AreEqual(OpenTelemetryHelper.SecondsHistogramBuckets, config.Boundaries);

		// Histograms in other units, other instrument types and other meters (which specify their own buckets) are left alone
		Assert.IsNull(OpenTelemetryHelper.GetMetricStreamConfiguration(hordeMeter.CreateHistogram<double>("test.duration_ms", unit: "ms")));
		Assert.IsNull(OpenTelemetryHelper.GetMetricStreamConfiguration(hordeMeter.CreateCounter<long>("test.count", unit: "s")));
		Assert.IsNull(OpenTelemetryHelper.GetMetricStreamConfiguration(otherMeter.CreateHistogram<double>("http.server.request.duration", unit: "s")));
	}

	[TestMethod]
	public void LeaseCompleteCounterKeepsMoreTagSets()
	{
		using Meter hordeMeter = new Meter(OpenTelemetryMeters.HordeName);
		using Meter otherMeter = new Meter("Other");

		MetricStreamConfiguration? config = OpenTelemetryHelper.GetMetricStreamConfiguration(hordeMeter.CreateCounter<long>(OpenTelemetryMetricNames.LeaseComplete));
		Assert.IsNotNull(config);
		Assert.AreEqual(OpenTelemetryHelper.LeaseCompleteCardinalityLimit, config.CardinalityLimit);

		// The same name on another meter keeps the default configuration
		Assert.IsNull(OpenTelemetryHelper.GetMetricStreamConfiguration(otherMeter.CreateCounter<long>(OpenTelemetryMetricNames.LeaseComplete)));
	}

	[TestMethod]
	public void LeaseCompleteCounterExportsTagSetsPastTheDefaultLimit()
	{
		// More tag sets than the SDK default limit of 2000, past which they would be added to one overflow series
		const int NumTagSets = 2500;

		using Meter hordeMeter = new Meter(OpenTelemetryMeters.HordeName);
		Counter<long> counter = hordeMeter.CreateCounter<long>(OpenTelemetryMetricNames.LeaseComplete);

		using CountingExporter exporter = new CountingExporter(OpenTelemetryMetricNames.LeaseComplete);
		using BaseExportingMetricReader reader = new BaseExportingMetricReader(exporter);
		using MeterProvider provider = Sdk.CreateMeterProviderBuilder()
			.AddMeter(OpenTelemetryMeters.HordeName)
			.AddView(OpenTelemetryHelper.GetMetricStreamConfiguration)
			.AddReader(reader)
			.Build();

		for (int idx = 0; idx < NumTagSets; idx++)
		{
			counter.Add(1, new KeyValuePair<string, object?>("version", $"1.0.{idx}"));
		}
		reader.Collect();

		Assert.AreEqual(NumTagSets, exporter.NumPoints);
		Assert.AreEqual(0, exporter.NumOverflowPoints);
	}

	sealed class CountingExporter : BaseExporter<Metric>
	{
		readonly string _metricName;

		public int NumPoints { get; private set; }
		public int NumOverflowPoints { get; private set; }

		public CountingExporter(string metricName)
			=> _metricName = metricName;

		public override ExportResult Export(in Batch<Metric> batch)
		{
			foreach (Metric metric in batch)
			{
				if (metric.Name == _metricName)
				{
					foreach (ref readonly MetricPoint point in metric.GetMetricPoints())
					{
						NumPoints++;
						foreach (KeyValuePair<string, object?> tag in point.Tags)
						{
							if (tag.Key == "otel.metric.overflow")
							{
								NumOverflowPoints++;
							}
						}
					}
				}
			}
			return ExportResult.Success;
		}
	}

	[TestMethod]
	public void RuntimeMeterIsExported()
	{
		string[] meterNames = OpenTelemetryHelper.GetMetricsMeterNames();
		CollectionAssert.Contains(meterNames, OpenTelemetryMeters.HordeName);
		CollectionAssert.Contains(meterNames, "System.Runtime");
		CollectionAssert.DoesNotContain(OpenTelemetryMeters.MeterNames, OpenTelemetryMeters.RuntimeName);
	}

	[TestMethod]
	public void RuntimeInstrumentsKeepDefaultConfiguration()
	{
		using Meter runtimeMeter = new Meter(OpenTelemetryMeters.RuntimeName);
		Assert.IsNull(OpenTelemetryHelper.GetMetricStreamConfiguration(runtimeMeter.CreateHistogram<double>("dotnet.gc.pause.time", unit: "s")));
		Assert.IsNull(OpenTelemetryHelper.GetMetricStreamConfiguration(runtimeMeter.CreateCounter<long>("dotnet.thread_pool.work_item.count")));
	}
}
