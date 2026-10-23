// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics.Metrics;
using HordeServer.Utilities;
using Microsoft.VisualStudio.TestTools.UnitTesting;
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
