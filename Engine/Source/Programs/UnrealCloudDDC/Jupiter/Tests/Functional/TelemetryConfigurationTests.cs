// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Threading.Tasks;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry.Metrics;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Functional
{
	[TestClass]
	[DoNotParallelize]
	public class TelemetryConfigurationTests : FunctionalTestBase
	{
		[TestMethod]
		[DataRow(false, null, true)]
		[DataRow(true, null, false)]
		[DataRow(true, "true", true)]
		public async Task TelemetryDefaultsOnAndTestingCanOptOutOrBackInAsync(bool testingSettings, string? enabled, bool expected)
		{
			ConfigurationBuilder builder = new ConfigurationBuilder();
			builder.AddJsonFile("appsettings.Testing.json");
			if (!testingSettings)
			{
				// Clear the test override to exercise the production default with otherwise valid settings.
				builder.AddInMemoryCollection(new Dictionary<string, string?> { ["OpenTelemetry:Enabled"] = null });
			}
			builder.AddInMemoryCollection(new Dictionary<string, string?>
			{
				["UnrealCloudDDC:StorageImplementations:0"] = "Memory",
				["UnrealCloudDDC:ReferencesDbImplementation"] = "Memory",
				["UnrealCloudDDC:ContentIdStoreImplementation"] = "Memory",
				["UnrealCloudDDC:BlobIndexImplementation"] = "Memory",
				["UnrealCloudDDC:BuildStoreImplementation"] = "Memory",
				["UnrealCloudDDC:ReplicationLogWriterImplementation"] = "Memory",
				["Auth:Enabled"] = "false",
				["GC:BlobCleanupServiceEnabled"] = "false",
				["DataStore:Enabled"] = "false",
				["Redis:Enabled"] = "false",
			});
			if (enabled != null)
			{
				builder.AddInMemoryCollection(new Dictionary<string, string?> { ["OpenTelemetry:Enabled"] = enabled });
			}
			IConfiguration configuration = builder.Build();
			IHost host = TrackHost(new HostBuilder().ConfigureWebHost(web => web
				.UseTestServer()
				.UseConfiguration(configuration)
				.UseEnvironment("Testing")
				.UseStartup<JupiterStartup>()).Build());
			await host.StartAsync();

			Assert.AreEqual(expected, host.Services.GetService<TracerProvider>() != null);
			Assert.AreEqual(expected, host.Services.GetService<MeterProvider>() != null);
		}
	}
}
