// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO.Compression;
using System.Net;
using System.Net.Http.Headers;
using System.Net.Http.Json;
using System.Text;
using System.Text.Json;
using EpicGames.Horde;
using EpicGames.Horde.Server;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Tools;
using HordeServer.Acls;
using HordeServer.Configuration;
using HordeServer.Plugins;
using HordeServer.Server;
using HordeServer.ServiceAccounts;
using HordeServer.Storage;
using HordeServer.Tools;
using HordeServer.Users;
using HordeServer.Utilities;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;

namespace HordeServer.Tests.Tools;

[TestClass]
public class ToolsControllerTests
{
	static readonly JsonSerializerOptions s_jsonOptions = CreateJsonOptions();

	static JsonSerializerOptions CreateJsonOptions()
	{
		JsonSerializerOptions options = new JsonSerializerOptions();
		HordeHttpClient.ConfigureJsonSerializer(options);
		return options;
	}

	[TestMethod]
	public async Task DownloadToolWithAclAsync()
	{
		AclEntryConfig aclEntryConfig = new(HordeClaims.AgentDedicatedRoleClaim, [ToolAclAction.DownloadTool]);
		ToolId toolId = new("foo");

		PluginCollection pluginCollection = new PluginCollection();
		pluginCollection.Add<AnalyticsPlugin>();
		pluginCollection.Add<BuildPlugin>();
		pluginCollection.Add<ComputePlugin>();
		pluginCollection.Add<StoragePlugin>();

		StorageConfig storageConfig = new StorageConfig();
		storageConfig.Backends.Clear();
		storageConfig.Backends.Add(new BackendConfig { Id = new BackendId("tools-backend"), Type = StorageBackendType.Memory });
		storageConfig.Namespaces.Clear();
		storageConfig.Namespaces.Add(new NamespaceConfig { Id = ToolConfig.DefaultNamespaceId, Backend = new BackendId("tools-backend") });

		ToolsConfig toolsConfig = new ToolsConfig();
		toolsConfig.Tools.Add(new ToolConfig(toolId) { Name = "Foo", Description = "This is foo", Acl = new AclConfig() { Entries = [aclEntryConfig] }, Public = false });

		GlobalConfig globalConfig = new();
		globalConfig.Plugins.AddStorageConfig(storageConfig);
		globalConfig.Plugins.AddToolsConfig(toolsConfig);

		ServerSettings serverSettings = new() { AuthMethod = AuthMethod.Horde };
		globalConfig.PostLoad(serverSettings, pluginCollection.LoadedPlugins, Array.Empty<IDefaultAclModifier>());

		Dictionary<string, string> settings = new() { { "Horde:AuthMethod", AuthMethod.Horde.ToString() } };
		await using FakeHordeWebApp app = new(settings: settings);

		ConfigService configService = app.ServiceProvider.GetRequiredService<ConfigService>();
		IToolCollection tools = app.ServiceProvider.GetRequiredService<IToolCollection>();
		IServiceAccountCollection serviceAccounts = app.ServiceProvider.GetRequiredService<IServiceAccountCollection>();

		configService.OverrideConfig(globalConfig);

		List<IUserClaim> claims = [new UserClaim("http://epicgames.com/ue/horde/role", "agent")];
		(IServiceAccount _, string token) = await serviceAccounts.CreateAsync(new CreateServiceAccountOptions("myName", "myDesc", claims));

		// Create tool and deployment
		using MemoryStream ms = new(await ToolTests.CreateZipFileDataAsync("foo.txt", "foo content"));
		ITool? tool = await tools.GetAsync(toolId);
		Assert.IsNotNull(tool);
		tool = await tool.CreateDeploymentAsync(new ToolDeploymentConfig() { Version = "1" }, ms);
		await app.ServiceProvider.GetRequiredService<ToolService>().TickAsync(CancellationToken.None);

		HttpClient client = app.CreateHttpClient();
		using HttpRequestMessage req = new(HttpMethod.Get, $"/api/v1/tools/{toolId.Id}?action=download");
		req.Headers.Authorization = new AuthenticationHeaderValue("ServiceAccount", token);
		HttpResponseMessage res = await client.SendAsync(req);
		Assert.AreEqual(HttpStatusCode.OK, res.StatusCode);
	}

