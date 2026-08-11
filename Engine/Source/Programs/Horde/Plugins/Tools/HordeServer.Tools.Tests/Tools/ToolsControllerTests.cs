// Copyright Epic Games, Inc. All Rights Reserved.

using System.Net;
using System.Net.Http.Headers;
using System.Text;
using EpicGames.Horde.Server;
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

namespace HordeServer.Tests.Tools;

[TestClass]
public class ToolsControllerTests
{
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
	public async Task DownloadTarZstdBeforeArchiveIsBuiltAsync()
	{
		ToolId toolId = new("foo");
		await using FakeHordeWebApp app = await CreatePublicToolAppAsync(toolId, await ToolTests.CreateZipFileDataAsync([("one.txt", "first", false), ("two.txt", "second", false)]), buildArchive: false);

		HttpClient client = app.CreateHttpClient();
		HttpResponseMessage res = await client.GetAsync(new Uri($"/api/v1/tools/{toolId.Id}?action=download&format=tar.zst", UriKind.Relative));

		// Archives are built out of band, so a download which arrives first is served an archive assembled for
		// the request instead of waiting for the precomputed one
		Assert.AreEqual(HttpStatusCode.OK, res.StatusCode);
		Assert.AreEqual("application/zstd", res.Content.Headers.ContentType?.MediaType);

		List<ToolTests.TarEntryInfo> entries = await ToolTests.ReadArchiveAsync(await res.Content.ReadAsByteArrayAsync());
		Assert.AreEqual(2, entries.Count);
		Assert.AreEqual("first", Encoding.UTF8.GetString(entries.First(x => x.Name == "one.txt").Data));
		Assert.AreEqual("second", Encoding.UTF8.GetString(entries.First(x => x.Name == "two.txt").Data));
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
