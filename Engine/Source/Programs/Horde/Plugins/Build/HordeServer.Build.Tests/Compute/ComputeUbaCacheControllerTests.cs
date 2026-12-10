// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Compute;
using EpicGames.Horde.Compute.Clients;
using HordeServer.Acls;
using HordeServer.Plugins;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;

namespace HordeServer.Tests.Compute
{
	/// <summary>
	/// UBA cache requests over HTTP, through the same client class UnrealBuildTool uses
	/// </summary>
	[TestClass]
	public class ComputeUbaCacheControllerTests
	{
		static readonly ClusterId s_cluster = new("default");

		static FakeHordeWebApp CreateApp(UbaComputeClusterConfig? uba)
		{
			FakeHordeWebApp app = new();
			ComputeConfig computeConfig = app.ServiceProvider.GetRequiredService<IOptionsMonitor<ComputeConfig>>().CurrentValue;
			computeConfig.Clusters = [new ComputeClusterConfig { Id = s_cluster, Uba = uba }];
			computeConfig.PostLoad(new PluginConfigOptions(ConfigVersion.Latest, Enumerable.Empty<IPluginConfig>(), new AclConfig()));
			return app;
		}

		[TestMethod]
		public async Task UnconfiguredClusterReturnsNoCacheAsync()
		{
			await using FakeHordeWebApp app = CreateApp(null);
			using HttpClient http = app.CreateHttpClient();
			using ServerComputeClient client = new(http, NullLogger.Instance);

			UbaConfig config = await client.AllocateUbaCacheServerAsync(s_cluster);
			Assert.AreEqual(String.Empty, config.CacheEndpoint);
			Assert.AreEqual(String.Empty, config.CacheSessionKey);
			Assert.IsFalse(config.WriteAccess);
		}

		[TestMethod]
		public void IncompleteUbaConfigIsRejectedOnLoad()
		{
			ComputeClusterConfig partial = new() { Uba = new UbaComputeClusterConfig { CacheEndpoint = "localhost:7009" } };
			Assert.ThrowsExactly<InvalidDataException>(() => partial.PostLoad(new AclConfig()));

			ComputeClusterConfig twoOfThree = new() { Uba = new UbaComputeClusterConfig { CacheEndpoint = "a:1", CacheHttpEndpoint = "a:2", CacheHttpCrypto = "" } };
			Assert.ThrowsExactly<InvalidDataException>(() => twoOfThree.PostLoad(new AclConfig()));
		}

		[TestMethod]
		public void EmptyOrCompleteUbaConfigIsAcceptedOnLoad()
		{
			new ComputeClusterConfig().PostLoad(new AclConfig());
			new ComputeClusterConfig { Uba = new UbaComputeClusterConfig() }.PostLoad(new AclConfig());
			new ComputeClusterConfig { Uba = new UbaComputeClusterConfig { CacheEndpoint = "a:1", CacheHttpEndpoint = "a:2", CacheHttpCrypto = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" } }.PostLoad(new AclConfig());
		}
	}
}
