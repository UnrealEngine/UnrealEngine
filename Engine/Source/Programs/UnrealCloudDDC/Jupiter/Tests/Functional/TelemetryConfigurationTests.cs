// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry;
using OpenTelemetry.Exporter;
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
				["OTEL_TRACE_DATASTORE_REQUESTS"] = "false",
			});
			if (enabled != null)
			{
				builder.AddInMemoryCollection(new Dictionary<string, string?> { ["OpenTelemetry:Enabled"] = enabled });
			}
			IConfiguration configuration = builder.Build();
			ConcurrentDictionary<(string Instrument, string Kind, string? Outcome), long> exported = new();
			IHost host = TrackHost(new HostBuilder().ConfigureWebHost(web => web
				.UseTestServer()
				.UseConfiguration(configuration)
				.UseEnvironment("Testing")
				.UseStartup<JupiterStartup>()
				.ConfigureTestServices(services =>
				{
					// Keep the real subscription, with an in-process reader and no external test traffic.
					services.Configure<OtlpExporterOptions>(options =>
					{
						options.Protocol = OtlpExportProtocol.HttpProtobuf;
						options.HttpClientFactory = () => new HttpClient(new LocalExportHandler());
					});
					if (expected)
					{
						services.AddOpenTelemetry().WithMetrics(metrics => metrics.AddReader(_ => new BaseExportingMetricReader(new RepairMetricExporter(exported))));
					}
				})).Build());
			await host.StartAsync();

			Assert.AreEqual(expected, host.Services.GetService<TracerProvider>() != null);
			Assert.AreEqual(expected, host.Services.GetService<MeterProvider>() != null);
			GalileoRepairTelemetry telemetry = host.Services.GetRequiredService<GalileoRepairTelemetry>();
			Assert.AreSame(telemetry, host.Services.GetRequiredService<GalileoRepairTelemetry>());
			await RepairAllKindsAsync(host.Services, telemetry);
			if (expected)
			{
				Assert.IsTrue(host.Services.GetRequiredService<MeterProvider>().ForceFlush());
				foreach (string kind in new[] { "blob", "cid", "ref" })
				{
					Assert.AreEqual(1L, exported[("galileo.comparison.mismatches", kind, null)]);
					Assert.AreEqual(1L, exported[("galileo.repair.attempts", kind, null)]);
					Assert.AreEqual(1L, exported[("galileo.repair.completed", kind, "success")]);
				}
			}
			else
			{
				Assert.AreEqual(0, exported.Count);
			}
		}

		private static async Task RepairAllKindsAsync(IServiceProvider provider, GalileoRepairTelemetry telemetry)
		{
			NamespaceId ns = new("telemetry-configuration");
			BlobId blob = new(new string('1', 40));
			ContentId contentId = new(new string('2', 40));
			BucketId bucket = new("bucket");
			RefId key = new(new string('3', 40));
			IOptionsMonitor<GalileoSettings> settings = Mock.Of<IOptionsMonitor<GalileoSettings>>(options => options.CurrentValue == new GalileoSettings { WriteOnly = false, Repair = true });
			List<Task> tasks = new();
			try
			{
				IBlobIndex primaryBlobs = provider.GetRequiredService<IBlobIndex>();
				MemoryBlobIndex secondaryBlobs = ActivatorUtilities.CreateInstance<MemoryBlobIndex>(provider);
				await primaryBlobs.AddBlobToIndexAsync(ns, blob, 1, "test");
				GalileoBlobIndex blobs = new(primaryBlobs, secondaryBlobs, settings, NullLogger<GalileoBlobIndex>.Instance, telemetry, Run);
				Assert.IsTrue(await blobs.BlobExistsInRegionAsync(ns, blob, "test"));

				IContentIdStore primaryContentIds = provider.GetRequiredService<IContentIdStore>();
				MemoryContentIdStore secondaryContentIds = new();
				await primaryContentIds.PutAsync(ns, contentId, new[] { blob }, 1, 1);
				GalileoContentIdStore contentIds = new(primaryContentIds, secondaryContentIds, settings, NullLogger<GalileoContentIdStore>.Instance, telemetry, Run);
				Mock<IBlobService> available = new();
				available.Setup(service => service.ExistsAsync(ns, blob, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
				ContentIdResolver resolver = new(contentIds, available.Object);
				Assert.IsNotNull(await resolver.ResolveAsync(ns, contentId, mustBeContentId: true));

				IReferencesStore primaryRefs = provider.GetRequiredService<IReferencesStore>();
				MemoryReferencesStore secondaryRefs = ActivatorUtilities.CreateInstance<MemoryReferencesStore>(provider);
				await primaryRefs.PutAsync(ns, bucket, key, blob, new byte[] { 1 }, true);
				GalileoReferencesStore refs = new(primaryRefs, secondaryRefs, settings, NullLogger<GalileoReferencesStore>.Instance, telemetry, Run);
				Assert.IsNotNull(await refs.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
			}
			finally
			{
				await Task.WhenAll(tasks).WaitAsync(TimeSpan.FromSeconds(10));
			}

			Task Run(string operation, Func<Task> callback)
			{
				Task task = BackgroundTask.Run(operation, callback);
				tasks.Add(task);
				return task;
			}
		}

		private sealed class LocalExportHandler : HttpMessageHandler
		{
			protected override HttpResponseMessage Send(HttpRequestMessage request, CancellationToken cancellationToken) => CreateResponse();

			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) =>
				Task.FromResult(CreateResponse());

			private static HttpResponseMessage CreateResponse() => new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(Array.Empty<byte>()) };
		}

		private sealed class RepairMetricExporter : BaseExporter<Metric>
		{
			private readonly ConcurrentDictionary<(string Instrument, string Kind, string? Outcome), long> _exported;

			public RepairMetricExporter(ConcurrentDictionary<(string Instrument, string Kind, string? Outcome), long> exported)
			{
				_exported = exported;
			}

			public override ExportResult Export(in Batch<Metric> batch)
			{
				foreach (Metric metric in batch)
				{
					if (!metric.Name.StartsWith("galileo.", StringComparison.Ordinal))
					{
						continue;
					}
					foreach (ref readonly MetricPoint point in metric.GetMetricPoints())
					{
						string? kind = null, ns = null, outcome = null;
						foreach (KeyValuePair<string, object?> tag in point.Tags)
						{
							if (tag.Key == "kind")
							{
								kind = (string?)tag.Value;
							}
							else if (tag.Key == "namespace")
							{
								ns = (string?)tag.Value;
							}
							else if (tag.Key == "outcome")
							{
								outcome = (string?)tag.Value;
							}
						}
						if (ns == "telemetry-configuration" && kind != null)
						{
							_exported[(metric.Name, kind, outcome)] = point.GetSumLong();
						}
					}
				}
				return ExportResult.Success;
			}
		}
	}
}
