// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[Theory]
		[InlineData(false, true, false)]
		[InlineData(true, false, false)]
		[InlineData(true, true, true)]
		public async Task DeploymentPolicyControlsManagedAutomaticUpdatesWithoutChangingManualUpdates(bool enabled, bool approved, bool expectedAutomatic)
		{
			ToolId id = new ToolId("managed-policy-fixture");
			ToolDeploymentId installed = new ToolDeploymentId(BinaryId.Parse("000000000000000000000411"));
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(installed, "1.0", CreateManagedStagingDirectory(id, installed), new ToolConfig());
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment("000000000000000000000412", "2.0");
			ToolUpdatesDeploySettings policy = new ToolUpdatesDeploySettings { AutoUpdateEnabled = enabled };
			policy.AutoUpdateAllowed[id.ToString()] = approved;
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("managed-policy-fixture");
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "test", "test"), NullToolLaunchSettingsService.Instance, null, null,
				_configFile, _toolsDir, toolProcessIdProbe: _ => null, toolUpdates: policy);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(id, "Policy fixture", current: current, source: new ToolSourceInfo(ToolSourceKind.External, "Fixture")));
			await catalog.SetAutoUpdateOverrideAsync(id, true);
			ApplyAndFlush(catalog, MakeTool(id, "Policy fixture", latest: latest, source: new ToolSourceInfo(ToolSourceKind.External, "Fixture")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(item.AutoUpdateOverride);
			if (!expectedAutomatic)
			{
				Assert.Null(GetDeploymentTaskOrNull(catalog, id));
				Assert.NotNull(item.AutoUpdatePolicyReason);
				item.Install();
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(latest.Id, item.Current?.Id);
			Assert.True(item.AutoUpdateOverride);
		}

		[Fact]
		public async Task LegacyOwnerUpdateCannotFallThroughToRemoval()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner();
			runner.Handle.Exit.SetResult(0);
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Update, descriptor.Revision,
				confirmedRemoval: true, expectedSnapshotKey: item.ToolOwned?.SnapshotKey));
			Assert.Equal(0, runner.AwaitableStarts);
			Assert.Empty(runner.Detached);
			Assert.Equal(0, (int)ExternalToolOperationKind.Install);
			Assert.Equal(1, (int)ExternalToolOperationKind.Remove);
		}
	}
}
