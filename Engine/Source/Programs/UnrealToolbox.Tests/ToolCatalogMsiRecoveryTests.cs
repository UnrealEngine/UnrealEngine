// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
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
		public static IEnumerable<object[]> NativeMsiFailureRetryCases()
		{
			foreach (bool probe in new[] { false, true })
			{
				foreach (bool update in new[] { false, true })
				{
					foreach (int exitCode in new[] { 1602, 1603, 1618 })
					{
						foreach (bool restart in new[] { false, true })
						{
							yield return new object[] { probe, update, exitCode, restart, false };
						}
					}
				}
			}
			yield return new object[] { true, false, 1603, false, true };
			yield return new object[] { true, false, 1603, true, true };
		}

		[Theory]
		[MemberData(nameof(NativeMsiFailureRetryCases))]
		public async Task NativeMsiFailureAllowsExplicitRetryWithUnchangedOlderProduct(bool probe, bool update, int exitCode, bool restart, bool removeOlder)
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId id = new ToolId("native-msi-failure-retry");
			ToolDeploymentId oldId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000245"));
			ToolDeploymentId newId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000246"));
			string? registeredCode = PreviousManifestProductCode;
			bool failed = false;
			bool outcomeVerified = false;
			int postFailureQueries = 0;
			int calls = 0;
			MsiCommandRunner runner = (_, start, _) =>
			{
				Assert.Equal(Path.GetFileName(TestSystemMsiExecPath), Path.GetFileName(start.FileName));
				Assert.Equal("/I", start.ArgumentList[0]);
				calls++;
				if (start.ArgumentList.Any(argument => argument.EndsWith("old.msi", StringComparison.Ordinal)))
				{
					return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
				}
				if (!failed)
				{
					failed = true;
					return Task.FromResult(new MsiProcessResult(true, true, exitCode == 1602, exitCode, null));
				}
				registeredCode = ManifestProductCode;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageIdentityReader reader = (FileReference package, out MsiPackageIdentityInfo? identity) =>
			{
				bool old = package.FullName.EndsWith("old.msi", StringComparison.Ordinal);
				identity = new MsiPackageIdentityInfo(old ? PreviousManifestProductCode : ManifestProductCode, UpgradeCode, old ? "1.0.0" : "2.0.0");
				return true;
			};
			MsiProductResolver resolver = (product, family, _, _) =>
			{
				if (failed && !outcomeVerified && ++postFailureQueries > 1)
				{
					return new MsiProductResolution(MsiProductResolutionStatus.QueryFailed, null);
				}
				return registeredCode != null && (product == registeredCode || family == UpgradeCode)
					? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(registeredCode, MsiInstallContext.UserUnmanaged, "S-1-5-21-100"))
					: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			};
			MarketplaceToolDeployment Deployment(bool old) => MakeMarketplaceDeployment((old ? oldId : newId).ToString(), old ? "1.0.0" : "2.0.0", directory =>
			{
				WriteManifestMsi(directory, "Toolbox.json", old ? "old.msi" : "new.msi", old ? PreviousManifestProductCode : ManifestProductCode, manualInstall: true, upgradeCode: UpgradeCode);
				if (probe)
				{
					string path = Path.Combine(directory.FullName, "Toolbox.json");
					System.Text.Json.Nodes.JsonObject manifest = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(path))!.AsObject();
					manifest["installer"]!["installHandoff"] = "coordinator.exe";
					manifest["installer"]!["installHandoffProbe"] = true;
					File.WriteAllText(path, manifest.ToJsonString());
					File.WriteAllBytes(Path.Combine(directory.FullName, "coordinator.exe"), Array.Empty<byte>());
				}
			});
			MarketplaceTool latest = MakeTool(id, "Native MSI failure retry", latest: Deployment(false));
			ToolCatalog Create() => CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException("Use the identity reader."),
				_ => false, () => true, () => TestSystemMsiExecPath, msiPackageIdentityReader: reader, msiProductResolver: resolver,
				processRunner: new ProbeProcessRunner(_ => new ProbeProcessHandle(_ => Task.FromResult(0))));
			int expectedCalls = update ? 2 : 1;
			async Task RetryAsync(ToolCatalog catalog)
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, latest);
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Assert.Null(item.LifecycleError);
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				catalog.UpdateMainThread();
				Assert.Equal(expectedCalls + 1, calls);
				Assert.Equal(newId, item.Current?.Id);
				Assert.Null(item.Pending);
			}
			await using (ToolCatalog catalog = Create())
			{
				catalog.AutoUpdate = false;
				if (update)
				{
					ApplyAndFlush(catalog, MakeTool(id, "Native MSI failure retry", latest: Deployment(true)));
					Assert.Single(((IToolCatalog)catalog).Items).Install();
					await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				}
				ApplyAndFlush(catalog, latest);
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				CurrentToolDeploymentInfo? previous = item.Current;
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				catalog.UpdateMainThread();
				Assert.Equal(expectedCalls, calls);
				Assert.Equal(1, postFailureQueries);
				Assert.Equal(previous, item.Current);
				Assert.Null(item.LifecycleError);
				Assert.True(item.Pending?.Failed);
				Assert.Equal(exitCode == 1602 ? "Installation cancelled." : $"Installation failed ({exitCode}).", item.Pending?.Message);
				using (JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
				{
					JsonElement state = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray());
					Assert.False(state.TryGetProperty("msiLifecycleIntent", out _));
					if (update)
					{
						Assert.Equal(oldId.ToString(), state.GetProperty("current").GetProperty("id").GetString());
						Assert.Equal(PreviousManifestProductCode, state.GetProperty("currentMsiProductCode").GetString());
					}
				}
				outcomeVerified = true;
				if (removeOlder)
				{
					registeredCode = null;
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

		// A failed release usually fails the same way again, for example a downgrade that Windows Installer refuses (1603).
		// Retrying it on every refresh downloads and runs the installer again and can show the elevation prompt each time.
		// A busy Windows Installer (1618) clears on its own, so the next refresh tries again.
		// Cancel in the installer window (1602) is also remembered, so an automatic update does not open the installer again on every refresh.
		[Theory]
		[InlineData(1602, false)]
		[InlineData(1603, false)]
		[InlineData(1618, true)]
		public async Task AutomaticUpdatesRetryAFailedReleaseOnlyWhenWindowsInstallerWasBusy(int exitCode, bool retried)
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId toolId = new ToolId("automatic-msi-update-failure");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000249"));
			ToolDeploymentId failedDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000250"));
			ToolDeploymentId newerDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000251"));
			string? registeredCode = null;
			int calls = 0;
			MsiCommandRunner runner = (_, start, _) =>
			{
				if (start.ArgumentList.Any(argument => argument.EndsWith("old.msi", StringComparison.Ordinal)))
				{
					registeredCode = PreviousManifestProductCode;
					return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
				}
				if (++calls == 1)
				{
					return Task.FromResult(new MsiProcessResult(true, true, exitCode == 1602, exitCode, null));
				}
				registeredCode = ManifestProductCode;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageIdentityReader reader = (FileReference package, out MsiPackageIdentityInfo? identity) =>
			{
				bool old = package.FullName.EndsWith("old.msi", StringComparison.Ordinal);
				identity = new MsiPackageIdentityInfo(old ? PreviousManifestProductCode : ManifestProductCode, UpgradeCode, old ? "1.0.0" : "2.0.0");
				return true;
			};
			MsiProductResolver resolver = (product, family, _, _) => registeredCode != null && (product == registeredCode || family == UpgradeCode)
				? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(registeredCode, MsiInstallContext.UserUnmanaged, "S-1-5-21-100"))
				: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException("Use the identity reader."),
				_ => false, () => true, () => TestSystemMsiExecPath, msiPackageIdentityReader: reader, msiProductResolver: resolver);
			MarketplaceTool Tool(ToolDeploymentId deploymentId) => MakeTool(toolId, "Automatic MSI update failure", latest: MakeMarketplaceDeployment(deploymentId.ToString(), deploymentId == previousDeploymentId ? "1.0.0" : "2.0.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", deploymentId == previousDeploymentId ? "old.msi" : "new.msi", deploymentId == previousDeploymentId ? PreviousManifestProductCode : ManifestProductCode, upgradeCode: UpgradeCode)));
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, Tool(previousDeploymentId));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.AutoUpdate = true;

			ApplyAndFlush(catalog, Tool(failedDeploymentId));
			object firstAttempt = GetDeploymentTask(catalog, toolId);
			await WaitForDeploymentTaskAsync(firstAttempt);
			catalog.UpdateMainThread();
			Assert.Equal(1, calls);
			Assert.True(item.Pending?.Failed);
			Assert.Equal(previousDeploymentId, item.Current?.Id);
			// Rule out the other blocks in the automatic update gate, so the next refresh depends only on the failed release.
			Assert.Null(item.LifecycleError);
			using (JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
			{
				Assert.False(Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).TryGetProperty("msiLifecycleIntent", out _));
			}

			ApplyAndFlush(catalog, Tool(failedDeploymentId));
			object secondAttempt = GetDeploymentTask(catalog, toolId);
			Assert.Equal(retried, !ReferenceEquals(firstAttempt, secondAttempt));
			await WaitForDeploymentTaskAsync(secondAttempt);
			catalog.UpdateMainThread();
			Assert.Equal(retried ? 2 : 1, calls);
			Assert.Equal(retried ? failedDeploymentId : previousDeploymentId, item.Current?.Id);

			if (!retried)
			{
				ApplyAndFlush(catalog, Tool(newerDeploymentId));
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				catalog.UpdateMainThread();
				Assert.Equal(2, calls);
				Assert.Equal(newerDeploymentId, item.Current?.Id);
			}
		}

		public static IEnumerable<object[]> NativeMsiFailureUnresolvedCases()
		{
			foreach (bool update in new[] { false, true })
			{
				foreach (string outcome in new[] { "product", "context", "sid", "ambiguous", "advertised", "query", "pre-query", "write" })
				{
					yield return new object[] { update, outcome };
				}
			}
		}

		[Theory]
		[MemberData(nameof(NativeMsiFailureUnresolvedCases))]
		public async Task NativeMsiFailureKeepsIntentWhenOlderRegistrationOrSaveIsUncertain(bool update, string outcome)
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			ToolId id = new ToolId("uncertain-native-msi-failure");
			ToolDeploymentId oldId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000247"));
			ToolDeploymentId newId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000248"));
			MsiProductInstance before = new MsiProductInstance(PreviousManifestProductCode, MsiInstallContext.UserUnmanaged, "S-1-5-21-100");
			MsiProductResolution after = outcome switch
			{
				"product" => new MsiProductResolution(MsiProductResolutionStatus.Installed, before with { ProductCode = LegacyMsiProductCode }),
				"context" => new MsiProductResolution(MsiProductResolutionStatus.Installed, before with { Context = MsiInstallContext.UserManaged }),
				"sid" => new MsiProductResolution(MsiProductResolutionStatus.Installed, before with { UserSid = "S-1-5-21-200" }),
				"ambiguous" => new MsiProductResolution(MsiProductResolutionStatus.Ambiguous, null),
				"advertised" => new MsiProductResolution(MsiProductResolutionStatus.Advertised, null),
				"query" => new MsiProductResolution(MsiProductResolutionStatus.QueryFailed, null),
				_ => new MsiProductResolution(MsiProductResolutionStatus.Installed, before),
			};
			if (update)
			{
				DirectoryReference oldDirectory = WriteState(new PersistedToolState(id, oldId,
					CurrentMsiProductCode: before.ProductCode, CurrentMsiUpgradeCode: UpgradeCode,
					CurrentMsiInstallContext: before.Context, CurrentMsiUserSid: before.UserSid,
					CurrentMsiManualInstall: true, CurrentMsiRequiresElevation: false, CurrentMsiIsManifest: true));
				DirectoryReference.CreateDirectory(oldDirectory);
				WriteManifestMsi(new DirectoryInfo(oldDirectory.FullName), "Toolbox.json", "old.msi", before.ProductCode, manualInstall: true, upgradeCode: UpgradeCode);
			}
			int calls = 0;
			int failedWrites = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				calls++;
				return Task.FromResult(new MsiProcessResult(true, true, false, 1603, null));
			};
			MsiPackageIdentityReader reader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, UpgradeCode, "2.0.0");
				return true;
			};
			MsiProductResolver resolver = (product, _, _, _) => calls > 0 ? after
				: product == ManifestProductCode && outcome == "pre-query"
					? new MsiProductResolution(MsiProductResolutionStatus.QueryFailed, null)
					: new MsiProductResolution(MsiProductResolutionStatus.Installed, before);
			CatalogStateWriter writer = (file, bytes, _) =>
			{
				if (outcome == "write" && calls > 0 && failedWrites++ == 0)
				{
					throw new IOException("Cannot save the cleared native intent.");
				}
				FileReference.WriteAllBytes(file, bytes);
				return Task.CompletedTask;
			};
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException("Use the identity reader."),
				_ => false, () => true, () => TestSystemMsiExecPath, stateWriter: writer, msiPackageIdentityReader: reader, msiProductResolver: resolver);
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment(newId.ToString(), "2.0.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "new.msi", ManifestProductCode, manualInstall: true, upgradeCode: UpgradeCode));
			ApplyAndFlush(catalog, MakeTool(id, "Uncertain native MSI failure", latest: latest));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(1, calls);
			Assert.True(item.Pending?.Failed);
			using (JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
			{
				Assert.True(Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).TryGetProperty("msiLifecycleIntent", out _));
			}
			if (outcome == "write")
			{
				Assert.True(failedWrites > 0);
				Assert.Equal(update ? oldId : (ToolDeploymentId?)null, item.Current?.Id);
			}
			item.Install();
			catalog.UpdateMainThread();
			Assert.Equal(1, calls);
			Assert.NotNull(item.LifecycleError);
			Assert.False(catalog.CleanupOnce());
		}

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
				if (relatedProduct && Volatile.Read(ref runnerCalls) == 0)
				{
					return new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
				}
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
