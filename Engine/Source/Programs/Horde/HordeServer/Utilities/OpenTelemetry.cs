// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Linq;
using EpicGames.Horde.Utilities;
using HordeServer.Server;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Primitives;
using OpenTelemetry.Exporter;
using OpenTelemetry.Logs;
using OpenTelemetry.Metrics;
using OpenTelemetry.Resources;
using OpenTelemetry.Trace;

namespace HordeServer.Utilities;

/// <summary>
/// Helper for configuring OpenTelemetry
/// </summary>
public static class OpenTelemetryHelper
{
	private static ResourceBuilder? s_resourceBuilder;

	/// <summary>
	/// Configure OpenTelemetry in Horde and ASP.NET
	/// </summary>
	/// <param name="services">Service collection for DI</param>
	/// <param name="settings">Current server settings</param>
	public static void Configure(IServiceCollection services, OpenTelemetrySettings settings)
	{
		// Always configure tracers/meters as they are used in the codebase even when OpenTelemetry is not configured
		services.AddSingleton(OpenTelemetryTracers.Horde);
		services.AddSingleton(OpenTelemetryMeters.Horde);

		if (!settings.Enabled)
		{
			return;
		}

		services.AddOpenTelemetry()
			.WithTracing(builder => ConfigureTracing(builder, settings))
			.WithMetrics(builder => ConfigureMetrics(builder, settings));
	}

	/// <summary>
	/// Initializes tracing before hosted services and their Redis consumers are constructed, so reverse DI disposal
	/// keeps Redis instrumentation alive until those consumers finish their shutdown commands, including after failed startup.
	/// </summary>
	/// <param name="services">Host service provider</param>
	internal static void InitializeTracing(IServiceProvider services)
	{
		_ = services.GetService<TracerProvider>();
	}

	private static void ConfigureTracing(TracerProviderBuilder builder, OpenTelemetrySettings settings)
	{
		bool FilterHttpRequests(HttpContext context)
		{
			if (context.Request.Path.Value != null && context.Request.Path.Value.Contains("health/", StringComparison.OrdinalIgnoreCase))
			{
				return false;
			}

			return true;
		}

		void EnrichAspNetRequest(Activity activity, HttpRequest request)
		{
			// The span starts before the forwarded headers middleware runs, so resolve the client's IP behind the load balancer here
			string? forwardedForHeader = request.Headers["X-Forwarded-For"].FirstOrDefault();
			if (!String.IsNullOrEmpty(forwardedForHeader))
			{
				activity.SetTag("client.address", forwardedForHeader.Split(',')[0].Trim());
			}

			// Header sent by the dashboard to indicate how long a user has been inactive for a particular browser page (in seconds)
			if (request.Headers.TryGetValue("X-Horde-LastUserActivity", out StringValues values))
			{
				string? value = values.FirstOrDefault();
				if (!String.IsNullOrEmpty(value) && Int32.TryParse(value, out int lastUserActivity))
				{
					activity.SetTag("horde.last_user_activity", lastUserActivity);
				}
			}
		}

		void EnrichAspNetResponse(Activity activity, HttpResponse response)
		{
			// The request hook above runs before authentication, so user information must be read here
			activity.SetTag("user.id", response.HttpContext.User.GetUserId());
			activity.SetTag("user.name", response.HttpContext.User.GetUser());
		}

		builder
			.AddSource(OpenTelemetryTracers.SourceNames)
			.AddHttpClientInstrumentation()
			.AddAspNetCoreInstrumentation(options =>
			{
				options.Filter = FilterHttpRequests;
				options.EnrichWithHttpRequest = EnrichAspNetRequest;
				options.EnrichWithHttpResponse = EnrichAspNetResponse;
			})
			.AddGrpcClientInstrumentation()
			.AddRedisInstrumentation()
			.ConfigureRedisInstrumentation((sp, instrumentation) =>
			{
				// Connections are created lazily by the pool, so attach each one as it is created
				RedisService redisService = sp.GetRequiredService<RedisService>();
				redisService.ConnectionPool.AddConnectionCallback(connection => instrumentation.AddConnection(connection));
			})
			.SetResourceBuilder(GetResourceBuilder(settings));

		if (settings.EnableConsoleExporter)
		{
			builder.AddConsoleExporter();
		}

		foreach ((string name, OpenTelemetryProtocolExporterSettings exporterSettings) in settings.ProtocolExporters)
		{
			builder.AddOtlpExporter(name, exporter =>
			{
				exporter.Endpoint = exporterSettings.Endpoint!;
				exporter.Protocol = Enum.TryParse(exporterSettings.Protocol, true, out OtlpExportProtocol protocol) ? protocol : OtlpExportProtocol.Grpc;
			});
		}
	}

	/// <summary>
	/// Bucket boundaries for Horde histograms recorded in seconds, from 1ms to 6 hours. The SDK's default buckets are
	/// designed for milliseconds (0, 5, 10, ... 10000), which put almost every sub-second duration in the first bucket.
	/// </summary>
	internal static readonly double[] SecondsHistogramBuckets = [0.001, 0.0025, 0.005, 0.01, 0.025, 0.05, 0.1, 0.25, 0.5, 1.0, 2.5, 5.0, 10.0, 30.0, 60.0, 120.0, 300.0, 600.0, 1800.0, 3600.0, 7200.0, 21600.0];

