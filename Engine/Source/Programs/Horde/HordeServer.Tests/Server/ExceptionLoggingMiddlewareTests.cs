// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Reflection;
using System.Threading.Tasks;
using HordeServer.Server;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Mvc.ApplicationParts;
using Microsoft.AspNetCore.Mvc.Controllers;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using MongoDB.Driver;
using MongoDB.Driver.Core.Clusters;
using MongoDB.Driver.Core.Connections;
using MongoDB.Driver.Core.Servers;

#pragma warning disable CA2234 // Pass system uri objects instead of strings

namespace HordeServer.Tests.Server;

[TestClass]
public class ExceptionLoggingMiddlewareTests
{
	const string ExceptionHandlerCategory = "Microsoft.AspNetCore.Diagnostics.ExceptionHandlerMiddleware";
	const string RequestDurationMetric = "http.server.request.duration";

	sealed class CaptureLoggerProvider : ILoggerProvider
	{
		readonly object _lockObject = new object();
		readonly List<(string Category, LogLevel Level, string Message)> _entries = new();

		public ILogger CreateLogger(string categoryName) => new CaptureLogger(this, categoryName);

		public void Dispose()
		{
		}

		public (string Category, LogLevel Level, string Message)[] GetEntries(LogLevel minLevel)
		{
			lock (_lockObject)
			{
				return _entries.Where(x => x.Level >= minLevel).ToArray();
			}
		}

		void Add(string category, LogLevel level, string message)
		{
			lock (_lockObject)
			{
				_entries.Add((category, level, message));
			}
		}