	[TestMethod]
	public async Task DownloadTarZstdAsync()
	{
		ToolId toolId = new("foo");
		await using FakeHordeWebApp app = await CreatePublicToolAppAsync(toolId, await ToolTests.CreateZipFileDataAsync([("one.txt", "first", false), ("two.txt", "second", false)]));

		HttpClient client = app.CreateHttpClient();
		HttpResponseMessage res = await client.GetAsync(new Uri($"/api/v1/tools/{toolId.Id}?action=download&format=tar.zst", UriKind.Relative));

		Assert.AreEqual(HttpStatusCode.OK, res.StatusCode);
		Assert.AreEqual("application/zstd", res.Content.Headers.ContentType?.MediaType);
		Assert.IsNotNull(res.Content.Headers.ContentLength);

		byte[] body = await res.Content.ReadAsByteArrayAsync();
		Assert.AreEqual(res.Content.Headers.ContentLength!.Value, (long)body.Length);

		List<ToolTests.TarEntryInfo> entries = await ToolTests.ReadArchiveAsync(body);
		Assert.AreEqual(2, entries.Count);
		Assert.AreEqual("first", Encoding.UTF8.GetString(entries.First(x => x.Name == "one.txt").Data));
		Assert.AreEqual("second", Encoding.UTF8.GetString(entries.First(x => x.Name == "two.txt").Data));
	}

	[TestMethod]
	public async Task DownloadDefaultsToZipAsync()
	{
		ToolId toolId = new("foo");
		await using FakeHordeWebApp app = await CreatePublicToolAppAsync(toolId, await ToolTests.CreateZipFileDataAsync([("one.txt", "first", false), ("two.txt", "second", false)]));

		HttpClient client = app.CreateHttpClient();
		HttpResponseMessage res = await client.GetAsync(new Uri($"/api/v1/tools/{toolId.Id}?action=download", UriKind.Relative));

		Assert.AreEqual(HttpStatusCode.OK, res.StatusCode);
		Assert.AreEqual("application/zip", res.Content.Headers.ContentType?.MediaType);
	}