	/// <summary>
	/// Maximum number of tag sets kept for <see cref="OpenTelemetryMetricNames.LeaseComplete"/> in each process. A counter keeps
	/// every tag set it has seen until the process restarts, and the SDK default of 2000 is too low for job leases: in prod,
	/// about 330 pools run jobs each day, and each has several outcomes and agent versions, more of them during an agent
	/// rollout. Tag sets past the limit are added to one series tagged otel.metric.overflow, without their tags.
	/// </summary>
	internal const int LeaseCompleteCardinalityLimit = 10000;

	/// <summary>
	/// Selects the metric stream configuration for an instrument: histograms on the Horde meter with a unit of seconds
	/// use <see cref="SecondsHistogramBuckets"/>, and the completed lease counter keeps up to
	/// <see cref="LeaseCompleteCardinalityLimit"/> tag sets. Other instruments (including the built-in ASP.NET Core and
	/// HttpClient histograms, which specify their own buckets) keep their default configuration.
	/// </summary>
	internal static MetricStreamConfiguration? GetMetricStreamConfiguration(Instrument instrument)
	{
		if (instrument.Meter.Name != OpenTelemetryMeters.HordeName)
		{
			return null;
		}

		bool isHistogram = instrument.GetType().IsGenericType && instrument.GetType().GetGenericTypeDefinition() == typeof(Histogram<>);
		if (isHistogram && instrument.Unit == "s")
		{
			return new ExplicitBucketHistogramConfiguration { Boundaries = SecondsHistogramBuckets };
		}
		if (instrument.Name == OpenTelemetryMetricNames.LeaseComplete)
		{
			return new MetricStreamConfiguration { CardinalityLimit = LeaseCompleteCardinalityLimit };
		}
		return null;
	}

	/// <summary>
	/// Names of the meters exported: Horde's own meters plus the built-in .NET runtime meter (thread pool, GC, CPU,
	/// lock contention, exceptions)
	/// </summary>
	internal static string[] GetMetricsMeterNames() => [.. OpenTelemetryMeters.MeterNames, OpenTelemetryMeters.RuntimeName];

	private static void ConfigureMetrics(MeterProviderBuilder builder, OpenTelemetrySettings settings)
	{
		builder.AddMeter(GetMetricsMeterNames());
		builder.AddAspNetCoreInstrumentation();
		builder.AddHttpClientInstrumentation();
		builder.AddView(GetMetricStreamConfiguration);
		builder.SetResourceBuilder(GetResourceBuilder(settings));

		if (settings.EnableConsoleExporter)
		{
			builder.AddConsoleExporter();
		}

		foreach ((string name, OpenTelemetryProtocolExporterSettings exporterSettings) in settings.ProtocolExporters)
		{
			builder.AddOtlpExporter(name, exporter =>
			{
				exporter.Endpoint = exporterSettings.Endpoint!;
				exporter.Protocol = Enum.TryParse(exporterSettings.Protocol, true, out OtlpExportProtocol protocol) ? protocol : OtlpExportProtocol.Grpc;
			});
		}
	}

	/// <summary>
	/// Configure .NET logging with OpenTelemetry
	/// </summary>
	/// <param name="builder">Logging builder to modify</param>
	/// <param name="settings">Current server settings</param>
	public static void ConfigureLogging(ILoggingBuilder builder, OpenTelemetrySettings settings)
	{
		if (!settings.Enabled)
		{
			return;
		}

		builder.AddOpenTelemetry(options =>
		{
			options.IncludeScopes = true;
			options.IncludeFormattedMessage = true;
			options.ParseStateValues = true;
			options.SetResourceBuilder(GetResourceBuilder(settings));

			if (settings.EnableConsoleExporter)
			{
				options.AddConsoleExporter();
			}
		});
	}

	private static ResourceBuilder GetResourceBuilder(OpenTelemetrySettings settings)
	{
		if (s_resourceBuilder != null)
		{
			return s_resourceBuilder;
		}

		List<KeyValuePair<string, object>> attributes = settings.Attributes.Select(x => new KeyValuePair<string, object>(x.Key, x.Value)).ToList();
		s_resourceBuilder = ResourceBuilder.CreateDefault()
			.AddService(settings.ServiceName, serviceNamespace: settings.ServiceNamespace, serviceVersion: settings.ServiceVersion)
			.AddAttributes(attributes)
			.AddTelemetrySdk()
			.AddEnvironmentVariableDetector();

		return s_resourceBuilder;
	}
}

/// <summary>
/// Static initialization of all available OpenTelemetry meters
/// </summary>
public static class OpenTelemetryMeters
{
	/// <summary>
	/// Name of default Horde meter
	/// </summary>
	public const string HordeName = "Horde";

	/// <summary>
	/// List of all source names configured in this class.
	/// They are needed at startup when initializing OpenTelemetry
	/// </summary>
	public static string[] MeterNames => new[] { HordeName };

	/// <summary>
	/// Name of the built-in .NET runtime meter (thread pool, GC, CPU, lock contention, exceptions). Not part of
	/// <see cref="MeterNames"/>, which lists Horde's own meters.
	/// </summary>
	public const string RuntimeName = "System.Runtime";

	/// <summary>
	/// Default meter used in Horde
	/// </summary>
	public static readonly Meter Horde = new(HordeName);
}
