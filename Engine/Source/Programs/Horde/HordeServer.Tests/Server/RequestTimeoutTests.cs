// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Threading.Tasks;
using HordeServer.Server;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Http.Timeouts;
using Microsoft.AspNetCore.Routing;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace HordeServer.Tests.Server;

[TestClass]
public sealed class RequestTimeoutTests : IAsyncDisposable
{
	sealed class CapturingLogger : ILogger
	{
		readonly List<(LogLevel Level, string Message)> _entries = new List<(LogLevel, string)>();

		public IReadOnlyList<(LogLevel Level, string Message)> Entries
		{
			get
			{
				lock (_entries)
				{
					return _entries.ToList();
				}
			}
		}

		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;

		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			lock (_entries)
			{
				_entries.Add((logLevel, formatter(state, exception)));
			}
		}
	}

	static readonly TimeSpan s_shortTimeout = TimeSpan.FromMilliseconds(200);
	static readonly TimeSpan s_longDelay = TimeSpan.FromSeconds(30);
	static readonly TimeSpan s_shortDelay = TimeSpan.FromMilliseconds(800);

	readonly CapturingLogger _logger = new CapturingLogger();
	readonly Meter _meter = new Meter("RequestTimeoutTests");
	TimeoutsConfig? _config;
	IHost? _host;
	bool _exceptionEscaped;

	static TimeoutsConfig CreateConfig(HttpTimeoutMode mode, TimeSpan? timeout = null, TimeSpan? transferTimeout = null, params string[] exemptRoutes)
	{
		TimeoutsConfig config = new TimeoutsConfig();
		config.Http.Mode = mode;
		config.Http.Timeout = timeout ?? s_shortTimeout;
		config.Http.TransferTimeout = transferTimeout ?? TimeSpan.FromMinutes(1.0);
		config.Http.ExemptRoutes.AddRange(exemptRoutes);
		return config;
	}

	async Task<HttpClient> StartServerAsync()
	{
		RequestTimeoutService service = new RequestTimeoutService(() => _config, _meter, _logger);

		_host = new HostBuilder()
			.ConfigureWebHost(webBuilder => webBuilder
				.UseTestServer()
				.ConfigureServices(services =>
				{
					services.AddRouting();
					services.AddRequestTimeouts();
					services.AddSingleton(service);
					services.AddSingleton<IOptionsMonitor<RequestTimeoutOptions>>(service);
				})
				.Configure(app =>
				{
					// Stands in for the exception logging and handling middleware, which must not see timeouts
					app.Use(async (context, next) =>
					{
						try
						{
							await next(context);
						}
						catch
						{
							_exceptionEscaped = true;
							throw;
						}
					});

					app.UseRouting();
					app.UseRequestTimeouts();
					app.UseMiddleware<RequestTimeoutMiddleware>();
					app.UseEndpoints(MapEndpoints);
				}))
			.Build();

		await _host.StartAsync();
		return _host.GetTestClient();
	}

	static void MapEndpoints(IEndpointRouteBuilder endpoints)
	{
		endpoints.MapGet("/api/v1/slow", async (HttpContext context) =>
		{
			await Task.Delay(s_longDelay, context.RequestAborted);
			return "done";
		});

		endpoints.MapGet("/api/v1/short/{id}", async (HttpContext context) =>
		{
			await Task.Delay(s_shortDelay, context.RequestAborted);
			return "done";
		});

		endpoints.MapGet("/api/v1/exempt/{id}", async (HttpContext context) =>
		{
			await Task.Delay(TimeSpan.FromSeconds(2.0), context.RequestAborted);
			return "done";
		});

		endpoints.MapGet("/api/v1/transfer", async (HttpContext context) =>
		{
			await Task.Delay(s_shortDelay, context.RequestAborted);
			return "done";
		}).WithRequestTimeout(HttpTimeoutConfig.TransferPolicy);

		endpoints.MapGet("/api/v1/streaming", async (HttpContext context) =>
		{
			await context.Response.WriteAsync("partial");
			await context.Response.Body.FlushAsync();
			await Task.Delay(s_longDelay, context.RequestAborted);
		});
	}

	public async ValueTask DisposeAsync()
	{
		if (_host != null)
		{
			await _host.StopAsync();
			_host.Dispose();
		}
		_meter.Dispose();
	}

	[TestMethod]
	public async Task EnforceReturnsGatewayTimeoutAsync()
	{
		_config = CreateConfig(HttpTimeoutMode.Enforce);
		using HttpClient client = await StartServerAsync();

		using HttpResponseMessage response = await client.GetAsync(new Uri("/api/v1/slow", UriKind.Relative));

		Assert.AreEqual(HttpStatusCode.GatewayTimeout, response.StatusCode);
		Assert.IsFalse(_exceptionEscaped);
		Assert.IsTrue(_logger.Entries.Any(x => x.Level == LogLevel.Warning && x.Message.Contains("/api/v1/slow", StringComparison.Ordinal) && x.Message.Contains("timed out", StringComparison.Ordinal)));
	}

	[TestMethod]
	public async Task BeforeConfigLoadsDoesNotTimeOutAsync()
	{
		_config = null;
		using HttpClient client = await StartServerAsync();

		using HttpResponseMessage response = await client.GetAsync(new Uri("/api/v1/short/1", UriKind.Relative));
		using HttpResponseMessage transferResponse = await client.GetAsync(new Uri("/api/v1/transfer", UriKind.Relative));

		Assert.AreEqual(HttpStatusCode.OK, response.StatusCode);
		Assert.AreEqual(HttpStatusCode.OK, transferResponse.StatusCode);
	}

	[TestMethod]
	public async Task TransferPolicyUsesTransferTimeoutAsync()
	{
		_config = CreateConfig(HttpTimeoutMode.Enforce);
		using HttpClient client = await StartServerAsync();

		using HttpResponseMessage response = await client.GetAsync(new Uri("/api/v1/transfer", UriKind.Relative));

		Assert.AreEqual(HttpStatusCode.OK, response.StatusCode);
	}

	[TestMethod]
	public async Task ExemptRouteDoesNotTimeOutAsync()
	{
		// Generous limit: the exemption disables a timer that is already running, which a busy test host could let expire first
		_config = CreateConfig(HttpTimeoutMode.Enforce, timeout: TimeSpan.FromSeconds(1.0), exemptRoutes: "/API/v1/exempt/{id}");
		using HttpClient client = await StartServerAsync();

		using HttpResponseMessage response = await client.GetAsync(new Uri("/api/v1/exempt/1", UriKind.Relative));

		Assert.AreEqual(HttpStatusCode.OK, response.StatusCode);
	}

	[TestMethod]
	public async Task LogOnlyLogsWithoutCancellingAsync()
	{
		_config = CreateConfig(HttpTimeoutMode.LogOnly);
		using HttpClient client = await StartServerAsync();

		using HttpResponseMessage response = await client.GetAsync(new Uri("/api/v1/short/1", UriKind.Relative));

		Assert.AreEqual(HttpStatusCode.OK, response.StatusCode);
		Assert.IsTrue(_logger.Entries.Any(x => x.Level == LogLevel.Warning && x.Message.Contains("/api/v1/short/{id}", StringComparison.Ordinal) && x.Message.Contains("would have timed out", StringComparison.Ordinal)));
	}

	[TestMethod]
	public async Task ConfigChangeAppliesToNextRequestAsync()
	{
		_config = CreateConfig(HttpTimeoutMode.Off);
		using HttpClient client = await StartServerAsync();

		using HttpResponseMessage offResponse = await client.GetAsync(new Uri("/api/v1/short/1", UriKind.Relative));
		Assert.AreEqual(HttpStatusCode.OK, offResponse.StatusCode);

		_config = CreateConfig(HttpTimeoutMode.Enforce);
		using HttpResponseMessage enforceResponse = await client.GetAsync(new Uri("/api/v1/short/1", UriKind.Relative));
		Assert.AreEqual(HttpStatusCode.GatewayTimeout, enforceResponse.StatusCode);

		_config = CreateConfig(HttpTimeoutMode.Enforce, timeout: TimeSpan.FromMinutes(1.0));
		using HttpResponseMessage longerResponse = await client.GetAsync(new Uri("/api/v1/short/1", UriKind.Relative));
		Assert.AreEqual(HttpStatusCode.OK, longerResponse.StatusCode);
	}

	[TestMethod]
	public async Task TimeoutAfterResponseStartedIsWarningAsync()
	{
		_config = CreateConfig(HttpTimeoutMode.Enforce);
		using HttpClient client = await StartServerAsync();

		bool failed = false;
		try
		{
			using HttpResponseMessage response = await client.GetAsync(new Uri("/api/v1/streaming", UriKind.Relative), HttpCompletionOption.ResponseHeadersRead);
			await response.Content.ReadAsStringAsync();
		}
		catch (Exception ex) when (ex is HttpRequestException or System.IO.IOException or OperationCanceledException)
		{
			failed = true;
		}

		Assert.IsTrue(failed);
		Assert.IsFalse(_exceptionEscaped);
		Assert.IsFalse(_logger.Entries.Any(x => x.Level >= LogLevel.Error));
		Assert.IsTrue(_logger.Entries.Any(x => x.Level == LogLevel.Warning && x.Message.Contains("/api/v1/streaming", StringComparison.Ordinal)));
	}

	[TestMethod]
	public void PostLoadRejectsNonPositiveTimeouts()
	{
		new TimeoutsConfig().PostLoad();

		foreach (TimeSpan timeout in new[] { TimeSpan.Zero, TimeSpan.FromSeconds(-1.0) })
		{
			TimeoutsConfig httpConfig = new TimeoutsConfig();
			httpConfig.Http.Timeout = timeout;
			Assert.ThrowsExactly<InvalidOperationException>(() => httpConfig.PostLoad());

			TimeoutsConfig transferConfig = new TimeoutsConfig();
			transferConfig.Http.TransferTimeout = timeout;
			Assert.ThrowsExactly<InvalidOperationException>(() => transferConfig.PostLoad());

			TimeoutsConfig databaseConfig = new TimeoutsConfig();
			databaseConfig.Database.Timeout = timeout;
			Assert.ThrowsExactly<InvalidOperationException>(() => databaseConfig.PostLoad());
		}
	}
}
