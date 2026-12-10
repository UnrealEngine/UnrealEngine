// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolExtensionSourceTests
	{
		[Fact]
		public async Task PluginMarketplaceJsonSourceMapsPluginsToToolExtensions()
		{
			QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
			handler.Enqueue(_ => CreateResponse(
				"""
				{"plugins":[
				  {
				    "name":"sample-plugin",
				    "description":"Sample plugin",
				    "version":"1.2.3",
				    "author":{"name":" Ada Lovelace ","email":" ada@example.invalid "},
				    "source":{"url":" https://example.invalid/sample-plugin.git ","ref":" main "},
				    "keywords":[" tools "," ",42,"ai"],
				    "repository":" https://example.invalid/sample-plugin ",
				    "homepage":" https://example.invalid/sample-plugin/home ",
				    "homepageUrl":" https://example.invalid/sample-plugin/setup ",
				    "supportUrl":" https://example.invalid/sample-plugin/support ",
				    "license":" MIT ",
				    "category":" AI "
				  },
				  {
				    "name":"malformed-metadata-plugin",
				    "author":"not-an-object",
				    "source":["not-an-object"],
				    "keywords":{"not":"an-array"},
				    "repository":42,
				    "homepage":false,
				    "license":{},
				    "category":[]
				  }
				]}
				"""));

			PluginMarketplaceJsonToolExtensionSource source = CreateSource(handler);

			IReadOnlyList<ToolExtensionInfo> extensions = await source.GetToolExtensionsAsync(CancellationToken.None);

			Assert.Equal(2, extensions.Count);
			ToolExtensionInfo extension = extensions[0];
			Assert.Null(extension.ToolDir);
			Assert.Equal("sample-source", extension.SourceName);
			Assert.Equal("Sample Plugins", extension.ToolName);
			Assert.Equal("sampleHost", extension.Host);
			Assert.Equal("pluginPackage", extension.Kind);
			Assert.Equal("sample-plugin", extension.Id);
			Assert.Equal("Sample plugin", extension.Description);
			Assert.Equal("1.2.3", extension.Version);
			Assert.Equal("install", extension.Management);
			Assert.Equal("sample-marketplace", extension.Parameters["marketplaceName"]);
			Assert.Equal("https://example.invalid/marketplace.json", extension.Parameters["marketplaceUrl"]);
			Assert.Equal("Ada Lovelace", extension.AuthorName);
			Assert.Equal("ada@example.invalid", extension.AuthorEmail);
			Assert.Equal("https://example.invalid/sample-plugin.git", extension.PackageSourceUrl);
			Assert.Equal("main", extension.PackageSourceRef);
			Assert.Equal(new[] { "tools", "ai" }, extension.Keywords);
			Assert.Equal("https://example.invalid/sample-plugin", extension.RepositoryUrl);
			Assert.Equal("https://example.invalid/sample-plugin/home", extension.HomepageUrl);
			Assert.Equal("https://example.invalid/sample-plugin/setup", extension.SetupUrl);
			Assert.Equal("https://example.invalid/sample-plugin/support", extension.SupportUrl);
			Assert.Equal("MIT", extension.License);
			Assert.Equal("AI", extension.Category);

			ToolExtensionInfo malformedMetadataExtension = extensions[1];
			Assert.Equal("malformed-metadata-plugin", malformedMetadataExtension.Id);
			Assert.Null(malformedMetadataExtension.AuthorName);
			Assert.Null(malformedMetadataExtension.AuthorEmail);
			Assert.Null(malformedMetadataExtension.PackageSourceUrl);
			Assert.Null(malformedMetadataExtension.PackageSourceRef);
			Assert.Empty(malformedMetadataExtension.Keywords);
			Assert.Null(malformedMetadataExtension.RepositoryUrl);
			Assert.Null(malformedMetadataExtension.HomepageUrl);
			Assert.Null(malformedMetadataExtension.License);
			Assert.Null(malformedMetadataExtension.Category);
		}

		[Fact]
		public async Task PluginMarketplaceJsonSourceReusesCachedItemsOnNotModified()
		{
			QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
			handler.Enqueue(_ => CreateResponse(
				"{\"plugins\":[{\"name\":\"sample-plugin\",\"version\":\"1.2.3\"}]}",
				entityTag: "\"abc\""));
			handler.Enqueue(request =>
			{
				Assert.Contains(request.Headers.IfNoneMatch, x => x.Tag == "\"abc\"");
				return new HttpResponseMessage(HttpStatusCode.NotModified);
			});

			PluginMarketplaceJsonToolExtensionSource source = CreateSource(handler);

			IReadOnlyList<ToolExtensionInfo> first = await source.GetToolExtensionsAsync(CancellationToken.None);
			IReadOnlyList<ToolExtensionInfo> second = await source.GetToolExtensionsAsync(CancellationToken.None);

			Assert.Same(first, second);
			Assert.Equal(2, handler.Requests.Count);
			Assert.True(source.LastRefreshSucceeded);
			Assert.True(source.LastRefreshUsedCachedResult);
			Assert.Equal(ToolboxTelemetryErrorKind.None, source.LastRefreshErrorKind);
		}

		[Fact]
		public async Task PluginMarketplaceJsonSourceReadsLastGoodCacheWithoutHttp()
		{
			DirectoryReference tempDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ToolExtensionSourceTests-{Guid.NewGuid():N}"));
			FileReference cacheFile = FileReference.Combine(tempDir, "source.json");
			try
			{
				QueueHttpMessageHandler liveHandler = new QueueHttpMessageHandler();
				liveHandler.Enqueue(_ => CreateResponse(
					"{\"plugins\":[{\"name\":\"sample-plugin\",\"description\":\"Sample plugin\",\"version\":\"1.2.3\"}]}"));
				PluginMarketplaceJsonToolExtensionSource liveSource = CreateSource(liveHandler, cacheFile);

				IReadOnlyList<ToolExtensionInfo> liveExtensions = await liveSource.GetToolExtensionsAsync(CancellationToken.None);

				Assert.Equal("sample-plugin", Assert.Single(liveExtensions).Id);
				Assert.True(FileReference.Exists(cacheFile));

				QueueHttpMessageHandler cachedHandler = new QueueHttpMessageHandler();
				PluginMarketplaceJsonToolExtensionSource cachedSource = CreateSource(cachedHandler, cacheFile);

				IReadOnlyList<ToolExtensionInfo> cachedExtensions = cachedSource.GetCachedToolExtensions();

				Assert.Equal("sample-plugin", Assert.Single(cachedExtensions).Id);
				Assert.Empty(cachedHandler.Requests);
			}
			finally
			{
				if (DirectoryReference.Exists(tempDir))
				{
					DirectoryReference.Delete(tempDir, true);
				}
			}
		}

		[Fact]
		public async Task PluginMarketplaceJsonSourceKeepsSyntheticToolIdsUnderHordeLimit()
		{
			QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
			handler.Enqueue(_ => CreateResponse(
				"{\"plugins\":[{\"name\":\"ai-plugin-process-create-plugin\",\"version\":\"1.0.0\"}]}"));

			PluginMarketplaceJsonToolExtensionSource source = CreateSource(handler);

			ToolExtensionInfo extension = Assert.Single(await source.GetToolExtensionsAsync(CancellationToken.None));

			Assert.True(extension.ToolId.ToString().Length <= 64);
		}

		[Fact]
		public async Task PluginMarketplaceJsonSourceFailsSoftWhenNetworkFails()
		{
			QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
			handler.Enqueue(_ => throw new HttpRequestException("offline"));

			PluginMarketplaceJsonToolExtensionSource source = CreateSource(handler);

			IReadOnlyList<ToolExtensionInfo> extensions = await source.GetToolExtensionsAsync(CancellationToken.None);

			Assert.Empty(extensions);
			Assert.False(source.LastRefreshSucceeded);
			Assert.False(source.LastRefreshUsedCachedResult);
			Assert.Equal(ToolboxTelemetryErrorKind.Network, source.LastRefreshErrorKind);
		}

		[Fact]
		public async Task PluginMarketplaceJsonSourceFailsSoftWhenJsonIsInvalid()
		{
			QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
			handler.Enqueue(_ => CreateResponse("{not-json"));

			PluginMarketplaceJsonToolExtensionSource source = CreateSource(handler);

			IReadOnlyList<ToolExtensionInfo> extensions = await source.GetToolExtensionsAsync(CancellationToken.None);

			Assert.Empty(extensions);
			Assert.False(source.LastRefreshSucceeded);
			Assert.Equal(ToolboxTelemetryErrorKind.InvalidManifest, source.LastRefreshErrorKind);
		}

		[Fact]
		public async Task PluginMarketplaceJsonSourcePreservesLastGoodCacheForInvalidEnvelope()
		{
			DirectoryReference tempDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ToolExtensionSourceTests-{Guid.NewGuid():N}"));
			FileReference cacheFile = FileReference.Combine(tempDir, "source.json");
			try
			{
				QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
				handler.Enqueue(_ => CreateResponse("{\"plugins\":[{\"name\":\"sample-plugin\",\"version\":\"1.0.0\"}]}"));
				handler.Enqueue(_ => CreateResponse("{\"message\":\"temporarily unavailable\"}"));
				PluginMarketplaceJsonToolExtensionSource source = CreateSource(handler, cacheFile);

				IReadOnlyList<ToolExtensionInfo> first = await source.GetToolExtensionsAsync(CancellationToken.None);
				IReadOnlyList<ToolExtensionInfo> second = await source.GetToolExtensionsAsync(CancellationToken.None);
				PluginMarketplaceJsonToolExtensionSource cachedSource = CreateSource(new QueueHttpMessageHandler(), cacheFile);

				Assert.Equal("sample-plugin", Assert.Single(first).Id);
				Assert.Same(first, second);
				Assert.False(source.LastRefreshSucceeded);
				Assert.True(source.LastRefreshUsedCachedResult);
				Assert.Equal(ToolboxTelemetryErrorKind.InvalidManifest, source.LastRefreshErrorKind);
				Assert.Equal("sample-plugin", Assert.Single(cachedSource.GetCachedToolExtensions()).Id);
			}
			finally
			{
				if (DirectoryReference.Exists(tempDir))
				{
					DirectoryReference.Delete(tempDir, true);
				}
			}
		}

		[Fact]
		public async Task ExtensionCatalogRefreshRecordsSuccessfulLiveSource()
		{
			QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
			handler.Enqueue(_ => CreateResponse("{\"plugins\":[{\"name\":\"sample-plugin\",\"version\":\"1.0.0\"}]}"));
			PluginMarketplaceJsonToolExtensionSource source = CreateSource(handler);
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolExtensionCatalog catalog = CreateCatalog(source, telemetry);

			catalog.RequestUpdate();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal(ToolboxTelemetryEventNames.ToolExtensionCatalogRefreshCompleted, telemetryEvent.EventName);
			Assert.Equal("external", telemetryEvent.Properties["sourceKind"]);
			Assert.Equal("sampleHostAlias", telemetryEvent.Properties["extensionHost"]);
			Assert.Equal(true, telemetryEvent.Properties["success"]);
			Assert.Equal(1, telemetryEvent.Properties["returnedExtensionCount"]);
			Assert.Equal(false, telemetryEvent.Properties["usedCachedResult"]);
			Assert.Equal("none", telemetryEvent.Properties["errorKind"]);
			Assert.True((long)telemetryEvent.Properties["durationMs"]! >= 0);
			Assert.Equal(0, telemetry.FlushCount);
		}

		[Theory]
		[InlineData(HttpStatusCode.Unauthorized, "auth")]
		[InlineData(HttpStatusCode.Forbidden, "auth")]
		[InlineData(HttpStatusCode.ServiceUnavailable, "network")]
		public async Task ExtensionCatalogRefreshRecordsFailedHttpAndCachedFallback(HttpStatusCode statusCode, string errorKind)
		{
			QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
			handler.Enqueue(_ => CreateResponse("{\"plugins\":[{\"name\":\"sample-plugin\",\"version\":\"1.0.0\"}]}"));
			handler.Enqueue(_ => new HttpResponseMessage(statusCode));
			PluginMarketplaceJsonToolExtensionSource source = CreateSource(handler);
			Assert.Single(await source.GetToolExtensionsAsync(CancellationToken.None));
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolExtensionCatalog catalog = CreateCatalog(source, telemetry);

			catalog.RequestUpdate();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal(true, telemetryEvent.Properties["usedCachedResult"]);
			Assert.Equal(1, telemetryEvent.Properties["returnedExtensionCount"]);
			Assert.Equal(errorKind, telemetryEvent.Properties["errorKind"]);
			Assert.Single(catalog.Items);
			Assert.Equal(1, telemetry.FlushCount);
		}

		[Fact]
		public async Task ExtensionCatalogRefreshRecordsFailedHttpAndEmptyCachedFallback()
		{
			QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
			handler.Enqueue(_ => CreateResponse("{\"plugins\":[]}"));
			handler.Enqueue(_ => new HttpResponseMessage(HttpStatusCode.ServiceUnavailable));
			PluginMarketplaceJsonToolExtensionSource source = CreateSource(handler);
			Assert.Empty(await source.GetToolExtensionsAsync(CancellationToken.None));
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolExtensionCatalog catalog = CreateCatalog(source, telemetry);

			catalog.RequestUpdate();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal(true, telemetryEvent.Properties["usedCachedResult"]);
			Assert.Equal(0, telemetryEvent.Properties["returnedExtensionCount"]);
			Assert.Equal("network", telemetryEvent.Properties["errorKind"]);
			Assert.Empty(catalog.Items);
			Assert.Equal(1, telemetry.FlushCount);
		}

		[Fact]
		public async Task ExtensionCatalogRefreshRecordsNotModifiedAsSuccessfulCachedValidation()
		{
			QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
			handler.Enqueue(_ => CreateResponse("{\"plugins\":[{\"name\":\"sample-plugin\",\"version\":\"1.0.0\"}]}", "\"cached\""));
			handler.Enqueue(_ => new HttpResponseMessage(HttpStatusCode.NotModified));
			PluginMarketplaceJsonToolExtensionSource source = CreateSource(handler);
			Assert.Single(await source.GetToolExtensionsAsync(CancellationToken.None));
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolExtensionCatalog catalog = CreateCatalog(source, telemetry);

			catalog.RequestUpdate();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal(true, telemetryEvent.Properties["success"]);
			Assert.Equal(true, telemetryEvent.Properties["usedCachedResult"]);
			Assert.Equal(1, telemetryEvent.Properties["returnedExtensionCount"]);
			Assert.Equal("none", telemetryEvent.Properties["errorKind"]);
			Assert.Equal(0, telemetry.FlushCount);
		}

		[Fact]
		public async Task ExtensionCatalogRefreshRedactsInvalidConfiguredHost()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolExtensionCatalog catalog = CreateCatalog(CreateSource(new QueueHttpMessageHandler(), host: @"C:\Users\secret\host"), telemetry);

			catalog.RequestUpdate();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal(false, telemetryEvent.Properties["usedCachedResult"]);
			Assert.Equal("invalidConfiguration", telemetryEvent.Properties["errorKind"]);
			Assert.False(telemetryEvent.Properties.ContainsKey("extensionHost"));
			Assert.Equal(1, telemetry.FlushCount);
		}

		[Fact]
		public async Task ExtensionCatalogRefreshClassifiesSourceTimeout()
		{
			QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
			handler.Enqueue(_ => throw new TaskCanceledException("request timed out"));
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolExtensionCatalog catalog = CreateCatalog(CreateSource(handler), telemetry);

			catalog.RequestUpdate();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal("timeout", telemetryEvent.Properties["errorKind"]);
			Assert.Equal(1, telemetry.FlushCount);
		}

		[Fact]
		public async Task ExtensionCatalogRefreshRecordsNetworkFailureWithoutCache()
		{
			QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
			handler.Enqueue(_ => throw new HttpRequestException("https://secret.invalid/path?token=private"));
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolExtensionCatalog catalog = CreateCatalog(CreateSource(handler), telemetry);

			catalog.RequestUpdate();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal(false, telemetryEvent.Properties["usedCachedResult"]);
			Assert.Equal(0, telemetryEvent.Properties["returnedExtensionCount"]);
			Assert.Equal("network", telemetryEvent.Properties["errorKind"]);
			Assert.DoesNotContain(telemetryEvent.Properties.Values, value => value?.ToString()?.Contains("secret", StringComparison.Ordinal) == true);
			Assert.Equal(1, telemetry.FlushCount);
		}

		[Fact]
		public async Task ExtensionSourcePropagatesCallerCancellationWithoutUsingCachedFallback()
		{
			QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			handler.Enqueue(_ =>
			{
				cancellationSource.Cancel();
				throw new TaskCanceledException("caller cancelled");
			});
			PluginMarketplaceJsonToolExtensionSource source = CreateSource(handler);

			await Assert.ThrowsAsync<TaskCanceledException>(() => source.GetToolExtensionsAsync(cancellationSource.Token));
			Assert.False(source.LastRefreshSucceeded);
			Assert.False(source.LastRefreshUsedCachedResult);
		}

		[Fact]
		public async Task ExtensionCatalogThrownSourceFailureDoesNotClaimCachedFallback()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolExtensionCatalog catalog = new ToolExtensionCatalog(new IToolExtensionSource[] { new ThrowingToolExtensionSource() },
				NullLogger<ToolExtensionCatalog>.Instance, telemetry, CreateBuilder(telemetry));

			catalog.RequestUpdate();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal(false, telemetryEvent.Properties["usedCachedResult"]);
			Assert.Equal("network", telemetryEvent.Properties["errorKind"]);
			Assert.Equal(1, telemetry.FlushCount);
		}

		[Fact]
		public async Task ExtensionCatalogClassifiesThrownSourceTaskCancellationAsTimeout()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolExtensionCatalog catalog = new ToolExtensionCatalog(new IToolExtensionSource[]
			{
				new ThrowingToolExtensionSource(new TaskCanceledException("source timed out")),
			}, NullLogger<ToolExtensionCatalog>.Instance, telemetry, CreateBuilder(telemetry));

			catalog.RequestUpdate();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal("timeout", telemetryEvent.Properties["errorKind"]);
			Assert.Equal(false, telemetryEvent.Properties["usedCachedResult"]);
			Assert.Equal(1, telemetry.FlushCount);
		}

		static ToolExtensionCatalog CreateCatalog(PluginMarketplaceJsonToolExtensionSource source, RecordingTelemetry telemetry)
			=> new ToolExtensionCatalog(new IToolExtensionSource[] { source }, NullLogger<ToolExtensionCatalog>.Instance, telemetry, CreateBuilder(telemetry));

		static ToolboxTelemetryEventBuilder CreateBuilder(RecordingTelemetry telemetry)
			=> new ToolboxTelemetryEventBuilder(telemetry.SessionId, "1.2.3", "internal");

		[Fact]
		public async Task PluginMarketplaceJsonSourceRejectsUnsafeCommandIdentifiers()
		{
			QueueHttpMessageHandler handler = new QueueHttpMessageHandler();
			handler.Enqueue(_ => CreateResponse(
				"""
				{"plugins":[
				  {"name":"safe-plugin","version":"1.0.0"},
				  {"name":"unsafe\" & echo injected & echo \"","version":"1.0.0"},
				  {"name":"unsafe-version","version":"1.0.0\" & echo injected"}
				]}
				"""));
			PluginMarketplaceJsonToolExtensionSource source = CreateSource(handler);

			ToolExtensionInfo extension = Assert.Single(await source.GetToolExtensionsAsync(CancellationToken.None));

			Assert.Equal("safe-plugin", extension.Id);
		}

		static PluginMarketplaceJsonToolExtensionSource CreateSource(HttpMessageHandler handler, FileReference? cacheFile = null, string? host = null)
		{
			ToolExtensionHostRegistry hostRegistry = ToolExtensionHostRegistry.Create(new ToolExtensionsDeploySettings
			{
				Hosts = new List<ToolExtensionHostDeploySettings>
				{
					new ToolExtensionHostDeploySettings
					{
						Host = "sampleHost",
						Aliases = new List<string> { "sampleHostAlias" },
						DisplayName = "Sample Host",
						Adapter = new ToolExtensionHostAdapterDeploySettings
						{
							Type = "command",
							SupportedKinds = new List<string> { "pluginPackage" },
						},
					},
				},
			});

			return new PluginMarketplaceJsonToolExtensionSource(
				new ToolExtensionSourceDeploySettings
				{
					Enabled = true,
					Type = "pluginMarketplaceJson",
					Name = "sample-source",
					DisplayName = "Sample Plugins",
					Url = "https://example.invalid/marketplace.json",
					Host = host ?? "sampleHostAlias",
					Kind = "pluginPackage",
					Management = "install",
					Parameters = new Dictionary<string, string>
					{
						["marketplaceName"] = "sample-marketplace",
						["marketplaceUrl"] = "https://example.invalid/marketplace.json",
					},
				},
				hostRegistry,
				new HttpClient(handler),
				NullLogger<PluginMarketplaceJsonToolExtensionSource>.Instance,
				cacheFile);
		}

		static HttpResponseMessage CreateResponse(string content, string? entityTag = null)
		{
			HttpResponseMessage response = new HttpResponseMessage(HttpStatusCode.OK)
			{
				Content = new StringContent(content),
			};
			if (entityTag != null)
			{
				response.Headers.ETag = new System.Net.Http.Headers.EntityTagHeaderValue(entityTag);
			}
			return response;
		}

		sealed class QueueHttpMessageHandler : HttpMessageHandler
		{
			readonly Queue<Func<HttpRequestMessage, HttpResponseMessage>> _responses = new Queue<Func<HttpRequestMessage, HttpResponseMessage>>();

			public List<HttpRequestMessage> Requests { get; } = new List<HttpRequestMessage>();

			public void Enqueue(Func<HttpRequestMessage, HttpResponseMessage> response)
			{
				_responses.Enqueue(response);
			}

			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				Requests.Add(request);
				return Task.FromResult(_responses.Dequeue()(request));
			}
		}

		sealed class RecordingTelemetry : IToolboxTelemetry
		{
			public string SessionId => "extension-session";
			public List<ToolboxTelemetryEvent> Events { get; } = new List<ToolboxTelemetryEvent>();
			public int FlushCount { get; private set; }

			public void Record(ToolboxTelemetryEvent telemetryEvent) => Events.Add(telemetryEvent);

			public Task FlushAsync(TimeSpan timeout, CancellationToken cancellationToken)
			{
				FlushCount++;
				return Task.CompletedTask;
			}

			public ValueTask DisposeAsync() => ValueTask.CompletedTask;
		}

		sealed class ThrowingToolExtensionSource : IToolExtensionSource
		{
			readonly Exception _exception;

			public ThrowingToolExtensionSource(Exception? exception = null)
			{
				_exception = exception ?? new HttpRequestException("offline");
			}

			public IReadOnlyList<ToolExtensionInfo> GetCachedToolExtensions()
				=> throw new InvalidOperationException("Cache must not be read while reporting a thrown source failure.");

			public Task<IReadOnlyList<ToolExtensionInfo>> GetToolExtensionsAsync(CancellationToken cancellationToken)
				=> Task.FromException<IReadOnlyList<ToolExtensionInfo>>(_exception);
		}
	}
}
