// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[AvaloniaTheory]
		[InlineData(false, 0, 0)]
		[InlineData(false, 10, 0)]
		[InlineData(true, 1, 0)]
		[InlineData(false, 1, 0)]
		[InlineData(false, -1, 0)]
		[InlineData(false, -2, 0)]
		[InlineData(false, 1602, 0)]
		[InlineData(false, 3010, 0)]
		[InlineData(false, 0, 1603)]
		public async Task ConditionalHandoffUsesProbeOnlyBeforeFirstManagedInstall(bool registered, int probeExit, int installExit)
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
			bool startedManaged = registered;
			int probes = 0;
			int installers = 0;
			ToolId id = new ToolId("conditional-handoff");
			ProbeProcessHandle probeHandle = new ProbeProcessHandle(_ => Task.FromResult(probeExit));
			ProbeProcessRunner processRunner = new ProbeProcessRunner(start =>
			{
				probes++;
				Assert.False(registered);
				Assert.Equal("coordinator.exe", Path.GetFileName(start.Executable));
				Assert.Equal(new[] { "--toolbox-probe" }, start.Arguments);
				Assert.Equal(Path.GetDirectoryName(start.Executable), start.WorkingDirectory?.FullName);
				Assert.True(start.CloseStandardInput);
				Assert.IsType<MergedOutputBlock>(start.Output);
				return probeHandle;
			});
			MsiCommandRunner runner = (_, start, _) =>
			{
				installers++;
				bool migration = !registered && probeExit == 10;
				Assert.Equal(migration ? "coordinator.exe" : Path.GetFileName(TestSystemMsiExecPath), Path.GetFileName(start.FileName));
				Assert.Equal(migration ? "--toolbox-install" : "/I", start.ArgumentList[0]);
				registered = installExit == 0;
				return Task.FromResult(new MsiProcessResult(true, true, false, installExit, null));
			};
			MsiPackageIdentityReader reader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, UpgradeCode, "1.0.0");
				return true;
			};
			MsiProductResolver resolver = (_, _, _, _) => registered
				? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null))
				: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException(),
				_ => false, () => true, () => TestSystemMsiExecPath, msiPackageIdentityReader: reader, msiProductResolver: resolver, processRunner: processRunner);
			MarketplaceToolDeployment Deployment(string number) => MakeMarketplaceDeployment(number, "1.0.0", directory =>
			{
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true, upgradeCode: UpgradeCode);
				string path = Path.Combine(directory.FullName, "Toolbox.json");
				System.Text.Json.Nodes.JsonObject manifest = JsonNode.Parse(File.ReadAllText(path))!.AsObject();
				manifest["installer"]!["installHandoff"] = "coordinator.exe";
				manifest["installer"]!["installHandoffProbe"] = true;
				File.WriteAllText(path, manifest.ToJsonString());
				File.WriteAllBytes(Path.Combine(directory.FullName, "coordinator.exe"), Array.Empty<byte>());
			});
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(id, "Conditional handoff", latest: Deployment("000000000000000000000291")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(startedManaged ? 0 : 1, probes);
			Assert.Equal(!startedManaged, probeHandle.Disposed);
			Assert.False(item.IsInstallHandoffPending);
			if ((!startedManaged && probeExit is not (0 or 10)) || installExit != 0)
			{
				Assert.Null(item.Current);
				Assert.True(item.Pending?.Failed);
				Assert.Equal(probeExit is not (0 or 10) ? 0 : 1, installers);
				if (!startedManaged && probeExit is not (0 or 10))
				{
					// The user needs the detection outcome, not the generic deployment failure text.
					Assert.Contains($"exit code {probeExit}. No installer was started.", item.Pending?.Message, StringComparison.Ordinal);
					Assert.True(item.Pending?.ShowLogLink);
					using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
					Assert.DoesNotContain(saved.RootElement.GetProperty("items").EnumerateArray(), entry => entry.TryGetProperty("msiLifecycleIntent", out _));
				}
				return;
			}
			Assert.NotNull(item.Current);
			ApplyAndFlush(catalog, MakeTool(id, "Conditional handoff", latest: Deployment("000000000000000000000292")));
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(2, installers);
			Assert.Equal(startedManaged ? 0 : 1, probes);
			Assert.Equal("000000000000000000000292", item.Current?.Id.ToString());
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task InstallHandoffProbeCancellationReleasesDeploymentWithoutTerminalExit(bool shutdown)
		{
			ToolId id = new ToolId("cancel-probe");
			TaskCompletionSource<int> terminalExit = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
			ProbeProcessHandle handle = new ProbeProcessHandle(token => terminalExit.Task.WaitAsync(token));
			await using ToolCatalog catalog = CreateProbeCatalog(new ProbeProcessRunner(_ => handle));
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(id, "Cancel probe", latest: MakeProbeDeployment("000000000000000000000293")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await handle.WaitStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
			object task = GetDeploymentTask(catalog, id);
			try
			{
				if (shutdown)
				{
					await catalog.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(10));
				}
				else
				{
					item.Cancel();
					await Assert.IsType<ToolCatalog.DeploymentTask>(task).WaitAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
				}
				Assert.True(handle.Disposed);
				Assert.False(terminalExit.Task.IsCompleted);
				catalog.UpdateMainThread();
				Assert.Null(item.Current);
				using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				Assert.DoesNotContain(saved.RootElement.GetProperty("items").EnumerateArray(), entry => entry.TryGetProperty("msiLifecycleIntent", out _));
			}
			finally
			{
				terminalExit.TrySetResult(0);
				await WaitForDeploymentTaskAsync(task);
			}
		}

		[AvaloniaFact]
		public async Task InstallHandoffProbeTimeoutStopsDetectionBeforeRecordingIntent()
		{
			ToolId id = new ToolId("timeout-probe");
			global::UnrealToolbox.Tests.CapturingLogger<ToolCatalog> logger = new global::UnrealToolbox.Tests.CapturingLogger<ToolCatalog>();
			TaskCompletionSource<int> terminalExit = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
			ProbeProcessHandle handle = new ProbeProcessHandle(token => terminalExit.Task.WaitAsync(token));
			await using ToolCatalog catalog = CreateProbeCatalog(new ProbeProcessRunner(_ => handle), logger: logger);
			catalog.InstallHandoffProbeTimeout = TimeSpan.FromMilliseconds(100);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(id, "Timeout probe", latest: MakeProbeDeployment("000000000000000000000294")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await handle.WaitStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
			object task = GetDeploymentTask(catalog, id);
			try
			{
				await Assert.IsType<ToolCatalog.DeploymentTask>(task).WaitAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
				Assert.True(handle.Disposed);
				Assert.False(terminalExit.Task.IsCompleted);
				catalog.UpdateMainThread();
				Assert.Null(item.Current);
				Assert.True(item.Pending?.Failed);
				Assert.Contains("did not finish in time. No installer was started.", item.Pending?.Message, StringComparison.Ordinal);
				// Timeout classification keeps an expected slow helper out of crash reporting.
				Assert.Contains(logger.Exceptions, exception => exception.InnerException is TimeoutException);
				Assert.True(item.Pending?.ShowLogLink);
				using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
				Assert.DoesNotContain(saved.RootElement.GetProperty("items").EnumerateArray(), entry => entry.TryGetProperty("msiLifecycleIntent", out _));
			}
			finally
			{
				terminalExit.TrySetResult(0);
				await WaitForDeploymentTaskAsync(task);
			}
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task InstallHandoffProbeFailureDisposesStartedProcessAndAllowsRetry(bool startFailure)
		{
			ToolId id = new ToolId("failed-probe");
			int probes = 0;
			bool installed = false;
			ProbeProcessHandle failedHandle = new ProbeProcessHandle(_ => Task.FromException<int>(new IOException("Probe output failed.")));
			ProbeProcessRunner processRunner = new ProbeProcessRunner(_ =>
			{
				if (++probes == 1)
				{
					if (startFailure)
					{
						throw new ProcessNotFoundException("coordinator.exe");
					}
					return failedHandle;
				}
				return new ProbeProcessHandle(_ => Task.FromResult(0));
			});
			MsiCommandRunner installer = (_, _, _) =>
			{
				installed = true;
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			await using ToolCatalog catalog = CreateProbeCatalog(processRunner, installer, (_, _, _, _) => installed
				? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null))
				: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null));
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(id, "Failed probe", latest: MakeProbeDeployment("000000000000000000000295")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(!startFailure, failedHandle.Disposed);
			Assert.False(installed);
			Assert.True(item.Pending?.Failed);
			using (JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
			{
				Assert.DoesNotContain(saved.RootElement.GetProperty("items").EnumerateArray(), entry => entry.TryGetProperty("msiLifecycleIntent", out _));
			}
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(2, probes);
			Assert.NotNull(item.Current);
		}

		[AvaloniaTheory]
		[InlineData((int)MsiProductResolutionStatus.Ambiguous)]
		[InlineData((int)MsiProductResolutionStatus.Advertised)]
		[InlineData((int)MsiProductResolutionStatus.QueryFailed)]
		public async Task InstallHandoffProbeStopsBeforeHelperWhenRegistrationIsUncertain(int resolutionStatusValue)
		{
			MsiProductResolutionStatus resolutionStatus = (MsiProductResolutionStatus)resolutionStatusValue;
			ToolId id = new ToolId("uncertain-probe");
			int probes = 0;
			ProbeProcessRunner processRunner = new ProbeProcessRunner(_ =>
			{
				probes++;
				return new ProbeProcessHandle(_ => Task.FromResult(10));
			});
			await using ToolCatalog catalog = CreateProbeCatalog(processRunner, resolver: (_, _, _, _) => new MsiProductResolution(resolutionStatus, null));
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(id, "Uncertain probe", latest: MakeProbeDeployment("000000000000000000000296")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(0, probes);
			Assert.Null(item.Current);
			Assert.True(item.Pending?.Failed);
			Assert.Contains("could not identify this application's installation. No installer was started.", item.Pending?.Message, StringComparison.Ordinal);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.DoesNotContain(saved.RootElement.GetProperty("items").EnumerateArray(), entry => entry.TryGetProperty("msiLifecycleIntent", out _));
		}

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
		[InlineData(1603, false, true)]
		[InlineData(1603, true, true)]
		public async Task InstallHandoffRequiresFullCompletionAndExplicitSamePackageRetry(int exitCode, bool restart, bool probe = false)
		{
			const string UpgradeCode = "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE";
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
			int probes = 0;
			ProbeProcessRunner processRunner = new ProbeProcessRunner(_ =>
			{
				probes++;
				Assert.Equal(0, calls);
				return new ProbeProcessHandle(_ => Task.FromResult(10));
			});
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, probe ? UpgradeCode : null, "1.10.0");
				return true;
			};
			MsiProductResolver resolver = (_, _, _, _) => installed
				? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null))
				: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.ToString(), "1.10.0", directory =>
			{
				extractions++;
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true, upgradeCode: probe ? UpgradeCode : null);
				string manifest = Path.Combine(directory.FullName, "Toolbox.json");
				System.Text.Json.Nodes.JsonObject config = JsonNode.Parse(File.ReadAllText(manifest))!.AsObject();
				config["installer"]!["installHandoff"] = "coordinator.exe";
				config["installer"]!["installHandoffProbe"] = probe;
				File.WriteAllText(manifest, config.ToJsonString());
				File.WriteAllBytes(Path.Combine(directory.FullName, "coordinator.exe"), Array.Empty<byte>());
			});
			MarketplaceTool tool = MakeTool(id, "Install handoff", latest: deployment);
			ToolCatalog Create() => CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException(),
				_ => false, () => true, () => TestSystemMsiExecPath,
				msiPackageIdentityReader: identityReader, msiProductResolver: resolver, processRunner: processRunner);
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
				Assert.Equal(probe ? 1 : 0, probes);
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

		ToolCatalog CreateProbeCatalog(IProcessRunner processRunner, MsiCommandRunner? installer = null, MsiProductResolver? resolver = null, ILogger<ToolCatalog>? logger = null)
			=> CreateCatalogWithMsiSeams(installer ?? ((_, _, _) => throw new InvalidOperationException("Detection must not run an installer.")),
				(FileReference _, out string code) => throw new InvalidOperationException("Use the identity reader."),
				_ => false, () => true, () => TestSystemMsiExecPath,
				msiPackageIdentityReader: (FileReference _, out MsiPackageIdentityInfo? identity) =>
				{
					identity = new MsiPackageIdentityInfo(ManifestProductCode, "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE", "1.0.0");
					return true;
				}, msiProductResolver: resolver ?? ((_, _, _, _) => new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null)), processRunner: processRunner, logger: logger);

		static MarketplaceToolDeployment MakeProbeDeployment(string id) => MakeMarketplaceDeployment(id, "1.0.0", directory =>
		{
			WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true, upgradeCode: "AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE");
			string path = Path.Combine(directory.FullName, "Toolbox.json");
			System.Text.Json.Nodes.JsonObject manifest = JsonNode.Parse(File.ReadAllText(path))!.AsObject();
			manifest["installer"]!["installHandoff"] = "coordinator.exe";
			manifest["installer"]!["installHandoffProbe"] = true;
			File.WriteAllText(path, manifest.ToJsonString());
			File.WriteAllBytes(Path.Combine(directory.FullName, "coordinator.exe"), Array.Empty<byte>());
		});

		sealed class ProbeProcessRunner : IProcessRunner
		{
			readonly Func<ContainedLaunch, IAwaitableProcessHandle> _start;

			public ProbeProcessRunner(Func<ContainedLaunch, IAwaitableProcessHandle> start) => _start = start;

			public void Start(ILaunchBlock launch) => throw new NotSupportedException();

			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch) => _start(Assert.IsType<ContainedLaunch>(launch));
		}

		sealed class ProbeProcessHandle : IAwaitableProcessHandle
		{
			readonly Func<CancellationToken, Task<int>> _wait;
			public TaskCompletionSource WaitStarted { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public bool Disposed { get; private set; }

			public ProbeProcessHandle(Func<CancellationToken, Task<int>> wait) => _wait = wait;

			public Task<int> WaitForExitAsync(CancellationToken ct)
			{
				WaitStarted.TrySetResult();
				return _wait(ct);
			}

			public ValueTask DisposeAsync()
			{
				Disposed = true;
				return ValueTask.CompletedTask;
			}
		}
	}
}

