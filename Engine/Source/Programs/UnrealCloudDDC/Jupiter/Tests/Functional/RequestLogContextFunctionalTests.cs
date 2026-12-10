// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;
using System.Net.Http;
using System.Threading.Tasks;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Serilog;
using Serilog.AspNetCore;
using Serilog.Core;
using Serilog.Events;

namespace Jupiter.Tests.Functional;

[TestClass]
public class RequestLogContextFunctionalTests
{
	[TestMethod]
	public async Task StartupCapturesSessionForConcurrentRequestCompletionLogsAsync()
	{
		CapturingSink sink = new CapturingSink();
		await using Logger logger = new LoggerConfiguration().Enrich.FromLogContext().WriteTo.Sink(sink).CreateLogger();
		IConfigurationRoot configuration = new ConfigurationBuilder()
			.AddJsonFile("appsettings.Testing.json", true)
			.AddInMemoryCollection(new Dictionary<string, string?> { ["Jupiter:UseRequestLogging"] = "true" })
			.Build();
		using IHost host = new HostBuilder().ConfigureWebHost(webHost => webHost.UseTestServer()
			.UseConfiguration(configuration)
			.UseEnvironment("Testing")
			.ConfigureServices(services =>
			{
				services.AddSerilog(logger);
				// Production uses Log.Logger; keep this test's capture isolated from other test hosts.
				services.Configure<RequestLoggingOptions>(options =>
				{
					options.Logger = logger;
					options.EnrichDiagnosticContext = (diagnostics, context) => diagnostics.Set("TestRequestQuery", context.Request.QueryString.ToString());
				});
			})
			.UseStartup<JupiterStartup>()).Build();
		try
		{
			await host.StartAsync();
			using HttpClient client = host.GetTestClient();

			await Parallel.ForEachAsync(Enumerable.Range(0, 16), async (index, token) =>
			{
				string path = "/health/ready?request=" + index;
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Get, path);
				request.Headers.Add("x-ue-session", "session-" + index);
				using HttpResponseMessage response = await client.SendAsync(request, token);
				response.EnsureSuccessStatusCode();
			});
			using (HttpResponseMessage response = await client.GetAsync(new Uri("/health/ready", UriKind.Relative)))
			{
				response.EnsureSuccessStatusCode();
			}

			LogEvent[] completions = sink.Events.Where(value => value.Properties.ContainsKey("RequestMethod") && value.Properties.ContainsKey("Elapsed")).ToArray();
			Assert.AreEqual(17, completions.Length);
			for (int index = 0; index < 16; index++)
			{
				LogEvent completion = completions.Single(value => Equals(((ScalarValue)value.Properties["TestRequestQuery"]).Value, "?request=" + index));
				Assert.AreEqual("session-" + index, ((ScalarValue)completion.Properties["ue-session"]).Value);
			}
			Assert.AreEqual(1, completions.Count(value => ((ScalarValue)value.Properties["ue-session"]).Value == null));
		}
		finally
		{
			await host.StopAsync();
		}
	}

	private sealed class CapturingSink : ILogEventSink
	{
		public ConcurrentQueue<LogEvent> Events { get; } = new ConcurrentQueue<LogEvent>();

		public void Emit(LogEvent logEvent)
		{
			Events.Enqueue(logEvent);
		}
	}
}
