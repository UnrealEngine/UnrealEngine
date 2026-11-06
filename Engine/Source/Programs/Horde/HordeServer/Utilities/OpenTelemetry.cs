// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Net.Http;
using System.Runtime.CompilerServices;
using EpicGames.Horde.Utilities;
using HordeServer.Server;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Primitives;
using MongoDB.Bson;
using MongoDB.Driver;
using OpenTelemetry.Exporter;
using OpenTelemetry.Logs;
using OpenTelemetry.Metrics;
using OpenTelemetry.Resources;
using OpenTelemetry.Trace;
using Serilog.Core;

namespace HordeServer.Utilities;

/// <summary>
/// Serilog event enricher attaching trace and span ID for Datadog using current System.Diagnostics.Activity
/// </summary>
public class OpenTelemetryDatadogLogEnricher : ILogEventEnricher
{
	/// <inheritdoc />
	public void Enrich(Serilog.Events.LogEvent logEvent, ILogEventPropertyFactory propertyFactory)
	{
		if (Activity.Current != null)
		{
			string stringTraceId = Activity.Current.TraceId.ToString();
			string stringSpanId = Activity.Current.SpanId.ToString();
			string ddTraceId = Convert.ToUInt64(stringTraceId.Substring(16), 16).ToString();
			string ddSpanId = Convert.ToUInt64(stringSpanId, 16).ToString();

			logEvent.AddPropertyIfAbsent(propertyFactory.CreateProperty("dd.trace_id", ddTraceId));
			logEvent.AddPropertyIfAbsent(propertyFactory.CreateProperty("dd.span_id", ddSpanId));
		}
	}
}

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
		void DatadogHttpRequestEnricher(Activity activity, HttpRequestMessage message)
		{
			activity.SetTag("service.name", settings.ServiceName + "-http-client");
			activity.SetTag("operation.name", "http.request");
			string url = $"{message.Method} {message.Headers.Host}{message.RequestUri?.LocalPath}";
			activity.DisplayName = url;
			activity.SetTag("resource.name", url);
		}

		void DatadogAspNetRequestEnricher(Activity activity, HttpRequest request)
		{
			activity.DisplayName = $"{request.Method} {request.Headers.Host}{request.Path}";

			// From https://docs.datadoghq.com/standard-attributes/
			activity.SetTag("service.name", settings.ServiceName);
			activity.SetTag("operation.name", "http.request");

			// Resolve client's IP via headers or actual TCP/IP remote IP
			string? forwardedForHeader = request.HttpContext.Request.Headers["X-Forwarded-For"].FirstOrDefault();
			string? clientIp = String.IsNullOrEmpty(forwardedForHeader)
				? request.HttpContext.Connection.RemoteIpAddress?.ToString()
				: forwardedForHeader;
			activity.SetTag("http.client_ip", clientIp);

			// Header sent by the dashboard to indicate how long a user has been inactive for a particular browser page (in seconds)
			if (request.Headers.TryGetValue("X-Horde-LastUserActivity", out StringValues values))
			{
				string? value = values.FirstOrDefault();
				if (!String.IsNullOrEmpty(value) && Int32.TryParse(value, out int lastUserActivity))
				{
					activity.SetTag("horde.lastUserActivity", lastUserActivity);
				}
			}
		}

		void DatadogAspNetResponseEnricher(Activity activity, HttpResponse response)
		{
			// The request hook above is executed too early in the middleware chain so user related information must be read here
			// HttpContext can only be accessed after the response has been sent. Both of these tags are standard Datadog attributes.
			activity.SetTag("usr.id", response.HttpContext.User.GetUserId());
			activity.SetTag("usr.name", response.HttpContext.User.GetUser());
		}

		bool FilterHttpRequests(HttpContext context)
		{
			if (context.Request.Path.Value != null && context.Request.Path.Value.Contains("health/", StringComparison.OrdinalIgnoreCase))
			{
				return false;
			}

			return true;
		}

		builder
			.AddSource(OpenTelemetryTracers.SourceNames)
			.AddHttpClientInstrumentation(options =>
			{
				if (settings.EnableDatadogCompatibility)
				{
					options.EnrichWithHttpRequestMessage = DatadogHttpRequestEnricher;
				}
			})
			.AddAspNetCoreInstrumentation(options =>
			{
				options.Filter = FilterHttpRequests;

				if (settings.EnableDatadogCompatibility)
				{
					options.EnrichWithHttpRequest = DatadogAspNetRequestEnricher;
					options.EnrichWithHttpResponse = DatadogAspNetResponseEnricher;
				}
			})
			.AddGrpcClientInstrumentation(options =>
			{
				if (settings.EnableDatadogCompatibility)
				{
					options.EnrichWithHttpRequestMessage = DatadogHttpRequestEnricher;
				}
			})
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
/// Extensions to handle Horde specific data types in the OpenTelemetry library
/// </summary>
public static class OpenTelemetrySpanExtensions
{
	/// <summary>
	/// Start a MongoDB-based tracing span
	/// </summary>
	/// <param name="tracer">Current tracer being extended</param>
	/// <param name="spanName">Name of the span</param>
	/// <param name="collection">An optional MongoDB collection, the name will be used as an attribute</param>
	/// <param name="filter">Optional filter to attach to the trace</param>
	/// <param name="update">Optional update to attach to the trace</param>
	/// <param name="document">Document in the parmaeter</param>
	/// <returns>A new telemetry span</returns>
	[MethodImpl(MethodImplOptions.AggressiveInlining)]
	public static TelemetrySpan StartMongoDbSpan<T>(this Tracer tracer, string spanName, IMongoCollection<T>? collection = null, FilterDefinition<T>? filter = null, UpdateDefinition<T>? update = null, T? document = default)
	{
		_ = tracer;

		TelemetrySpan span = OpenTelemetryTracers.MongoDb
			.StartActiveSpan(spanName, parentContext: Tracer.CurrentSpan.Context)
			.SetAttribute("type", "db")
			.SetAttribute("operation.name", spanName)
			.SetAttribute("service.name", OpenTelemetryTracers.MongoDbName);

		if (collection != null)
		{
			span.SetAttribute("collection", collection.CollectionNamespace.CollectionName);
		}
		if (filter != null)
		{
			span.SetAttribute("filter", filter.Render().ToJson());
		}
		if (update != null)
		{
			span.SetAttribute("update", update.Render().ToJson());
		}
		if (document != null)
		{
			span.SetAttribute("document", document.ToJson());
		}

		return span;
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
