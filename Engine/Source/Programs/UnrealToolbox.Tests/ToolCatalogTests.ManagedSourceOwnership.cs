// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[Fact]
		public async Task LegacyGenericSourceBindsToItsLiveMarketplaceWithoutChangingKind()
		{
			ToolId id = new ToolId("legacy-source-binding");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000301"));
			WriteState(new PersistedToolState(id, deploymentId));
			CreateManagedStagingDirectory(id, deploymentId);
			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment();
			ApplyAndFlush(catalog, MakeTool(id, "Other source", latest: latest, source: new ToolSourceInfo(ToolSourceKind.GitHub, "Other")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(ToolSourceKind.Horde, item.Source?.Kind);
			Assert.Null(item.Latest);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
			ApplyAndFlush(catalog, MakeTool(id, "Original source", latest: latest, source: source));
			Assert.Equal(source, item.Source);
			Assert.True(item.IsInstallReady);
		}

		[Fact]
		public async Task VerifiedGenericSourceDoesNotBecomeUnverifiedAfterRestart()
		{
			ToolId id = new ToolId("verified-generic-source");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000302"));
			DirectoryReference directory = CreateManagedStagingDirectory(id, deploymentId);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			await using (ToolCatalog catalog = CreateCatalog())
			{
				catalog.AutoUpdate = false;
				CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(deploymentId, "1.0", directory, new ToolConfig());
				ApplyAndFlush(catalog, MakeTool(id, "Verified source", current: current, source: source));
				await SaveStateAsync(catalog);
			}
			await using ToolCatalog restarted = CreateCatalog();
			restarted.AutoUpdate = false;
			ApplyAndFlush(restarted, MakeTool(id, "Other source", latest: MakeMarketplaceDeployment(), source: new ToolSourceInfo(ToolSourceKind.Horde, "other.example.com")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.Equal(source, item.Source);
			Assert.Null(item.Latest);
			Assert.Null(GetDeploymentTaskOrNull(restarted, id));
		}
	}
}
