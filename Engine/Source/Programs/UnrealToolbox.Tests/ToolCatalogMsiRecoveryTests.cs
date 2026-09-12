// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[Theory]
		[InlineData(1603, true, false)]
		[InlineData(1603, true, true)]
		[InlineData(1602, true, false)]
		[InlineData(1602, true, true)]
		[InlineData(1618, true, false)]
		[InlineData(1618, true, true)]
		[InlineData(1603, false, false)]
		[InlineData(1603, false, true)]
		[InlineData(1602, false, false)]
		[InlineData(1602, false, true)]
		[InlineData(1618, false, false)]
		[InlineData(1618, false, true)]
		public async Task FirstMsiInstallFailureAllowsExplicitRetryWhenProductIsAbsent(int exitCode, bool manifestMsi, bool restartBeforeRetry)
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("first-msi-install-failure");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000241"));
			string productCode = manifestMsi ? ManifestProductCode : LegacyMsiProductCode;
			string? upgradeCode = manifestMsi ? UpgradeCode : null;
			int runnerCalls = 0;
			int failedExitQueries = 0;
			bool installed = false;
			bool failureVerified = false;
			MsiCommandRunner runner = (_, _, _) =>
			{
				if (Interlocked.Increment(ref runnerCalls) == 1)
				{
					return Task.FromResult(new MsiProcessResult(true, true, exitCode == 1602, exitCode, null));
				}
				Volatile.Write(ref installed, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(productCode, upgradeCode, "1.10.0");
				return true;
			};
			MsiProductResolver resolver = (code, family, _, _) =>
			{
				Assert.Equal(productCode, code);
				Assert.Equal(upgradeCode, family);
				if (Volatile.Read(ref runnerCalls) == 1 && !failureVerified
					&& Interlocked.Increment(ref failedExitQueries) > 1)
				{
					// A later query must not undo a failed outcome already verified and saved.
					return new MsiProductResolution(MsiProductResolutionStatus.QueryFailed, null);
				}
				return Volatile.Read(ref installed)
					? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(productCode, MsiInstallContext.Machine, null))
					: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			};
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.10.0", directory =>
			{
				if (manifestMsi)
				{
					WriteManifestMsi(directory, "Toolbox.json", "package.msi", productCode, manualInstall: true, upgradeCode: upgradeCode);
				}
				else
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
					File.WriteAllBytes(Path.Combine(directory.FullName, "package.msi"), Array.Empty<byte>());
				}
			});
			MarketplaceTool tool = MakeTool(toolId, "First MSI install failure", latest: deployment, msiProductId: manifestMsi ? null : productCode);

			ToolCatalog CreateRecoveryCatalog() => CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException("Use the full identity reader."),
				_ => false, () => true, () => TestSystemMsiExecPath,
				msiPackageIdentityReader: identityReader, msiProductResolver: resolver);

			async Task RetryAsync(ToolCatalog catalog)
			{
				ApplyAndFlush(catalog, tool);
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.Null(item.LifecycleError);
				Assert.Equal(1, Volatile.Read(ref runnerCalls));
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				catalog.UpdateMainThread();
				Assert.Equal(2, Volatile.Read(ref runnerCalls));
				Assert.Equal(deploymentId, item.Current?.Id);
				Assert.Null(item.Pending);
			}

			await using (ToolCatalog catalog = CreateRecoveryCatalog())
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, tool);
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				catalog.UpdateMainThread();
				Assert.Null(item.Current);
				Assert.Null(item.LifecycleError);
				Assert.Equal(1, Volatile.Read(ref runnerCalls));
				Assert.Equal(1, Volatile.Read(ref failedExitQueries));
				Assert.True(item.Pending?.Failed);
				Assert.Equal(exitCode == 1602 ? "Installation cancelled." : $"Installation failed ({exitCode}).", item.Pending?.Message);
				Assert.Equal(exitCode != 1602, item.Pending?.ShowLogLink);
				// A failed first install must not become an interrupted operation after restart.
				using (JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
				{
					Assert.False(Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).TryGetProperty("msiLifecycleIntent", out _));
				}
				failureVerified = true;
				if (!restartBeforeRetry)
				{
					await RetryAsync(catalog);
				}
			}
			if (restartBeforeRetry)
			{
				await using ToolCatalog restarted = CreateRecoveryCatalog();
				restarted.AutoUpdate = false;
				await RetryAsync(restarted);
			}
		}

		[Theory]
		[InlineData(1603, true, false, (int)MsiProductResolutionStatus.Ambiguous, false)]
		[InlineData(1603, true, false, (int)MsiProductResolutionStatus.Advertised, false)]
		[InlineData(1603, true, false, (int)MsiProductResolutionStatus.QueryFailed, false)]
		[InlineData(1603, true, false, (int)MsiProductResolutionStatus.Installed, false)]
		[InlineData(1603, true, false, (int)MsiProductResolutionStatus.Installed, true)]
		[InlineData(1603, true, false, -1, false)]
		[InlineData(0, true, false, (int)MsiProductResolutionStatus.NotInstalled, false)]
		[InlineData(3010, true, false, (int)MsiProductResolutionStatus.NotInstalled, false)]
		[InlineData(1641, true, false, (int)MsiProductResolutionStatus.NotInstalled, false)]
		[InlineData(-1, true, false, (int)MsiProductResolutionStatus.NotInstalled, false)]
		[InlineData(null, true, false, (int)MsiProductResolutionStatus.NotInstalled, false)]
		[InlineData(1603, false, false, (int)MsiProductResolutionStatus.NotInstalled, false)]
		[InlineData(1603, true, true, (int)MsiProductResolutionStatus.NotInstalled, false)]
		public async Task FirstMsiInstallFailureRetainsIntentWithoutConclusiveOutcome(int? exitCode, bool terminalObserved, bool observationFailed, int registrationStatus, bool relatedProduct)
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("first-msi-install-uncertain");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000242"));
			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, terminalObserved, false, exitCode, observationFailed ? new IOException("Exit observation failed.") : null));
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, UpgradeCode, "1.10.0");
				return true;
			};
			MsiProductResolver resolver = (code, family, _, _) =>
			{
				Assert.Equal(ManifestProductCode, code);
				Assert.Equal(UpgradeCode, family);
				if (registrationStatus == -1)
				{
					throw new IOException("Product query failed.");
				}
				MsiProductResolutionStatus status = (MsiProductResolutionStatus)registrationStatus;
				return new MsiProductResolution(status, status == MsiProductResolutionStatus.Installed
					? new MsiProductInstance(relatedProduct ? PreviousManifestProductCode : ManifestProductCode, MsiInstallContext.Machine, null)
					: null);
			};
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException("Use the full identity reader."),
				_ => false, () => true, () => TestSystemMsiExecPath,
				msiPackageIdentityReader: identityReader, msiProductResolver: resolver);
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.10.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, upgradeCode: UpgradeCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "Uncertain first install", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			Assert.Null(item.Current);
			Assert.True(item.Pending?.Failed);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.True(Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).TryGetProperty("msiLifecycleIntent", out _));
			// Neither retries nor cleanup may discard an unresolved installation.
			item.Install();
			Assert.Equal(1, Volatile.Read(ref runnerCalls));
			Assert.NotNull(item.LifecycleError);
			Assert.False(catalog.CleanupOnce());
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task FirstMsiInstallFailureKeepsIntentWhenResolutionCannotBeSaved(bool allLaterWritesFail)
		{
			ToolId toolId = new ToolId("first-msi-install-resolution-save-failed");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000243"));
			int runnerCalls = 0;
			int postExitWrites = 0;
			int cleanupCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 1603, null));
			};
			CatalogStateWriter writer = (file, data, _) =>
			{
				if (Volatile.Read(ref runnerCalls) > 0
					&& (Interlocked.Increment(ref postExitWrites) == 1 || allLaterWritesFail))
				{
					throw new IOException("Cannot save the cleared intent.");
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			};
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) =>
				{
					code = ManifestProductCode;
					return true;
				}, _ => false, () => true, () => TestSystemMsiExecPath,
				requestCleanup: () => Interlocked.Increment(ref cleanupCalls), stateWriter: writer);
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.10.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode));
			ApplyAndFlush(catalog, MakeTool(toolId, "First install save failed", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			Assert.Null(item.Current);
			Assert.Equal(1, Volatile.Read(ref runnerCalls));
			Assert.Equal(0, Volatile.Read(ref cleanupCalls));
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.True(Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).TryGetProperty("msiLifecycleIntent", out _));
			item.Install();
			Assert.Equal(1, Volatile.Read(ref runnerCalls));
			Assert.False(catalog.CleanupOnce());
		}

		[Fact]
		public async Task FirstMsiInstallFailureWithoutPersistedTerminalEvidenceRemainsBlockedAfterRestart()
		{
			ToolId toolId = new ToolId("first-msi-install-old-intent");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000244"));
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Old unresolved first install",
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.10.0",
							expectedProductCode = ManifestProductCode,
						},
					},
				},
			}));
			int resolverCalls = 0;
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				(_, _, _) => throw new InvalidOperationException("Recovery must not run an MSI."),
				(FileReference _, out string code) => throw new InvalidOperationException("Recovery must not open an MSI."),
				_ => false, () => true, () => TestSystemMsiExecPath,
				msiProductResolver: (_, _, _, _) =>
				{
					Interlocked.Increment(ref resolverCalls);
					return new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
				});
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.10.0",
				_ => throw new InvalidOperationException("Recovery must not download a package."));
			ApplyAndFlush(catalog, MakeTool(toolId, "Old unresolved first install", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(Volatile.Read(ref resolverCalls) > 0);
			Assert.NotNull(item.LifecycleError);
			item.Install();
			Assert.Null(item.Current);
			Assert.False(catalog.CleanupOnce());
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.True(Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).TryGetProperty("msiLifecycleIntent", out _));
		}
	}
}