		sealed class CaptureLogger(CaptureLoggerProvider provider, string category) : ILogger
		{
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				provider.Add(category, logLevel, formatter(state, exception));
			}
		}
	}

	// Registers ExceptionController only, rather than every controller in the server assembly
	sealed class ExceptionControllerFeatureProvider : IApplicationFeatureProvider<ControllerFeature>
	{
		public void PopulateFeature(IEnumerable<ApplicationPart> parts, ControllerFeature feature) => feature.Controllers.Add(typeof(ExceptionController).GetTypeInfo());
	}

	static string Describe((string Category, LogLevel Level, string Message)[] entries)
		=> String.Join("\n", entries.Select(x => $"{x.Category} ({x.Level}): {x.Message}"));

	[TestMethod]
	public async Task UnhandledExceptionIsLoggedOnceAsync()
	{
		using CaptureLoggerProvider loggerProvider = new CaptureLoggerProvider();
		using IHost host = await StartHostAsync(loggerProvider, useLoggingMiddleware: true, new InvalidOperationException("Test exception"));

		using HttpResponseMessage response = await host.GetTestClient().GetAsync("/api/v1/fail");
		Assert.AreEqual(HttpStatusCode.InternalServerError, response.StatusCode);

		(string Category, LogLevel Level, string Message)[] entries = loggerProvider.GetEntries(LogLevel.Warning);
		Assert.AreEqual(1, entries.Length, Describe(entries));
		Assert.AreEqual(typeof(ExceptionLoggingMiddleware).FullName, entries[0].Category);
		Assert.AreEqual(LogLevel.Error, entries[0].Level);
		StringAssert.Contains(entries[0].Message, "/api/v1/fail", StringComparison.Ordinal);
	}

	[TestMethod]
	public async Task DatabaseTimeLimitIsLoggedOnceAsWarningAsync()
	{
		ConnectionId connectionId = new ConnectionId(new ServerId(new ClusterId(1), new DnsEndPoint("localhost", 27017)));

		using CaptureLoggerProvider loggerProvider = new CaptureLoggerProvider();
		using IHost host = await StartHostAsync(loggerProvider, useLoggingMiddleware: true, new MongoExecutionTimeoutException(connectionId, "operation exceeded time limit"));

		using HttpResponseMessage response = await host.GetTestClient().GetAsync("/api/v1/fail");
		Assert.AreEqual(HttpStatusCode.GatewayTimeout, response.StatusCode);

		(string Category, LogLevel Level, string Message)[] entries = loggerProvider.GetEntries(LogLevel.Warning);
		Assert.AreEqual(1, entries.Length, Describe(entries));
		Assert.AreEqual(typeof(ExceptionLoggingMiddleware).FullName, entries[0].Category);
		Assert.AreEqual(LogLevel.Warning, entries[0].Level);
	}

	[TestMethod]
	public async Task ExceptionNotLoggedByMiddlewareIsStillLoggedByHandlerAsync()
	{
		using CaptureLoggerProvider loggerProvider = new CaptureLoggerProvider();
		using IHost host = await StartHostAsync(loggerProvider, useLoggingMiddleware: false, new InvalidOperationException("Test exception"));

		using HttpResponseMessage response = await host.GetTestClient().GetAsync("/api/v1/fail");
		Assert.AreEqual(HttpStatusCode.InternalServerError, response.StatusCode);

		// ExceptionController logs it too, since nothing marked it as logged
		(string Category, LogLevel Level, string Message)[] entries = loggerProvider.GetEntries(LogLevel.Error);
		Assert.AreEqual(1, entries.Count(x => x.Category == ExceptionHandlerCategory), Describe(entries));
	}

	[TestMethod]
	public async Task UnhandledExceptionKeepsErrorTypeOnRequestDurationAsync()
	{
		using CaptureLoggerProvider loggerProvider = new CaptureLoggerProvider();
		using IHost host = await StartHostAsync(loggerProvider, useLoggingMiddleware: true, new InvalidOperationException("Test exception"));

		// The factory caches meters by name, so this is the meter that ASP.NET hosting records request durations on. The
		// factory owns it and disposes it with the host.
#pragma warning disable CA2000 // Dispose objects before losing scope
		Meter hostingMeter = host.Services.GetRequiredService<IMeterFactory>().Create("Microsoft.AspNetCore.Hosting");
#pragma warning restore CA2000 // Dispose objects before losing scope
		using MetricRecorder recorder = new MetricRecorder(hostingMeter, RequestDurationMetric);

		using HttpResponseMessage response = await host.GetTestClient().GetAsync("/api/v1/fail");
		Assert.AreEqual(HttpStatusCode.InternalServerError, response.StatusCode);

		// The duration is recorded once the request completes, which can be after the client has the response
		IReadOnlyList<RecordedMeasurement> measurements = recorder.Get(RequestDurationMetric);
		for (int attempt = 0; measurements.Count == 0 && attempt < 200; attempt++)
		{
			await Task.Delay(TimeSpan.FromMilliseconds(50));
			measurements = recorder.Get(RequestDurationMetric);
		}

		Assert.AreEqual(1, measurements.Count);
		Assert.AreEqual(typeof(InvalidOperationException).FullName, measurements[0].GetTag("error.type"));
	}

	static async Task<IHost> StartHostAsync(CaptureLoggerProvider loggerProvider, bool useLoggingMiddleware, Exception exception)
	{
		IHostBuilder builder = new HostBuilder()
			.ConfigureLogging(logging => logging.ClearProviders().SetMinimumLevel(LogLevel.Trace).AddProvider(loggerProvider))
			.ConfigureWebHost(webBuilder =>
			{
				webBuilder.UseTestServer();
				webBuilder.ConfigureServices(services =>
				{
					services.AddSingleton(new Meter("HordeServer.Tests.ExceptionLoggingMiddlewareTests"));
					services.AddRouting();
					services.AddControllers().ConfigureApplicationPartManager(manager =>
					{
						manager.ApplicationParts.Clear();
						manager.FeatureProviders.Add(new ExceptionControllerFeatureProvider());
					});
				});
				webBuilder.Configure(app =>
				{
					// Same order as Startup.Configure
					app.UseExceptionHandler(ExceptionLoggingMiddleware.CreateExceptionHandlerOptions("/api/v1/exception"));
					if (useLoggingMiddleware)
					{
						app.UseMiddleware<ExceptionLoggingMiddleware>();
					}
					app.UseRouting();
					app.UseEndpoints(endpoints =>
					{
						endpoints.MapControllers();
						endpoints.Map("/api/v1/fail", context => throw exception);
					});
				});
			});
		return await builder.StartAsync();
	}
}
