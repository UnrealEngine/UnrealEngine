// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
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

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PendingToolboxUpdatePausesAutomaticUpdatesWithoutBlockingManualUpdates(bool updateByHand)
		{
			ToolId id = new ToolId("toolbox-restart-fixture");
			ToolDeploymentId installed = new ToolDeploymentId(BinaryId.Parse("000000000000000000000413"));
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(installed, "1.0", CreateManagedStagingDirectory(id, installed), new ToolConfig());
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment("000000000000000000000414", "2.0");
			ToolUpdatesDeploySettings policy = new ToolUpdatesDeploySettings();
			policy.AutoUpdateAllowed[id.ToString()] = true;
			bool toolboxUpdatePending = true;
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("toolbox-restart-fixture");
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "test", "test"), NullToolLaunchSettingsService.Instance, null, null,
				_configFile, _toolsDir, toolProcessIdProbe: _ => null, toolUpdates: policy, isToolboxUpdatePending: () => toolboxUpdatePending);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(id, "Restart fixture", current: current, source: new ToolSourceInfo(ToolSourceKind.External, "Fixture")));
			await catalog.SetAutoUpdateOverrideAsync(id, true);
			ApplyAndFlush(catalog, MakeTool(id, "Restart fixture", latest: latest, source: new ToolSourceInfo(ToolSourceKind.External, "Fixture")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(GetDeploymentTaskOrNull(catalog, id));
			Assert.NotNull(item.AutoUpdatePolicyReason);
			if (updateByHand)
			{
				item.Install();
			}
			else
			{
				// The restart installs the Toolbox update. The next refresh must then start the tool update.
				toolboxUpdatePending = false;
				Assert.Null(item.AutoUpdatePolicyReason);
				ApplyAndFlush(catalog, MakeTool(id, "Restart fixture", latest: latest, source: new ToolSourceInfo(ToolSourceKind.External, "Fixture")));
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(latest.Id, item.Current?.Id);
			Assert.True(item.AutoUpdateOverride);
		}

		// The pause is checked when an update is queued. A queued update waits for the previous one to stop, and a Toolbox update can be staged in that time.
		[Fact]
		public async Task QueuedAutomaticUpdateDoesNotStartAfterAToolboxUpdateIsStaged()
		{
			ToolId id = new ToolId("toolbox-restart-queue-fixture");
			ToolDeploymentId installed = new ToolDeploymentId(BinaryId.Parse("000000000000000000000415"));
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(installed, "1.0", CreateManagedStagingDirectory(id, installed), new ToolConfig());
			using ManualResetEventSlim firstStarted = new ManualResetEventSlim();
			using ManualResetEventSlim releaseFirst = new ManualResetEventSlim();
			MarketplaceToolDeployment first = MakeMarketplaceDeployment("000000000000000000000416", "2.0", _ =>
			{
				firstStarted.Set();
				releaseFirst.Wait(TimeSpan.FromSeconds(30));
			});
			bool secondStarted = false;
			MarketplaceToolDeployment second = MakeMarketplaceDeployment("000000000000000000000417", "3.0", _ => secondStarted = true);
			ToolUpdatesDeploySettings policy = new ToolUpdatesDeploySettings();
			policy.AutoUpdateAllowed[id.ToString()] = true;
			bool toolboxUpdatePending = false;
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("toolbox-restart-queue-fixture");
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "test", "test"), NullToolLaunchSettingsService.Instance, null, null,
				_configFile, _toolsDir, toolProcessIdProbe: _ => null, toolUpdates: policy, isToolboxUpdatePending: () => toolboxUpdatePending);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(id, "Restart queue fixture", current: current, source: new ToolSourceInfo(ToolSourceKind.External, "Fixture")));
			await catalog.SetAutoUpdateOverrideAsync(id, true);
			ApplyAndFlush(catalog, MakeTool(id, "Restart queue fixture", latest: first, source: new ToolSourceInfo(ToolSourceKind.External, "Fixture")));
			Assert.True(firstStarted.Wait(TimeSpan.FromSeconds(30)));
			object running = GetDeploymentTask(catalog, id);

			ApplyAndFlush(catalog, MakeTool(id, "Restart queue fixture", latest: second, source: new ToolSourceInfo(ToolSourceKind.External, "Fixture")));
			object queued = GetDeploymentTask(catalog, id);
			Assert.NotSame(running, queued);
			toolboxUpdatePending = true;
			releaseFirst.Set();
			await WaitForDeploymentTaskAsync(queued);
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.False(secondStarted);
			Assert.NotEqual(second.Id, item.Current?.Id);
			Assert.Null(item.Pending);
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