	[TestMethod]
	public async Task DownloadZipServesPrecomputedZipAsync()
	{
		ToolId toolId = new("foo");
		await using FakeHordeWebApp app = await CreatePublicToolAppAsync(toolId, await ToolTests.CreateZipFileDataAsync([("one.txt", "first", false), ("two.txt", "second", false)]));

		ITool? tool = await app.ServiceProvider.GetRequiredService<IToolCollection>().GetAsync(toolId);
		Assert.IsNotNull(tool);
		ToolDeploymentId deploymentId = tool.Deployments[^1].Id;
		byte[] storedData = await tool.GetStorageBackend().ReadBytesAsync(new BlobLocator($"{toolId}/{deploymentId}/zip"));

		// Zip downloads are returned as the response body unless a redirect is asked for, whichever way the
		// deployment is selected. The memory backend cannot redirect, so asking for one streams it too.
		HttpClient client = app.CreateHttpClient();
		foreach (string url in new[] { $"/api/v1/tools/{toolId.Id}?action=download", $"/api/v1/tools/{toolId.Id}?action=zip", $"/api/v1/tools/{toolId.Id}?action=download&format=zip", $"/api/v1/tools/{toolId.Id}/deployments?action=download", $"/api/v1/tools/{toolId.Id}/deployments/{deploymentId}?action=zip&redirect=false", $"/api/v1/tools/{toolId.Id}/deployments/{deploymentId}?action=zip&redirect=true" })
		{
			HttpResponseMessage res = await client.GetAsync(new Uri(url, UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.OK, res.StatusCode);
			Assert.AreEqual("application/zip", res.Content.Headers.ContentType?.MediaType);
			Assert.AreEqual((long)storedData.Length, res.Content.Headers.ContentLength);
			byte[] body = await res.Content.ReadAsByteArrayAsync();
			Assert.IsTrue(storedData.AsSpan().SequenceEqual(body));
		}
	}

	[TestMethod]
	public async Task DownloadZipWithoutPrecomputedZipIsBuiltAsync()
	{
		ToolId toolId = new("foo");
		await using FakeHordeWebApp app = await CreatePublicToolAppAsync(toolId, await ToolTests.CreateZipFileDataAsync([("one.txt", "first", false), ("two.txt", "second", false)]), buildArchive: false);
		app.ServiceProvider.GetRequiredService<IOptions<ToolsServerConfig>>().Value.EnablePrecomputedToolZips = false;
		await app.ServiceProvider.GetRequiredService<ToolService>().TickAsync(CancellationToken.None);

		HttpClient client = app.CreateHttpClient();
		HttpResponseMessage res = await client.GetAsync(new Uri($"/api/v1/tools/{toolId.Id}?action=download", UriKind.Relative));
		Assert.AreEqual(HttpStatusCode.OK, res.StatusCode);
		Assert.AreEqual("application/zip", res.Content.Headers.ContentType?.MediaType);

		using ZipArchive archive = new(new MemoryStream(await res.Content.ReadAsByteArrayAsync()), ZipArchiveMode.Read);
		CollectionAssert.AreEquivalent(new[] { "one.txt", "two.txt" }, archive.Entries.Select(x => x.FullName).ToArray());
	}

	[TestMethod]
	public async Task DownloadSingleFileToolIsUnaffectedAsync()
	{
		ToolId toolId = new("foo");
		await using FakeHordeWebApp app = await CreatePublicToolAppAsync(toolId, await ToolTests.CreateZipFileDataAsync("only.txt", "just me"));

		HttpClient client = app.CreateHttpClient();
		HttpResponseMessage res = await client.GetAsync(new Uri($"/api/v1/tools/{toolId.Id}?action=download", UriKind.Relative));

		// A single-file deployment is still served as the bare file rather than an archive
		Assert.AreEqual(HttpStatusCode.OK, res.StatusCode);
		Assert.AreEqual("text/plain", res.Content.Headers.ContentType?.MediaType);
		Assert.AreEqual("just me", await res.Content.ReadAsStringAsync());
	}

	[TestMethod]
	public async Task DownloadSingleFileToolAsTarZstdAsync()
	{
		ToolId toolId = new("foo");
		await using FakeHordeWebApp app = await CreatePublicToolAppAsync(toolId, await ToolTests.CreateZipFileDataAsync("only.txt", "just me"));

		HttpClient client = app.CreateHttpClient();
		HttpResponseMessage res = await client.GetAsync(new Uri($"/api/v1/tools/{toolId.Id}?action=download&format=tar.zst", UriKind.Relative));

		// Asking for an archive always gives an archive, even when the deployment holds a single file
		Assert.AreEqual(HttpStatusCode.OK, res.StatusCode);
		Assert.AreEqual("application/zstd", res.Content.Headers.ContentType?.MediaType);

		List<ToolTests.TarEntryInfo> entries = await ToolTests.ReadArchiveAsync(await res.Content.ReadAsByteArrayAsync());
		Assert.AreEqual(1, entries.Count);
		Assert.AreEqual("only.txt", entries[0].Name);
	}

	[TestMethod]
	public async Task DownloadTarZstdAcceptsFormatAliasesAsync()
	{
		ToolId toolId = new("foo");
		await using FakeHordeWebApp app = await CreatePublicToolAppAsync(toolId, await ToolTests.CreateZipFileDataAsync([("one.txt", "first", false), ("two.txt", "second", false)]));

		HttpClient client = app.CreateHttpClient();

		foreach (string spelling in new[] { "tar.zst", "tarzst", "tar.zstd", "TarZstd", "TAR.ZST" })
		{
			HttpResponseMessage res = await client.GetAsync(new Uri($"/api/v1/tools/{toolId.Id}?action=download&format={spelling}", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.OK, res.StatusCode);
			Assert.AreEqual("application/zstd", res.Content.Headers.ContentType?.MediaType);
		}
	}

	[TestMethod]
	public async Task DownloadRejectsUnknownFormatAsync()
	{
		ToolId toolId = new("foo");
		await using FakeHordeWebApp app = await CreatePublicToolAppAsync(toolId, await ToolTests.CreateZipFileDataAsync("only.txt", "just me"));

		HttpClient client = app.CreateHttpClient();
		HttpResponseMessage res = await client.GetAsync(new Uri($"/api/v1/tools/{toolId.Id}?action=download&format=bogus", UriKind.Relative));

		// An unrecognised format must fail rather than quietly serving a different one
		Assert.AreEqual(HttpStatusCode.BadRequest, res.StatusCode);
	}

	[TestMethod]
	public async Task DownloadBeforeDeploymentIsReadyAsync()
	{
		ToolId toolId = new("foo");
		await using FakeHordeWebApp app = await CreatePublicToolAppAsync(toolId, await ToolTests.CreateZipFileDataAsync("one.txt", "first"), buildArchive: false);

		ITool? tool = await app.ServiceProvider.GetRequiredService<IToolCollection>().GetAsync(toolId);
		Assert.IsNotNull(tool);
		ToolDeploymentId deploymentId = tool.Deployments[^1].Id;

		// Nothing is published yet, whichever way the deployment is selected, and no archive is built for the request
		HttpClient client = app.CreateHttpClient();
		foreach (string url in new[] { $"/api/v1/tools/{toolId.Id}?action=download&format=tar.zst", $"/api/v1/tools/{toolId.Id}/deployments?action=download", $"/api/v1/tools/{toolId.Id}/deployments/{deploymentId}?action=zip" })
		{
			HttpResponseMessage res = await client.GetAsync(new Uri(url, UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.ServiceUnavailable, res.StatusCode);
			Assert.IsNotNull(res.Headers.RetryAfter);
		}

		await app.ServiceProvider.GetRequiredService<ToolService>().TickAsync(CancellationToken.None);

		HttpResponseMessage readyRes = await client.GetAsync(new Uri($"/api/v1/tools/{toolId.Id}?action=download&format=tar.zst", UriKind.Relative));
		Assert.AreEqual(HttpStatusCode.OK, readyRes.StatusCode);
	}

	[TestMethod]
	public async Task PendingDeploymentIsHiddenFromClientsAsync()
	{
		ToolId toolId = new("foo");
		await using FakeHordeWebApp app = await CreatePublicToolAppAsync(toolId, await ToolTests.CreateZipFileDataAsync("one.txt", "first"));

		ITool? tool = await app.ServiceProvider.GetRequiredService<IToolCollection>().GetAsync(toolId);
		Assert.IsNotNull(tool);
		using (MemoryStream stream = new(await ToolTests.CreateZipFileDataAsync("one.txt", "second")))
		{
			tool = await tool.CreateDeploymentAsync(new ToolDeploymentConfig() { Version = "2" }, stream);
			Assert.IsNotNull(tool);
		}

		HttpClient client = app.CreateHttpClient();
		foreach (string url in new[] { $"/api/v1/tools/{toolId.Id}?action=download&format=tar.zst", $"/api/v1/tools/{toolId.Id}/deployments?phase=0&action=download&format=tar.zst" })
		{
			HttpResponseMessage res = await client.GetAsync(new Uri(url, UriKind.Relative));
			List<ToolTests.TarEntryInfo> entries = await ToolTests.ReadArchiveAsync(await res.Content.ReadAsByteArrayAsync());
			Assert.AreEqual("first", Encoding.UTF8.GetString(entries.Single().Data));
		}

		GetToolsSummaryResponse? summary = await client.GetFromJsonAsync<GetToolsSummaryResponse>(new Uri("/api/v1/tools", UriKind.Relative), s_jsonOptions);
		Assert.AreEqual("1", summary?.Tools.Single(x => x.Id == toolId).Version);

		// Clients which predate preparation download the last listed deployment, so only management clients see it
		GetToolResponse? info = await client.GetFromJsonAsync<GetToolResponse>(new Uri($"/api/v1/tools/{toolId.Id}", UriKind.Relative), s_jsonOptions);
		Assert.AreEqual("1", info?.Deployments.Single().Version);

		info = await client.GetFromJsonAsync<GetToolResponse>(new Uri($"/api/v1/tools/{toolId.Id}?includeUnready=true", UriKind.Relative), s_jsonOptions);
		Assert.AreEqual(ToolDeploymentPreparation.Pending, info?.Deployments[^1].Preparation);

		// Naming the pending deployment is never answered with a different one
		HttpResponseMessage pendingRes = await client.GetAsync(new Uri($"/api/v1/tools/{toolId.Id}/deployments/{tool.Deployments[^1].Id}?action=download&format=tar.zst", UriKind.Relative));
		Assert.AreEqual(HttpStatusCode.ServiceUnavailable, pendingRes.StatusCode);
	}

	static async Task<FakeHordeWebApp> CreatePublicToolAppAsync(ToolId toolId, byte[] zipData, bool buildArchive = true)
	{
		PluginCollection pluginCollection = new PluginCollection();
		pluginCollection.Add<AnalyticsPlugin>();
		pluginCollection.Add<BuildPlugin>();
		pluginCollection.Add<ComputePlugin>();
		pluginCollection.Add<StoragePlugin>();

		StorageConfig storageConfig = new StorageConfig();
		storageConfig.Backends.Clear();
		storageConfig.Backends.Add(new BackendConfig { Id = new BackendId("tools-backend"), Type = StorageBackendType.Memory });
		storageConfig.Namespaces.Clear();
		storageConfig.Namespaces.Add(new NamespaceConfig { Id = ToolConfig.DefaultNamespaceId, Backend = new BackendId("tools-backend") });

		ToolsConfig toolsConfig = new ToolsConfig();
		toolsConfig.Tools.Add(new ToolConfig(toolId) { Name = "Foo", Description = "This is foo", Public = true });

		GlobalConfig globalConfig = new();
		globalConfig.Plugins.AddStorageConfig(storageConfig);
		globalConfig.Plugins.AddToolsConfig(toolsConfig);

		ServerSettings serverSettings = new() { AuthMethod = AuthMethod.Horde };
		globalConfig.PostLoad(serverSettings, pluginCollection.LoadedPlugins, Array.Empty<IDefaultAclModifier>());

		Dictionary<string, string> settings = new() { { "Horde:AuthMethod", AuthMethod.Horde.ToString() } };
		FakeHordeWebApp app = new(settings: settings);

		try
		{
			ConfigService configService = app.ServiceProvider.GetRequiredService<ConfigService>();
			configService.OverrideConfig(globalConfig);

			IToolCollection tools = app.ServiceProvider.GetRequiredService<IToolCollection>();
			ITool? tool = await tools.GetAsync(toolId);
			Assert.IsNotNull(tool);

			using MemoryStream stream = new(zipData);
			tool = await tool.CreateDeploymentAsync(new ToolDeploymentConfig() { Version = "1" }, stream);
			Assert.IsNotNull(tool);

			if (buildArchive)
			{
				await app.ServiceProvider.GetRequiredService<ToolService>().TickAsync(CancellationToken.None);
			}

			return app;
		}
		catch
		{
			await app.DisposeAsync();
			throw;
		}
	}
}
