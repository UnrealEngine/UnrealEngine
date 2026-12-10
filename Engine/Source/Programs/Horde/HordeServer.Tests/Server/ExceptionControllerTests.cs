// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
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
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace HordeServer.Tests.Server;

[TestClass]
public class ExceptionControllerTests
{
	// Adds ExceptionController alone, rather than every controller in the server assembly
	sealed class ExceptionControllerFeatureProvider : IApplicationFeatureProvider<ControllerFeature>
	{
		public void PopulateFeature(IEnumerable<ApplicationPart> parts, ControllerFeature feature)
			=> feature.Controllers.Add(typeof(ExceptionController).GetTypeInfo());
	}

	[TestMethod]
	public async Task FailedRequestKeepsItsRouteInMetricsAsync()
	{
		using IHost host = new HostBuilder()
			.ConfigureWebHost(webBuilder => webBuilder
				.UseTestServer()
				.ConfigureServices(services => services.AddControllers().ConfigureApplicationPartManager(manager => manager.FeatureProviders.Add(new ExceptionControllerFeatureProvider())))
				.Configure(app =>
				{
					app.UseExceptionHandler("/api/v1/exception");
					app.UseRouting();
					app.UseEndpoints(endpoints =>
					{
						endpoints.MapControllers();
						endpoints.MapGet("/api/v1/failing/{id}", string (string id) => throw new InvalidOperationException($"Failure for {id}"));
					});
				}))
			.Build();

		// Listen to this host's request duration metric only, as other tests run in parallel
		IMeterFactory meterFactory = host.Services.GetRequiredService<IMeterFactory>();
		TaskCompletionSource<string?> routeSource = new TaskCompletionSource<string?>(TaskCreationOptions.RunContinuationsAsynchronously);
		using MeterListener listener = new MeterListener();
		listener.InstrumentPublished = (instrument, meterListener) =>
		{
			if (instrument.Meter.Scope == meterFactory && instrument.Name.Equals("http.server.request.duration", StringComparison.Ordinal))
			{
				meterListener.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<double>((instrument, value, tags, state) =>
		{
			string? route = null;
			foreach (KeyValuePair<string, object?> tag in tags)
			{
				if (tag.Key.Equals("http.route", StringComparison.Ordinal))
				{
					route = tag.Value?.ToString();
				}
			}
			routeSource.TrySetResult(route);
		});
		listener.Start();

		await host.StartAsync();
		try
		{
			using HttpResponseMessage response = await host.GetTestClient().GetAsync(new Uri("/api/v1/failing/1", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.InternalServerError, response.StatusCode);

			// The metric is recorded when the request ends, which can be after the client has the response
			string? route = await routeSource.Task.WaitAsync(TimeSpan.FromSeconds(10.0));
			Assert.AreEqual("/api/v1/failing/{id}", route);
		}
		finally
		{
			await host.StopAsync();
		}
	}
}
