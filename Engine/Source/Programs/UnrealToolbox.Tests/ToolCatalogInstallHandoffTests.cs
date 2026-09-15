// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task InstallHandoffUpdateKeepsRecoveryWhenRefreshFindsNoProduct(bool restart)
		{
			ToolId id = new ToolId("update-handoff");
			ToolDeploymentId oldId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000271"));
			ToolDeploymentId newId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000272"));
			int calls = 0;
			bool registered = false;
			MsiCommandRunner runner = (_, _, _) =>
			{
				calls++;
				registered = calls != 2;
				return Task.FromResult(new MsiProcessResult(true, true, false, registered ? 0 : 1603, null));
			};
			MsiPackageIdentityReader reader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(calls == 0 ? LegacyMsiProductCode : ManifestProductCode, null, "1.0.0");
				return true;
			};
			MsiProductResolver resolver = (product, _, _, _) => registered
				? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(product, MsiInstallContext.Machine, null))
				: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			ToolCatalog Create() => CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException(),
				_ => false, () => true, () => TestSystemMsiExecPath, msiPackageIdentityReader: reader, msiProductResolver: resolver);
			MarketplaceToolDeployment oldDeployment = MakeMarketplaceDeployment(oldId.ToString(), "1.0.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", LegacyMsiProductCode, manualInstall: true));
			MarketplaceToolDeployment newDeployment = MakeMarketplaceDeployment(newId.ToString(), "1.1.0", directory =>
			{
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true);
				string path = Path.Combine(directory.FullName, "Toolbox.json");
				System.Text.Json.Nodes.JsonObject manifest = JsonNode.Parse(File.ReadAllText(path))!.AsObject();
				manifest["installer"]!["installHandoff"] = "coordinator.exe";
				File.WriteAllText(path, manifest.ToJsonString());
				File.WriteAllBytes(Path.Combine(directory.FullName, "coordinator.exe"), Array.Empty<byte>());
			});
			MarketplaceTool updated = MakeTool(id, "Update handoff", latest: newDeployment);
			async Task RetryAsync(ToolCatalog catalog)
			{
				catalog.AutoUpdate = true;
				MarketplaceToolDeployment newer = MakeMarketplaceDeployment("000000000000000000000273", "1.2.0", _ => throw new InvalidOperationException("Never replace recovery with the newest package."));
				ApplyAndFlush(catalog, MakeTool(id, "Update handoff", latest: newer));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.Equal(oldId, item.Current?.Id);
				Assert.Equal(newId, item.Latest?.Id);
				Assert.True(item.IsInstallHandoffPending);
				using ToolsWindowItemViewModel viewModel = new ToolsWindowItemViewModel(item, catalog);
				Assert.True(viewModel.CanInstall);
				Assert.False(viewModel.CanRemove);
				Assert.False(viewModel.ShowRun);
				Assert.False(viewModel.ShowPlay);
				Assert.True(item.Pending?.Failed);
				Assert.Equal(2, calls);
				Assert.False(item.TryGetOperationDeployment(out _));
				item.Uninstall();
				catalog.UpdateMainThread();
				Assert.Equal(2, calls);
				Assert.True(viewModel.CanInstall);
				Assert.Equal("Retry", viewModel.StatusText);
				Assert.True(viewModel.IsStatusBadgeClickable);
				await viewModel.StatusBadgeCommandAsync();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				catalog.UpdateMainThread();
				Assert.Equal(3, calls);
				Assert.Equal(newId, item.Current?.Id);
			}
			await using (ToolCatalog catalog = Create())
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, MakeTool(id, "Update handoff", latest: oldDeployment));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				ApplyAndFlush(catalog, updated);
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				if (!restart)
				{
					await RetryAsync(catalog);
				}
			}
			if (restart)
			{
				await using ToolCatalog catalog = Create();
				await RetryAsync(catalog);
			}
		}

		[Theory]
		[InlineData(1602, false)]
		[InlineData(1603, false)]
		[InlineData(1618, false)]
		[InlineData(1602, true)]
		[InlineData(1603, true)]
		[InlineData(1618, true)]
		[InlineData(-1, true)]
		public async Task InstallHandoffRequiresFullCompletionAndExplicitSamePackageRetry(int exitCode, bool restart)
		{
			ToolId id = new ToolId("install-handoff");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000261"));
			int calls = 0;
			int extractions = 0;
			bool installed = false;
			MsiCommandRunner runner = (_, start, _) =>
			{
				Assert.Equal("coordinator.exe", Path.GetFileName(start.FileName));
				Assert.False(start.UseShellExecute);
				Assert.Equal(new[] { "--toolbox-install", Path.Combine(start.WorkingDirectory, "package.msi"), "--product-code", ManifestProductCode }, start.ArgumentList);
				calls++;
				installed = true; // MSI succeeded, but application cutover has not.
				return Task.FromResult(calls == 1
					? new MsiProcessResult(true, exitCode != -1, exitCode == 1602, exitCode == -1 ? null : exitCode, null)
					: new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, null, "1.10.0");
				return true;
			};
			MsiProductResolver resolver = (_, _, _, _) => installed
				? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null))
				: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.10.0", directory =>
			{
				extractions++;
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true);
				string manifest = Path.Combine(directory.FullName, "Toolbox.json");
				System.Text.Json.Nodes.JsonObject config = JsonNode.Parse(File.ReadAllText(manifest))!.AsObject();
				config["installer"]!["installHandoff"] = "coordinator.exe";
				File.WriteAllText(manifest, config.ToJsonString());
				File.WriteAllBytes(Path.Combine(directory.FullName, "coordinator.exe"), Array.Empty<byte>());
			});
			MarketplaceTool tool = MakeTool(id, "Install handoff", latest: deployment);
			ToolCatalog Create() => CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException(),
				_ => false, () => true, () => TestSystemMsiExecPath,
				msiPackageIdentityReader: identityReader, msiProductResolver: resolver);
			async Task RetryAsync(ToolCatalog catalog)
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, tool);
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.Null(item.Current); // Registration is not completion evidence.
				Assert.Null(item.LifecycleError);
				Assert.True(item.Pending?.Failed);
				Assert.Equal(1, calls);
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				catalog.UpdateMainThread();
				Assert.Equal(2, calls);
				Assert.Equal(1, extractions); // Do not replace a retained recovery executable.
				Assert.Equal(deploymentId, item.Current?.Id);
				Assert.Null(item.Pending);
			}
			await using (ToolCatalog catalog = Create())
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, tool);
				Assert.Single(((IToolCatalog)catalog).Items).Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				Assert.Equal("coordinator.exe", saved.RootElement.GetProperty("items")[0].GetProperty("msiLifecycleIntent").GetProperty("installHandoff").GetString());
				if (!restart)
				{
					await RetryAsync(catalog);
				}
			}
			if (restart)
			{
				await using ToolCatalog catalog = Create();
				await RetryAsync(catalog);
			}
		}
		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task InstallHandoffMissingDeclarationCannotBecomeDownloadOnly(bool restart, bool replaceManifest)
		{
			ToolId id = new ToolId("missing-handoff");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000281"));
			int calls = 0;
			int extractions = 0;
			string? packageDirectory = null;
			MsiCommandRunner runner = (_, start, _) =>
			{
				calls++;
				packageDirectory = start.WorkingDirectory;
				return Task.FromResult(new MsiProcessResult(true, true, false, 1603, null));
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, null, "1.10.0");
				return true;
			};
			ToolCatalog Create() => CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException(),
				_ => false, () => true, () => TestSystemMsiExecPath,
				msiPackageIdentityReader: identityReader,
				msiProductResolver: (_, _, _, _) => new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null));
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.10.0", directory =>
			{
				extractions++;
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true);
				string path = Path.Combine(directory.FullName, "Toolbox.json");
				System.Text.Json.Nodes.JsonObject manifest = JsonNode.Parse(File.ReadAllText(path))!.AsObject();
				manifest["installer"]!["installHandoff"] = "coordinator.exe";
				File.WriteAllText(path, manifest.ToJsonString());
				File.WriteAllBytes(Path.Combine(directory.FullName, "coordinator.exe"), Array.Empty<byte>());
			});
			MarketplaceTool tool = MakeTool(id, "Missing handoff", latest: deployment);
			async Task RetryAsync(ToolCatalog catalog)
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, tool);
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				catalog.UpdateMainThread();
				Assert.Null(item.Current);
				Assert.True(item.IsInstallHandoffPending);
				Assert.True(item.Pending?.Failed);
				Assert.Equal(1, calls);
				Assert.Equal(1, extractions);
				using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				Assert.Equal("coordinator.exe", saved.RootElement.GetProperty("items")[0].GetProperty("msiLifecycleIntent").GetProperty("installHandoff").GetString());
			}
			await using (ToolCatalog catalog = Create())
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, tool);
				Assert.Single(((IToolCatalog)catalog).Items).Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				string path = Path.Combine(packageDirectory ?? throw new InvalidOperationException("No retained package"), "Toolbox.json");
				if (replaceManifest)
				{
					File.WriteAllText(path, "{}");
				}
				else
				{
					File.Delete(path);
				}
				if (!restart)
				{
					await RetryAsync(catalog);
				}
			}
			if (restart)
			{
				await using ToolCatalog catalog = Create();
				await RetryAsync(catalog);
			}
		}

	}
}

