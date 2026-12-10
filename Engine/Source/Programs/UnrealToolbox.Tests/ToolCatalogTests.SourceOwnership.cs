// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.IO;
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
		// A source that is absent from one refresh (expired Horde token, outage) must not hand an installed
		// tool to another source that happens to publish the same ID, or that source's payload gets installed.
		[Fact]
		public async Task InstalledToolIsNotReassignedOrUpdatedWhenOwnerSourceIsAbsentFromRefresh()
		{
			ToolId toolId = new ToolId("owned-by-horde");
			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			ToolSourceInfo gitHubSource = new ToolSourceInfo(ToolSourceKind.GitHub, "other-marketplace");
			CurrentToolDeploymentInfo current = MakeObservedCurrent(toolId);

			await using ToolCatalog catalog = CreateAutoUpdatingCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Horde Tool", current: current, latest: MakeMarketplaceDeployment(current.Id.ToString(), InstalledVersion), source: hordeSource));
			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));

			ApplyAndFlush(catalog, MakeTool(toolId, "Other Tool", latest: MakeMarketplaceDeployment("000000000000000000000099", "9.9"), source: gitHubSource));

			Assert.Null(GetDeploymentTaskOrNull(catalog, toolId));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(hordeSource, item.Source);
		}

		// Control for the test above: the same setup does queue an automatic update when the owner offers it,
		// so the absence of a queued update there is meaningful.
		[Fact]
		public async Task OwnerSourceNewDeploymentQueuesAutomaticUpdate()
		{
			ToolId toolId = new ToolId("owned-by-horde-update");
			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			CurrentToolDeploymentInfo current = MakeObservedCurrent(toolId);

			await using ToolCatalog catalog = CreateAutoUpdatingCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Horde Tool", current: current, latest: MakeMarketplaceDeployment(current.Id.ToString(), InstalledVersion), source: hordeSource));
			ApplyAndFlush(catalog, MakeTool(toolId, "Horde Tool", latest: MakeMarketplaceDeployment("000000000000000000000097", "9.7"), source: hordeSource));

			Assert.NotNull(GetDeploymentTaskOrNull(catalog, toolId));
		}

		[Fact]
		public async Task InstalledToolStaysWithOwnerSourceAfterItReturns()
		{
			ToolId toolId = new ToolId("owned-by-horde-returning");
			ToolSourceInfo hordeSource = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			ToolSourceInfo gitHubSource = new ToolSourceInfo(ToolSourceKind.GitHub, "other-marketplace");
			CurrentToolDeploymentInfo current = MakeCurrent();
			MarketplaceToolDeployment hordeLatest = MakeMarketplaceDeployment(current.Id.ToString(), current.Version);
			MarketplaceToolDeployment otherLatest = MakeMarketplaceDeployment("000000000000000000000098", "9.8");

			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, MakeTool(toolId, "Horde Tool", current: current, latest: hordeLatest, source: hordeSource));
			ApplyAndFlush(catalog, MakeTool(toolId, "Other Tool", latest: otherLatest, source: gitHubSource));
			ApplyAndFlush(
				catalog,
				MakeTool(toolId, "Horde Tool", latest: hordeLatest, source: hordeSource),
				MakeTool(toolId, "Other Tool", latest: otherLatest, source: gitHubSource));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(hordeSource, item.Source);
		}

		// The MSI identity check compares the package with its own manifest, so it cannot stand in for source
		// ownership: another source's MSI must not be run, elevated or not, while the owner is absent.
		[Fact]
		public async Task InstalledManifestMsiIsNotReplacedByAnotherSourceWhenOwnerIsAbsent()
		{
			ToolId toolId = new ToolId("owned-manifest-msi");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000093"));
			ToolDeploymentId otherDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000094"));
			ToolSourceInfo gitHubSource = new ToolSourceInfo(ToolSourceKind.GitHub, "other-marketplace");
			WriteState(new PersistedToolState(
				toolId,
				previousDeploymentId,
				CurrentMsiProductCode: PreviousManifestProductCode,
				CurrentMsiManualInstall: false,
				CurrentMsiRequiresElevation: false));
			CreateManagedStagingDirectory(toolId, previousDeploymentId);

			ProcessStartInfo? msiStartInfo = null;
			bool otherProductIsRegistered = false;
			MsiCommandRunner runner = (_, startInfo, _) =>
			{
				msiStartInfo = startInfo;
				Volatile.Write(ref otherProductIsRegistered, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				productCode = ManifestProductCode;
				return true;
			};

			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				packageReader,
				productCode => productCode == PreviousManifestProductCode || (productCode == ManifestProductCode && Volatile.Read(ref otherProductIsRegistered)),
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = true;

			MarketplaceToolDeployment otherDeployment = MakeMarketplaceDeployment(otherDeploymentId.Id.ToString(), "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "other.msi", ManifestProductCode, requiresElevation: true));
			ApplyAndFlush(catalog, MakeTool(toolId, "Other Manifest MSI", latest: otherDeployment, source: gitHubSource));

			if (GetDeploymentTaskOrNull(catalog, toolId) is ToolCatalog.DeploymentTask task)
			{
				await WaitForDeploymentTaskAsync(task);
			}
			catalog.UpdateMainThread();

			Assert.True(msiStartInfo == null, msiStartInfo == null ? null : $"Another source's MSI was run: {msiStartInfo.FileName} {String.Join(' ', msiStartInfo.ArgumentList)} {msiStartInfo.Arguments} (UseShellExecute={msiStartInfo.UseShellExecute}, Verb='{msiStartInfo.Verb}')");
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(ToolSourceKind.Horde, item.Source?.Kind);
		}

		const string InstalledVersion = "1.0-installed";

		CurrentToolDeploymentInfo MakeObservedCurrent(ToolId toolId)
		{
			ToolConfig config = new ToolConfig
			{
				InstalledVersion = new ToolInstalledVersionConfig
				{
					WindowsFileVersionPath = "ObservedTool.exe",
				},
			};
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
			DirectoryReference currentDirectory = CreateManagedStagingDirectory(toolId, deploymentId);
			File.WriteAllText(Path.Combine(currentDirectory.FullName, "ObservedTool.exe"), String.Empty);
			return new CurrentToolDeploymentInfo(deploymentId, InstalledVersion, currentDirectory, config);
		}

		ToolCatalog CreateAutoUpdatingCatalog()
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(
				Array.Empty<IToolMarketplace>(),
				NullLogger<ToolCatalog>.Instance,
				telemetry,
				builder,
				NullToolLaunchSettingsService.Instance,
				null,
				null,
				_configFile,
				_toolsDir,
				isWindows: () => true,
				peFileVersionReader: _ => InstalledVersion);
		}
	}
}
