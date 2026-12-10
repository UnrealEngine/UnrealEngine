// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[Theory]
		[InlineData("named", true)]
		[InlineData("terminal", false)]
		[InlineData("multiple", false)]
		[InlineData("workspace", false)]
		public async Task ValidManagedRunProfilesPreserveRuntimePolling(string profile, bool identifiable)
		{
			await using ToolCatalog catalog = CreateExternalCatalog(runtimeProbe: (paths, _) => paths.ToDictionary(path => path, _ => ToolRuntimeStatus.NotRunning));
			ToolCommand leaf = new ToolCommand { Name = "Selected profile", FileName = "Tool.exe", LaunchHelper = profile == "terminal" ? "terminal" : null, WorkspaceTool = profile == "workspace" };
			ToolCommand command = profile == "multiple" ? new ToolCommand { Children = new List<ToolCommand> { leaf, new ToolCommand { Name = "Other profile", FileName = "Other.exe" } } } : leaf;
			CurrentToolDeploymentInfo current = MakeCurrent(config: new ToolConfig { RunCommand = command });
			File.WriteAllText(Path.Combine(Assert.IsType<DirectoryReference>(current.Dir).FullName, "Tool.exe"), "application fixture");
			ApplyAndFlush(catalog, MakeTool(new ToolId("runtime-profiles"), "Runtime profiles", current: current));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			catalog.RefreshRuntimeStatuses();
			catalog.UpdateMainThread();
			Assert.Equal(identifiable ? ToolRuntimeStatus.NotRunning : ToolRuntimeStatus.Unknown, item.RuntimeStatus);
			leaf.Name = "Changed profile";
			Assert.Equal(ToolRuntimeStatus.Unknown, item.RuntimeStatus);
			catalog.RefreshRuntimeStatuses();
			catalog.UpdateMainThread();
			Assert.Equal(identifiable ? ToolRuntimeStatus.NotRunning : ToolRuntimeStatus.Unknown, item.RuntimeStatus);
		}

		[Fact]
		public async Task RuntimeStatusChangesDoNotChangeExternalInstallationEvidence()
		{
			ToolRuntimeStatus observed = ToolRuntimeStatus.Running;
			int scans = 0;
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			await using ToolCatalog catalog = CreateExternalCatalog(runtimeProbe: (paths, _) =>
			{
				scans++;
				Assert.Equal(descriptor.ExternalInstallation!.ExecutablePath, Assert.Single(paths));
				return paths.ToDictionary(path => path, _ => observed);
			});
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			ExternalToolObservation installation = item.ToolOwned!.Observation;
			Assert.Equal(ToolRuntimeStatus.Unknown, item.RuntimeStatus);
			foreach (ToolRuntimeStatus status in new[] { ToolRuntimeStatus.Running, ToolRuntimeStatus.NotRunning, ToolRuntimeStatus.Unknown })
			{
				observed = status;
				catalog.RefreshRuntimeStatuses();
				catalog.UpdateMainThread();
				Assert.Equal(status, item.RuntimeStatus);
				Assert.Same(installation, item.ToolOwned!.Observation);
				Assert.True(item.ToolOwned.CanLaunch);
				Assert.False(item.ToolOwned.IsProcessRunning);
			}
			Assert.Equal(3, scans);
		}

		[Fact]
		public async Task RuntimeProbeFailureCannotLookStoppedOrBlockExternalLaunch()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			await using ToolCatalog catalog = CreateExternalCatalog(runtimeProbe: (_, _) => throw new UnauthorizedAccessException());
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.RefreshRuntimeStatuses();
			catalog.UpdateMainThread();
			Assert.Equal(ToolRuntimeStatus.Unknown, item.RuntimeStatus);
			Assert.True(item.ToolOwned!.CanLaunch);
			Assert.False(item.ToolOwned.IsBusy);
		}

		[Fact]
		public async Task RuntimeChangesReachTheUiOnlyThroughTheMainThreadSnapshot()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			ToolCatalog catalog;
			SynchronizationContext.SetSynchronizationContext(new SuppressingSynchronizationContext());
			try
			{
				catalog = CreateExternalCatalog(runtimeProbe: (paths, _) => paths.ToDictionary(path => path, _ => ToolRuntimeStatus.Running));
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(null);
			}
			await using (catalog)
			{
				ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				await item.RefreshStatusAsync(CancellationToken.None);
				catalog.UpdateMainThread();
				Assert.Equal(ToolRuntimeStatus.Unknown, item.RuntimeStatus);
				await Task.Run(() => catalog.RefreshRuntimeStatuses());
				Assert.Equal(ToolRuntimeStatus.Unknown, item.RuntimeStatus);
				catalog.UpdateMainThread();
				Assert.Equal(ToolRuntimeStatus.Running, item.RuntimeStatus);
			}
		}

		[Fact]
		public async Task RuntimeEvidenceDoesNotSurviveRestart()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			await using (ToolCatalog catalog = CreateExternalCatalog(runtimeProbe: (paths, _) => paths.ToDictionary(path => path, _ => ToolRuntimeStatus.Running)))
			{
				ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				await item.RefreshStatusAsync(CancellationToken.None);
				catalog.RefreshRuntimeStatuses();
				catalog.UpdateMainThread();
				Assert.Equal(ToolRuntimeStatus.Running, item.RuntimeStatus);
			}
			Assert.DoesNotContain("runtimeObservation", File.ReadAllText(_configFile.FullName), StringComparison.OrdinalIgnoreCase);
			await using ToolCatalog reloaded = CreateExternalCatalog();
			Assert.Equal(ToolRuntimeStatus.Unknown, Assert.Single(((IToolCatalog)reloaded).Items).RuntimeStatus);
		}

		[Theory]
		[InlineData("Tool.exe", true)]
		[InlineData("Run.cmd", false)]
		[InlineData("dotnet", false)]
		public async Task RuntimeIdentityUsesTheManagedExecutableWithoutMistakingAHostForTheTool(string command, bool identifiable)
		{
			int scans = 0;
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("runtime-test");
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance,
				null, null, _configFile, _toolsDir, runtimeProbe: (paths, _) =>
				{
					scans++;
					return paths.ToDictionary(path => path, _ => ToolRuntimeStatus.Running);
				});
			CurrentToolDeploymentInfo current = MakeCurrent(config: new ToolConfig { RunCommand = new ToolCommand { FileName = command } });
			DirectoryReference directory = Assert.IsType<DirectoryReference>(current.Dir);
			File.WriteAllText(Path.Combine(directory.FullName, command), "application fixture");
			ApplyAndFlush(catalog, MakeTool(new ToolId("runtime-managed"), "Runtime managed", current: current));
			catalog.RefreshRuntimeStatuses();
			catalog.UpdateMainThread();
			Assert.Equal(identifiable ? ToolRuntimeStatus.Running : ToolRuntimeStatus.Unknown, Assert.Single(((IToolCatalog)catalog).Items).RuntimeStatus);
			Assert.Equal(identifiable ? 1 : 0, scans);
		}

		[Fact]
		public async Task RuntimeScanCombinesExternalAndManagedToolsAndDeduplicatesExecutables()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			CurrentToolDeploymentInfo current = MakeCurrent(config: new ToolConfig { RunCommand = new ToolCommand { FileName = "Managed.exe" } });
			string executable = Path.Combine(Assert.IsType<DirectoryReference>(current.Dir).FullName, "Managed.exe");
			File.WriteAllText(executable, "application fixture");
			int scans = 0;
			await using ToolCatalog catalog = CreateExternalCatalog(runtimeProbe: (paths, _) =>
			{
				scans++;
				Assert.Equal(2, paths.Count);
				return paths.ToDictionary(path => path, path => path == executable ? ToolRuntimeStatus.NotRunning : ToolRuntimeStatus.Running);
			});
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor),
				MakeTool(new ToolId("runtime-managed-one"), "Managed one", current: current),
				MakeTool(new ToolId("runtime-managed-two"), "Managed two", current: current));
			IToolCatalogItem external = ((IToolCatalog)catalog).Items.Single(item => item.ToolOwned != null);
			await external.RefreshStatusAsync(CancellationToken.None);
			catalog.RefreshRuntimeStatuses();
			catalog.UpdateMainThread();
			Assert.Equal(1, scans);
			Assert.Equal(ToolRuntimeStatus.Running, external.RuntimeStatus);
			Assert.All(((IToolCatalog)catalog).Items.Where(item => item.ToolOwned == null), item => Assert.Equal(ToolRuntimeStatus.NotRunning, item.RuntimeStatus));
		}

		[Fact]
		public async Task ManagedRuntimeScanRejectsAnExecutableResolvedBeforeItsEnvironmentChanged()
		{
			string variable = "TOOLBOX_RUNTIME_FIXTURE_" + Guid.NewGuid().ToString("N");
			CurrentToolDeploymentInfo current = MakeCurrent(config: new ToolConfig { RunCommand = new ToolCommand { FileName = "%" + variable + "%" } });
			DirectoryReference directory = Assert.IsType<DirectoryReference>(current.Dir);
			string first = Path.Combine(directory.FullName, "FirstManaged.exe");
			string second = Path.Combine(directory.FullName, "SecondManaged.exe");
			File.WriteAllText(first, "first fixture");
			File.WriteAllText(second, "second fixture");
			Environment.SetEnvironmentVariable(variable, first);
			try
			{
				List<string[]> scannedPaths = new List<string[]>();
				await using ToolCatalog catalog = CreateExternalCatalog(runtimeProbe: (paths, _) =>
				{
					scannedPaths.Add(paths.ToArray());
					Environment.SetEnvironmentVariable(variable, second);
					return paths.ToDictionary(path => path, _ => ToolRuntimeStatus.Running);
				});
				ApplyAndFlush(catalog, MakeTool(new ToolId("runtime-environment"), "Runtime environment", current: current));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				catalog.RefreshRuntimeStatuses();
				catalog.UpdateMainThread();
				Assert.Equal(first, Assert.Single(Assert.Single(scannedPaths)));
				Assert.Equal(ToolRuntimeStatus.Unknown, item.RuntimeStatus);
				catalog.RefreshRuntimeStatuses();
				catalog.UpdateMainThread();
				Assert.Equal(2, scannedPaths.Count);
				Assert.Equal(second, Assert.Single(scannedPaths[1]));
				Assert.Equal(ToolRuntimeStatus.Running, item.RuntimeStatus);
			}
			finally
			{
				Environment.SetEnvironmentVariable(variable, null);
			}
		}

		[Fact]
		public async Task RuntimeScanCannotPublishEvidenceForAReplacedIntegration()
		{
			Action? duringScan = null;
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			await using ToolCatalog catalog = CreateExternalCatalog(runtimeProbe: (paths, _) =>
			{
				duringScan?.Invoke();
				return paths.ToDictionary(path => path, _ => ToolRuntimeStatus.Running);
			});
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);
			ToolOwnedToolDescriptor replacement = CreateExternalDescriptor(revision: "integration-2");
			duringScan = () => ApplyAndFlush(catalog, ExternalMarketplaceTool(replacement));
			catalog.RefreshRuntimeStatuses();
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			Assert.Equal("integration-2", item.ToolOwned!.Revision);
			Assert.Equal(ToolRuntimeStatus.Unknown, item.RuntimeStatus);
			duringScan = null;
			catalog.RefreshRuntimeStatuses();
			catalog.UpdateMainThread();
			Assert.Equal(ToolRuntimeStatus.Running, item.RuntimeStatus);
		}

		[Fact]
		public async Task RuntimeMonitorCancelsItsInFlightProbeBeforeCatalogShutdownCompletes()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			MarketplaceTool tool = ExternalMarketplaceTool(descriptor);
			TaskCompletionSource<CancellationToken> entered = new TaskCompletionSource<CancellationToken>(TaskCreationOptions.RunContinuationsAsynchronously);
			await using ToolCatalog catalog = CreateExternalCatalog(marketplaces: new[] { new ImmediateMarketplace(tool) }, runtimeProbe: (_, cancellationToken) =>
			{
				entered.TrySetResult(cancellationToken);
				if (!cancellationToken.WaitHandle.WaitOne(TimeSpan.FromSeconds(10)))
				{
					throw new TimeoutException("The runtime monitor did not cancel its probe.");
				}
				cancellationToken.ThrowIfCancellationRequested();
				return new Dictionary<string, ToolRuntimeStatus>();
			});
			ApplyAndFlush(catalog, tool);
			await Assert.Single(((IToolCatalog)catalog).Items).RefreshStatusAsync(CancellationToken.None);
			catalog.Start();
			CancellationToken probeToken = await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			await catalog.StopAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.True(probeToken.IsCancellationRequested);
		}
	}
}
