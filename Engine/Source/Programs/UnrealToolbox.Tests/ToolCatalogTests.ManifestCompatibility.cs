// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Reflection;
using System.Text.Json;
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
		[InlineData(false)]
		[InlineData(true)]
		public async Task RuntimeExtensionMetadataDoesNotDisableInstalledToolsOrRelaxAuthoring(bool hasInstaller)
		{
			ToolId toolId = new ToolId("runtime-extension-metadata");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000201"));
			DirectoryReference directory = CreateManagedStagingDirectory(toolId, deploymentId);
			FileReference manifestFile = FileReference.Combine(directory, "Toolbox.json");
			string manifest = CreateRuntimeExtensionMetadataManifest(hasInstaller);
			FileReference.WriteAllText(manifestFile, manifest);
			if (hasInstaller)
			{
				File.WriteAllBytes(Path.Combine(directory.FullName, "Tool.msi"), Array.Empty<byte>());
			}
			WriteState(new PersistedToolState(toolId, deploymentId));

			await using ToolCatalog catalog = CreateCatalog();
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.LifecycleError);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.Equal(directory, current.Dir);
			Assert.True(current.Config.ManualInstall);
			Assert.Equal("Tool.exe", current.Config.RunCommand?.FileName);
			Assert.Equal(hasInstaller, current.Config.Installer != null);
			ToolExtensionInfo extension = Assert.Single(item.ToolExtensions);
			Assert.Equal("example.runtime-test", extension.Id);
			Assert.Equal("informational", extension.Management);

			// Runtime reads must not turn a future package into a lossy authoring round trip.
			Assert.Throws<JsonException>(() => ToolManifestJson.Load(manifestFile));
			Assert.Equal(manifest, FileReference.ReadAllText(manifestFile));
			if (hasInstaller)
			{
				Assert.Throws<InvalidDataException>(() => MsiInstallerManifest.LoadIfPresent(manifestFile, directory));
			}
		}

		[Theory]
		[InlineData("root")]
		[InlineData("launch")]
		[InlineData("launch-array")]
		[InlineData("installer")]
		[InlineData("manual-install-type")]
		[InlineData("extension-type")]
		[InlineData("extension-policy")]
		[InlineData("extension-path")]
		public async Task RuntimeExtensionMetadataStillRejectsInvalidBehavior(string invalidField)
		{
			ToolId toolId = new ToolId("runtime-extension-invalid-behavior");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000202"));
			DirectoryReference directory = CreateManagedStagingDirectory(toolId, deploymentId);
			bool hasInstaller = invalidField == "installer";
			string manifest = CreateRuntimeExtensionMetadataManifest(hasInstaller);
			string invalidManifest = invalidField switch
			{
				"root" => manifest.Replace("\"manualInstall\": true", "\"manualInstal\": true", StringComparison.Ordinal),
				"launch" => manifest.Replace("\"fileName\": \"Tool.exe\"", "\"fileName\": \"Tool.exe\", \"futureLaunchPolicy\": true", StringComparison.Ordinal),
				"launch-array" => manifest.Replace("{ \"fileName\": \"Tool.exe\" }", "[{ \"fileName\": \"Tool.exe\", \"futureLaunchPolicy\": true }]", StringComparison.Ordinal),
				"installer" => manifest.Replace("\"type\": \"msi\"", "\"type\": \"msi\", \"futureInstallerPolicy\": true", StringComparison.Ordinal),
				"manual-install-type" => manifest.Replace("\"manualInstall\": true", "\"manualInstall\": \"true\"", StringComparison.Ordinal),
				"extension-type" => manifest.Replace("\"management\": \"informational\"", "\"management\": 123", StringComparison.Ordinal),
				"extension-policy" => manifest.Replace("\"policy\": \"optional\"", "\"policy\": \"future-policy\"", StringComparison.Ordinal),
				"extension-path" => manifest.Replace("\"management\": \"informational\"", "\"management\": \"informational\", \"sourcePath\": \"../outside.vsix\"", StringComparison.Ordinal),
				_ => throw new ArgumentException("Unknown fixture mutation.", nameof(invalidField)),
			};
			Assert.NotEqual(manifest, invalidManifest);
			FileReference.WriteAllText(FileReference.Combine(directory, "Toolbox.json"), invalidManifest);
			if (hasInstaller)
			{
				File.WriteAllBytes(Path.Combine(directory.FullName, "Tool.msi"), Array.Empty<byte>());
			}
			WriteState(new PersistedToolState(toolId, deploymentId));

			await using ToolCatalog catalog = CreateCatalog();
			catalog.UpdateMainThread();

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.NotNull(item.LifecycleError);
			Assert.Null(Assert.IsType<CurrentToolDeploymentInfo>(item.Current).Dir);
			Assert.Empty(item.ToolExtensions);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task RuntimeExtensionMetadataPreservesMsiActivationGuards(bool incomingOnly)
		{
			ToolId toolId = new ToolId("runtime-extension-msi-guards");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000203"));
			int runnerCalls = 0;
			int packageReads = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				throw new InvalidOperationException("This test must not run an installer.");
			};
			MsiPackageProductCodeReader packageReader = (FileReference _, out string productCode) =>
			{
				Interlocked.Increment(ref packageReads);
				productCode = String.Empty;
				return false;
			};
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner, packageReader, _ => throw new InvalidOperationException("No MSI registration query is expected."),
				() => true, () => TestSystemMsiExecPath);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(deploymentId.Id.ToString(), "1.0", directory =>
			{
				File.WriteAllBytes(Path.Combine(directory.FullName, "Tool.msi"), Array.Empty<byte>());
				File.WriteAllText(Path.Combine(directory.FullName, incomingOnly ? "Toolbox.json.incoming" : "Toolbox.json"),
					CreateRuntimeExtensionMetadataManifest(hasInstaller: true));
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "Runtime metadata guard", latest: deployment));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Null(item.Current);
			PendingToolDeploymentInfo pending = Assert.IsType<PendingToolDeploymentInfo>(item.Pending);
			Assert.True(pending.Failed);
			// Unknown metadata must not bypass either incoming activation or package identity validation.
			Assert.Equal(incomingOnly ? 0 : 1, Volatile.Read(ref packageReads));
			Assert.Equal(0, Volatile.Read(ref runnerCalls));
		}

		[Fact]
		public async Task ToolOwnedCatalogMetadataNeverBecomesManagedDeploymentOrApplicationVersion()
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create(revision: "1000");
			DeploySettings settings = new DeploySettings { ToolOwnedTools = ToolOwnedDescriptorFixture.Section(descriptor) };
			ToolboxToolMarketplace source = new ToolboxToolMarketplace(settings, NullLogger<ToolboxToolMarketplace>.Instance, () => true);
			MarketplaceTool tool = Assert.Single(await source.GetToolsAsync(CancellationToken.None));
			await using ToolCatalog catalog = CreateCatalog(source);
			ApplyAndFlush(catalog, tool);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(ToolboxToolMarketplace.BuiltInSource, item.Source);
			Assert.Equal("1000", GetCatalogToolOwnedRevision(item));
			Assert.False(item.IsInstallReady);
			Assert.Null(item.Current);
			Assert.Null(item.Latest);
			Assert.Null(item.ObservedVersion);
			item.Install();
			Assert.Null(item.Pending);

			descriptor.Revision = "1";
			settings.ToolOwnedTools = ToolOwnedDescriptorFixture.Section(descriptor);
			ApplyAndFlush(catalog, Assert.Single(await source.GetToolsAsync(CancellationToken.None)));
			Assert.Equal("1", GetCatalogToolOwnedRevision(item));
			Assert.Null(item.Current);
			Assert.Null(item.Latest);
			Assert.Null(item.ObservedVersion);
			Assert.Null(item.Pending);
		}

		static string GetCatalogToolOwnedRevision(IToolCatalogItem item)
		{
			FieldInfo? stateField = item.GetType().GetField("_mainThreadState", BindingFlags.Instance | BindingFlags.Public);
			Assert.NotNull(stateField);
			object? state = stateField.GetValue(item);
			Assert.NotNull(state);
			PropertyInfo? integrationProperty = state.GetType().GetProperty("ToolOwnedIntegration");
			Assert.NotNull(integrationProperty);
			return Assert.IsType<ToolOwnedIntegration>(integrationProperty.GetValue(state)).Revision;
		}

		[Theory]
		[InlineData("source")]
		[InlineData("id")]
		[InlineData("deployment")]
		[InlineData("current")]
		[InlineData("msi")]
		[InlineData("managed-fallback")]
		public async Task CatalogRejectsToolOwnedContractMismatchWithoutReplacingTrustedEntry(string mismatch)
		{
			MarketplaceTool trusted = MakeToolOwnedMarketplaceTool();
			int extractionCalls = 0;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(extract: _ => Interlocked.Increment(ref extractionCalls));
			MarketplaceTool invalid = mismatch switch
			{
				"source" => trusted with { Source = new ToolSourceInfo(ToolSourceKind.External, "Conflicting source") },
				"id" => trusted with { Id = new ToolId("conflicting-id") },
				"deployment" => trusted with { LatestDeployment = deployment },
				"current" => trusted with { CurrentDeployment = MakeCurrent() },
				"msi" => trusted with { MsiProductId = ManifestProductCode },
				"managed-fallback" => trusted with { ToolOwnedIntegration = null, LatestDeployment = deployment },
				_ => throw new ArgumentException("Unknown contract mismatch.", nameof(mismatch)),
			};
			invalid = invalid with { Name = "Rejected replacement" };
			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, trusted);
			ApplyAndFlush(catalog, invalid);

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(trusted.Id, item.Id);
			Assert.Equal(trusted.Name, item.Name);
			Assert.Equal(trusted.Source, item.Source);
			Assert.Null(item.Latest);
			Assert.Null(item.Current);
			item.Install();
			Assert.Null(item.Pending);
			Assert.Equal(0, Volatile.Read(ref extractionCalls));
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task InvalidCompetingSourceDoesNotSuppressOwnerRefresh(bool toolOwned, bool competitorFirst)
		{
			ToolId id = new ToolId("valid-owner-invalid-competitor");
			ToolSourceInfo source = ToolboxToolMarketplace.BuiltInSource;
			MarketplaceTool trusted = toolOwned ? MakeToolOwnedTransition(id, source) : MakeManagedToolForOwnershipTransition(id, source);
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create(id.ToString(), revision: "integration-2");
			descriptor.Name = "Updated owner";
			MarketplaceTool updated = trusted with
			{
				Name = descriptor.Name,
				ToolOwnedIntegration = toolOwned ? new ToolOwnedIntegration(descriptor, source) : null,
				LatestDeployment = toolOwned ? null : MakeMarketplaceDeployment("000000000000000000000100", "3.0"),
			};
			MarketplaceTool invalid = MakeToolOwnedTransition(id, new ToolSourceInfo(ToolSourceKind.External, "Invalid competitor"))
				with { MsiProductId = ManifestProductCode };
			Assert.True(updated.HasValidLifecycleContract);
			Assert.False(invalid.HasValidLifecycleContract);
			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, trusted);
			ApplyAndFlush(catalog, competitorFirst ? invalid : updated, competitorFirst ? updated : invalid);

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal("Updated owner", item.Name);
			Assert.Equal(source, item.Source);
			Assert.Null(item.Pending);
			if (toolOwned)
			{
				Assert.Equal("integration-2", GetCatalogToolOwnedRevision(item));
				Assert.Null(item.Current);
				Assert.Null(item.Latest);
			}
			else
			{
				Assert.NotNull(item.Current);
				Assert.Equal(trusted.CurrentDeployment?.Id, item.Current.Id);
				Assert.Equal(updated.LatestDeployment?.Id, item.Latest?.Id);
				Assert.Equal("3.0", item.Latest?.Version);
				Assert.True(item.IsInstallReady);
			}
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task InvalidOwnerCandidateDoesNotFallBackToCompetingSource(bool toolOwned, bool competitorFirst)
		{
			ToolId id = new ToolId("invalid-owner-valid-competitor");
			ToolSourceInfo source = ToolboxToolMarketplace.BuiltInSource;
			MarketplaceTool trusted = toolOwned ? MakeToolOwnedTransition(id, source) : MakeManagedToolForOwnershipTransition(id, source);
			MarketplaceTool invalid = MakeToolOwnedTransition(id, source) with { MsiProductId = ManifestProductCode };
			MarketplaceTool competitor = MakeTool(id, "Competing source", latest: MakeMarketplaceDeployment(),
				source: new ToolSourceInfo(ToolSourceKind.External, "Other source"));
			Assert.False(invalid.HasValidLifecycleContract);
			Assert.True(competitor.HasValidLifecycleContract);
			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, trusted);
			ApplyAndFlush(catalog, competitorFirst ? competitor : invalid, competitorFirst ? invalid : competitor);

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(trusted.Name, item.Name);
			Assert.Equal(source, item.Source);
			Assert.Equal(trusted.CurrentDeployment?.Id, item.Current?.Id);
			Assert.Equal(trusted.LatestDeployment?.Id, item.Latest?.Id);
			Assert.Null(item.Pending);
			if (toolOwned)
			{
				Assert.Equal("integration-1", GetCatalogToolOwnedRevision(item));
			}
			else
			{
				Assert.True(item.IsInstallReady);
			}
		}

		[Fact]
		public async Task ToolOwnedSourceCannotAdoptExistingManagedCatalogEntry()
		{
			MarketplaceTool toolOwned = MakeToolOwnedMarketplaceTool();
			ToolSourceInfo managedSource = new ToolSourceInfo(ToolSourceKind.Horde, "Existing managed source");
			MarketplaceTool managed = MakeTool(toolOwned.Id, "Existing managed tool", current: MakeCurrent(),
				latest: MakeMarketplaceDeployment(), source: managedSource);
			await using ToolCatalog catalog = CreateCatalog();
			ApplyAndFlush(catalog, managed);
			ApplyAndFlush(catalog, toolOwned);

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(managedSource, item.Source);
			Assert.Equal(managed.Name, item.Name);
			Assert.NotNull(item.Current);
			Assert.NotNull(item.Latest);
		}

		[Theory]
		[InlineData("install")]
		[InlineData("install-async")]
		[InlineData("uninstall")]
		[InlineData("update-handoff")]
		public async Task ToolOwnedTransitionBlocksManagedMutationAndPreservesLaunch(string operation)
		{
			ToolId id = new ToolId("tool-owned-transition");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Owner");
			int extractionCalls = 0;
			MarketplaceTool managed = MakeManagedToolForOwnershipTransition(id, source, _ => Interlocked.Increment(ref extractionCalls));
			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, managed);
			ApplyAndFlush(catalog, managed);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(item.IsInstallReady);
			Assert.NotNull(item.ManagedToolsRoot);
			Assert.True(item.TryGetOperationDeployment(out CurrentToolDeploymentInfo? before));
			Assert.True(catalog.HandleToolUpdate(new ToolUpdateRequest("status", id.ToString())).UpdateAvailable);

			ApplyAndFlush(catalog, MakeToolOwnedTransition(id, source));
			Assert.True(item.TryGetOperationDeployment(out CurrentToolDeploymentInfo? after));
			Assert.Same(before, after);
			Assert.True(Assert.IsAssignableFrom<IToolProfileCatalogItem>(item).CanRun);
			if (operation == "update-handoff")
			{
				ToolUpdateResponse status = catalog.HandleToolUpdate(new ToolUpdateRequest("status", id.ToString()));
				Assert.False(status.UpdateAvailable);
				Assert.False(status.CanInstall);
				Assert.Contains("lifecycle owner", status.InstallBlockReason);
				ToolUpdateResponse response = catalog.HandleToolUpdate(new ToolUpdateRequest("update", id.ToString(), managed.LatestDeployment!.Id.ToString()));
				Assert.False(response.Ok);
				Assert.Equal("unavailable", response.State);
			}
			else if (operation == "install-async")
			{
				await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			}
			else if (operation == "uninstall")
			{
				item.Uninstall();
			}
			else
			{
				item.Install();
			}
			if (GetDeploymentTaskOrNull(catalog, id) is ToolCatalog.DeploymentTask task)
			{
				await WaitForDeploymentTaskAsync(task);
			}
			catalog.UpdateMainThread();

			Assert.Equal(0, Volatile.Read(ref extractionCalls));
			Assert.Same(before, item.Current);
			Assert.Null(item.Pending);
			Assert.False(item.IsInstallReady);
			Assert.True(FileReference.Exists(FileReference.Combine(before!.Dir!, "ObservedTool.exe")));
		}

		[Fact]
		public async Task ToolOwnedTransitionDoesNotQueueRetainedAutomaticUpdate()
		{
			ToolId id = new ToolId("tool-owned-auto-transition");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Owner");
			MarketplaceTool managed = MakeManagedToolForOwnershipTransition(id, source);
			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, managed);
			ApplyAndFlush(catalog, managed);
			Assert.NotNull(Assert.Single(((IToolCatalog)catalog).Items).ManagedToolsRoot);

			catalog.AutoUpdate = true;
			ApplyAndFlush(catalog, MakeToolOwnedTransition(id, source));

			Assert.Null(GetDeploymentTaskOrNull(catalog, id));
			Assert.False(Assert.Single(((IToolCatalog)catalog).Items).IsInstallReady);
		}

		[Fact]
		public async Task ToolOwnedTransitionRemainsBlockedAfterRestartAndManagedRefresh()
		{
			ToolId id = new ToolId("tool-owned-transition-restart");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Owner");
			MarketplaceTool managed = MakeManagedToolForOwnershipTransition(id, source);
			await using (ToolCatalog catalog = CreateCatalog())
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, managed);
				ApplyAndFlush(catalog, managed);
				ApplyAndFlush(catalog, MakeToolOwnedTransition(id, source));
			}

			await using ToolCatalog restarted = CreateCatalog();
			restarted.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.True(item.TryGetOperationDeployment(out CurrentToolDeploymentInfo? installed));
			item.Uninstall();
			Assert.Null(GetDeploymentTaskOrNull(restarted, id));
			restarted.AutoUpdate = true;
			ApplyAndFlush(restarted, managed);
			item.Install();
			Assert.Null(GetDeploymentTaskOrNull(restarted, id));
			Assert.False(item.IsInstallReady);
			Assert.Same(installed, item.Current);
			Assert.True(item.TryGetOperationDeployment(out _));
		}

		[Fact]
		public async Task ToolOwnedTransitionBlocksMsiRepairAndDeferredUpdate()
		{
			int installerCalls = 0;
			await using ToolCatalog catalog = CreateRepairCatalog((_, _, _) =>
			{
				Interlocked.Increment(ref installerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			});
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog);
			Assert.True(item.CanRepair);
			ToolSourceInfo source = Assert.IsType<ToolSourceInfo>(item.Source);
			MarketplaceToolDeployment next = MakeMarketplaceDeployment("000000000000000000000099", "2.0");
			ApplyAndFlush(catalog, MakeTool(item.Id, item.Name, latest: next, source: source));
			Assert.True(catalog.HandleToolUpdate(new ToolUpdateRequest("status", item.Id.ToString())).UpdateAvailable);
			object completed = GetDeploymentTask(catalog, item.Id);
			int previousCalls = Volatile.Read(ref installerCalls);

			ApplyAndFlush(catalog, MakeToolOwnedTransition(item.Id, source));
			item.Repair();
			ToolUpdateResponse response = catalog.HandleToolUpdate(
				new ToolUpdateRequest("update", item.Id.ToString(), next.Id.ToString(), new[] { 1234 }),
				_ => throw new InvalidOperationException("A blocked update must not capture processes."));

			Assert.False(item.CanRepair);
			Assert.False(response.Ok);
			Assert.False(response.UpdateAvailable);
			Assert.Equal("unavailable", response.State);
			Assert.Same(completed, GetDeploymentTask(catalog, item.Id));
			Assert.Equal(previousCalls, Volatile.Read(ref installerCalls));
		}

		[Fact]
		public async Task ToolOwnedTransitionSurvivesRetrySavingCompletedDeployment()
		{
			ToolId id = new ToolId("tool-owned-transition-save-recovery");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Owner");
			MarketplaceTool managed = MakeManagedToolForOwnershipTransition(id, source);
			bool allowSave = false;
			await using ToolCatalog catalog = CreateCatalogWithStateWriter((file, data, _) =>
			{
				if (!allowSave)
				{
					throw new IOException("Storage is temporarily unavailable.");
				}
				FileReference.WriteAllBytes(file, data);
				return Task.CompletedTask;
			});
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, managed);
			ApplyAndFlush(catalog, managed);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.True(item.CanRetrySaving);

			ApplyAndFlush(catalog, MakeToolOwnedTransition(id, source));
			allowSave = true;
			await item.RetrySavingAsync();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();

			Assert.False(item.CanRetrySaving);
			Assert.False(item.IsInstallReady);
			Assert.Equal(managed.LatestDeployment!.Id, item.Current?.Id);
			object completed = GetDeploymentTask(catalog, id);
			item.Uninstall();
			Assert.Same(completed, GetDeploymentTask(catalog, id));
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.True(Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).GetProperty("lifecycleTransitionBlocked").GetBoolean());
		}

		[Fact]
		public async Task ToolOwnedConflictFromAnotherSourceDoesNotBlockManagedOwner()
		{
			ToolId id = new ToolId("tool-owned-source-conflict");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Owner");
			int extractionCalls = 0;
			MarketplaceTool managed = MakeManagedToolForOwnershipTransition(id, source, _ => Interlocked.Increment(ref extractionCalls));
			await using ToolCatalog catalog = CreateCatalog();
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, managed);
			ApplyAndFlush(catalog, managed);
			ApplyAndFlush(catalog, MakeToolOwnedTransition(id, new ToolSourceInfo(ToolSourceKind.External, "Other source")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(source, item.Source);
			Assert.True(item.IsInstallReady);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();

			Assert.Equal(1, Volatile.Read(ref extractionCalls));
			Assert.Equal(managed.LatestDeployment!.Id, item.Current?.Id);
		}

		[Theory]
		[InlineData(false, true)]
		[InlineData(true, true)]
		[InlineData(false, false)]
		[InlineData(true, false)]
		public async Task ToolOwnedTransitionDuringExtractionStopsManagedReplacement(bool usesCommands, bool sameSource)
		{
			ToolId id = new ToolId("inflight-extraction-transition");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Owner");
			TaskCompletionSource extracted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			RecordingProcessRunner runner = new RecordingProcessRunner();
			MarketplaceTool managed = MakeManagedToolForOwnershipTransition(id, source);
			CurrentToolDeploymentInfo before = Assert.IsType<CurrentToolDeploymentInfo>(managed.CurrentDeployment);
			ToolConfig nextConfig = new ToolConfig();
			if (usesCommands)
			{
				before.Config.UninstallCommand = new ToolCommand { FileName = "remove.exe" };
				nextConfig.InstallCommand = new ToolCommand { FileName = "install.exe" };
			}
			string? stagingPath = null;
			MarketplaceToolDeployment latest = managed.LatestDeployment! with
			{
				// No MSI is involved, so the plain extraction below is the one Toolbox runs.
				ExtractWithMsiHashesAsync = null,
				ExtractAsync = async (directory, _) =>
				{
					stagingPath = directory.FullName;
					ToolManifestJson.Save(new FileReference(Path.Combine(directory.FullName, "Toolbox.json")), nextConfig);
					extracted.TrySetResult();
					// Deliberately ignore cancellation. The catalog must check authority after extraction.
					await release.Task;
				},
			};
			managed = managed with { LatestDeployment = latest };
			await using ToolCatalog catalog = CreateCatalog(runner);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, managed);
			ApplyAndFlush(catalog, managed);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			try
			{
				await extracted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				ApplyAndFlush(catalog, MakeToolOwnedTransition(id, sameSource ? source : new ToolSourceInfo(ToolSourceKind.External, "Other")));
			}
			finally
			{
				release.TrySetResult();
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.False(Directory.Exists(stagingPath));
			if (sameSource)
			{
				Assert.True(FileReference.Exists(FileReference.Combine(before.Dir!, "ObservedTool.exe")));
				Assert.Null(runner.AwaitableLaunch);
				Assert.Same(before, item.Current);
				Assert.False(DirectoryReference.Exists(ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, id, latest.Id)));
				Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
				Assert.True(item.TryGetOperationDeployment(out _));
			}
			else
			{
				Assert.Equal(latest.Id, item.Current?.Id);
				Assert.Null(item.Pending);
				if (usesCommands)
				{
					Assert.NotNull(runner.AwaitableLaunch);
				}
			}
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(sameSource, savedItem.TryGetProperty("lifecycleTransitionBlocked", out JsonElement blocked) && blocked.GetBoolean());
			Assert.Equal((sameSource ? before.Id : latest.Id).ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task ToolOwnedTransitionAfterRetirementFinishesSameIdPromotion(bool sameSource)
		{
			ToolId id = new ToolId("retired-deployment-transition");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Owner");
			MarketplaceTool managed = MakeManagedToolForOwnershipTransition(id, source);
			CurrentToolDeploymentInfo before = Assert.IsType<CurrentToolDeploymentInfo>(managed.CurrentDeployment);
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(before.Id, before.Version)
			{
				ExtractAsync = (directory, _) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "ObservedTool.exe"), "retained executable");
					ToolManifestJson.Save(new FileReference(Path.Combine(directory.FullName, "Toolbox.json")), new ToolConfig
					{
						RunCommand = new ToolCommand { FileName = "ObservedTool.exe" },
						InstallCommand = new ToolCommand { FileName = "install.exe" },
					});
					return Task.CompletedTask;
				},
			};
			managed = managed with { LatestDeployment = latest };
			RecordingProcessRunner runner = new RecordingProcessRunner();
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			ToolCatalog? activeCatalog = null;
			bool armed = false;
			bool transitioned = false;
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, builder,
				NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, processRunner: runner, requestCleanup: () =>
				{
					if (armed && !transitioned)
					{
						transitioned = true;
						ApplyAndFlush(activeCatalog!, MakeToolOwnedTransition(id, sameSource ? source : new ToolSourceInfo(ToolSourceKind.External, "Other")));
						activeCatalog!.CleanupOnce();
					}
				});
			activeCatalog = catalog;
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, managed);
			ApplyAndFlush(catalog, managed);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			armed = true;
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();

			Assert.True(transitioned);
			Assert.Equal("retained executable", FileReference.ReadAllText(FileReference.Combine(before.Dir!, "ObservedTool.exe")));
			Assert.Equal(before.Id, item.Current?.Id);
			Assert.True(Assert.IsAssignableFrom<IToolProfileCatalogItem>(item).CanRun);
			if (sameSource)
			{
				Assert.Same(before, item.Current);
				Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
				Assert.Null(runner.AwaitableLaunch);
				Assert.False(item.IsInstallReady);
			}
			else
			{
				Assert.Null(item.Pending);
				Assert.NotNull(runner.AwaitableLaunch);
			}
			Assert.True(catalog.CleanupOnce());
			Assert.True(FileReference.Exists(FileReference.Combine(before.Dir!, "ObservedTool.exe")));
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(before.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.Equal(sameSource, savedItem.TryGetProperty("lifecycleTransitionBlocked", out JsonElement blocked) && blocked.GetBoolean());
		}

		[Theory]
		[InlineData(true, true)]
		[InlineData(true, false)]
		[InlineData(false, true)]
		[InlineData(false, false)]
		public async Task ToolOwnedTransitionDuringPromotionRetryPreservesAdmittedReplacement(bool sameId, bool sameSource)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows denies directory promotion while an extracted file is open.");
			ToolId id = new ToolId("promotion-retry-transition");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Owner");
			MarketplaceTool managed = MakeManagedToolForOwnershipTransition(id, source);
			CurrentToolDeploymentInfo before = Assert.IsType<CurrentToolDeploymentInfo>(managed.CurrentDeployment);
			FileStream? heldPayload = null;
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(sameId ? before.Id : managed.LatestDeployment!.Id, "1.0")
			{
				ExtractAsync = (directory, _) =>
				{
					string executable = Path.Combine(directory.FullName, "ObservedTool.exe");
					File.WriteAllText(executable, "retained executable");
					ToolManifestJson.Save(new FileReference(Path.Combine(directory.FullName, "Toolbox.json")), new ToolConfig
					{
						RunCommand = new ToolCommand { FileName = "ObservedTool.exe" },
						InstallCommand = new ToolCommand { FileName = "install.exe" },
					});
					heldPayload = File.OpenRead(executable);
					return Task.CompletedTask;
				},
			};
			managed = managed with { LatestDeployment = latest };
			RecordingProcessRunner runner = new RecordingProcessRunner();
			CapturingLogger<ToolCatalog> logger = new CapturingLogger<ToolCatalog>();
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), logger, telemetry, builder,
				NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, processRunner: runner, toolProcessIdProbe: _ => null);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, managed);
			ApplyAndFlush(catalog, managed);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			Task completion = WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			try
			{
				await Task.WhenAny(logger.WarningLogged.Task, completion).WaitAsync(TimeSpan.FromSeconds(30));
				Assert.True(logger.WarningLogged.Task.IsCompleted, "A file lock must reach the promotion retry.");
				(Exception _, string message) = await logger.WarningLogged.Task;
				Assert.Contains("Retrying staging promotion", message, StringComparison.Ordinal);
				ApplyAndFlush(catalog, MakeToolOwnedTransition(id, sameSource ? source : new ToolSourceInfo(ToolSourceKind.External, "Other")));
			}
			finally
			{
				heldPayload?.Dispose();
				await completion;
			}
			catalog.UpdateMainThread();

			if (sameSource)
			{
				Assert.Same(before, item.Current);
				Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
				Assert.Null(runner.AwaitableLaunch);
				Assert.Equal(sameId, DirectoryReference.Exists(ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, id, latest.Id)));
			}
			else
			{
				Assert.Equal(latest.Id, item.Current?.Id);
				Assert.Null(item.Pending);
				Assert.NotNull(runner.AwaitableLaunch);
			}
			Assert.True(catalog.CleanupOnce());
			Assert.True(FileReference.Exists(FileReference.Combine(item.Current!.Dir!, "ObservedTool.exe")));
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task ToolOwnedTransitionDuringProcessCheckStopsNextMutation(bool uninstall, bool usesCommands)
		{
			ToolId id = new ToolId("inflight-process-check-transition");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Owner");
			MarketplaceTool managed = MakeManagedToolForOwnershipTransition(id, source);
			CurrentToolDeploymentInfo before = Assert.IsType<CurrentToolDeploymentInfo>(managed.CurrentDeployment);
			if (usesCommands)
			{
				before.Config.UninstallCommand = new ToolCommand { FileName = "remove.exe" };
			}
			int currentPathChecks = 0;
			TaskCompletionSource checking = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using ManualResetEventSlim release = new ManualResetEventSlim();
			RecordingProcessRunner runner = new RecordingProcessRunner();
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("transition-tests");
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance,
				null, null, _configFile, _toolsDir, processRunner: runner, isWindows: () => true,
				toolProcessIdProbe: path =>
				{
					if (path == before.Dir!.FullName && Interlocked.Increment(ref currentPathChecks) == (uninstall ? 1 : 2))
					{
						checking.TrySetResult();
						if (!release.Wait(TimeSpan.FromSeconds(30)))
						{
							throw new TimeoutException("The test did not release the process check.");
						}
					}
					return null;
				});
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, managed);
			ApplyAndFlush(catalog, managed);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			if (uninstall)
			{
				item.Uninstall();
			}
			else
			{
				item.Install();
			}
			try
			{
				await checking.Task.WaitAsync(TimeSpan.FromSeconds(30));
				ApplyAndFlush(catalog, MakeToolOwnedTransition(id, source));
			}
			finally
			{
				release.Set();
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Null(runner.AwaitableLaunch);
			Assert.Same(before, item.Current);
			Assert.False(item.IsInstallReady);
			Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
			Assert.True(item.TryGetOperationDeployment(out _));
			// The synchronous refresh seam does not persist. Shutdown saves an uninstall stopped before mutation.
			await catalog.DisposeAsync();
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray());
			Assert.True(savedItem.GetProperty("lifecycleTransitionBlocked").GetBoolean());
			Assert.Equal(before.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
		}

		[Theory]
		[InlineData("update")]
		[InlineData("uninstall")]
		[InlineData("repair")]
		public async Task ToolOwnedTransitionWhileMsiQueuedDoesNotStartInstaller(string operation)
		{
			int calls = 0;
			await using ToolCatalog catalog = CreateRepairCatalog((_, _, _) =>
			{
				Interlocked.Increment(ref calls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			});
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog);
			CurrentToolDeploymentInfo before = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			ToolSourceInfo source = Assert.IsType<ToolSourceInfo>(item.Source);
			MarketplaceToolDeployment next = MakeMarketplaceDeployment("000000000000000000000099", "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true));
			ApplyAndFlush(catalog, MakeTool(item.Id, item.Name, latest: next, source: source));
			SemaphoreSlim gate = Assert.IsType<SemaphoreSlim>(typeof(ToolCatalog).GetField("_msiSemaphore", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(catalog));
			await gate.WaitAsync();
			try
			{
				if (operation == "repair")
				{
					item.Repair();
				}
				else if (operation == "uninstall")
				{
					item.Uninstall();
				}
				else
				{
					item.Install();
				}
				string waitingMessage = operation == "repair" ? "Waiting to repair..." : operation == "uninstall" ? "Waiting to run installer..." : "Waiting to install...";
				using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));
				do
				{
					await Task.Delay(10, timeout.Token);
					catalog.UpdateMainThread();
				}
				while (item.Pending?.Message != waitingMessage);
				ApplyAndFlush(catalog, MakeToolOwnedTransition(item.Id, source));
			}
			finally
			{
				gate.Release();
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();
			Assert.Equal(1, Volatile.Read(ref calls));
			Assert.Same(before, item.Current);
			Assert.False(item.IsInstallReady);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray());
			Assert.True(savedItem.GetProperty("lifecycleTransitionBlocked").GetBoolean());
			Assert.Equal(before.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.True(!savedItem.TryGetProperty("msiLifecycleIntent", out JsonElement intent) || intent.ValueKind == JsonValueKind.Null);
		}

		[Theory]
		[InlineData("install")]
		[InlineData("update")]
		[InlineData("uninstall")]
		[InlineData("replace-after-uninstall")]
		public async Task ToolOwnedTransitionDuringCommandPreservesCompletedAction(string operation)
		{
			ToolId id = new ToolId("inflight-command-transition");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Owner");
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<int> exit = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
			RecordingProcessRunner runner = new RecordingProcessRunner(new ControlledProcessHandle(started, exit));
			MarketplaceTool managed = MakeManagedToolForOwnershipTransition(id, source);
			ToolConfig nextConfig = new ToolConfig { InstallCommand = new ToolCommand { FileName = "install.exe" } };
			if (operation == "update")
			{
				nextConfig.UpdateCommand = new ToolCommand { FileName = "update.exe" };
			}
			if (operation is "uninstall" or "replace-after-uninstall")
			{
				managed.CurrentDeployment!.Config.UninstallCommand = new ToolCommand { FileName = "remove.exe" };
			}
			MarketplaceToolDeployment next = managed.LatestDeployment! with
			{
				// No MSI is involved, so the plain extraction below is the one Toolbox runs.
				ExtractWithMsiHashesAsync = null,
				ExtractAsync = (directory, _) =>
				{
					ToolManifestJson.Save(new FileReference(Path.Combine(directory.FullName, "Toolbox.json")), nextConfig);
					return Task.CompletedTask;
				},
			};
			managed = managed with { LatestDeployment = next };
			await using ToolCatalog catalog = CreateCatalog(runner);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, managed);
			ApplyAndFlush(catalog, managed);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			if (operation == "uninstall")
			{
				item.Uninstall();
			}
			else
			{
				item.Install();
			}
			object deploymentTask = GetDeploymentTask(catalog, id);
			object? firstLaunch = null;
			try
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(30));
				firstLaunch = runner.AwaitableLaunch;
				ApplyAndFlush(catalog, MakeToolOwnedTransition(id, source));
				Assert.False(GetDeploymentTaskIsCompleted(deploymentTask));
			}
			finally
			{
				exit.TrySetResult(0);
			}
			await WaitForDeploymentTaskAsync(deploymentTask);
			catalog.UpdateMainThread();
			Assert.Same(firstLaunch, runner.AwaitableLaunch);
			Assert.False(item.IsInstallReady);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray());
			Assert.True(savedItem.GetProperty("lifecycleTransitionBlocked").GetBoolean());
			if (operation is "uninstall" or "replace-after-uninstall")
			{
				Assert.Null(item.Current);
				Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
			}
			else
			{
				Assert.Equal(next.Id, item.Current?.Id);
				Assert.Null(item.Pending);
				Assert.Equal(next.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			}
		}

		[Fact]
		public async Task ToolOwnedTransitionDuringMsiPreservesCompletedInstall()
		{
			int calls = 0;
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			await using ToolCatalog catalog = CreateRepairCatalog(async (_, _, cancellationToken) =>
			{
				if (Interlocked.Increment(ref calls) == 2)
				{
					started.TrySetResult();
					await release.Task;
					Assert.False(cancellationToken.IsCancellationRequested);
				}
				return new MsiProcessResult(true, true, false, 0, null);
			});
			IToolCatalogItem item = await InstallRepairFixtureAsync(catalog);
			ToolSourceInfo source = Assert.IsType<ToolSourceInfo>(item.Source);
			MarketplaceToolDeployment next = MakeMarketplaceDeployment("000000000000000000000099", "2.0", directory =>
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true));
			ApplyAndFlush(catalog, MakeTool(item.Id, item.Name, latest: next, source: source));
			item.Install();
			object deploymentTask = GetDeploymentTask(catalog, item.Id);
			try
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(30));
				ApplyAndFlush(catalog, MakeToolOwnedTransition(item.Id, source));
				Assert.False(GetDeploymentTaskIsCompleted(deploymentTask));
			}
			finally
			{
				release.TrySetResult();
			}
			await WaitForDeploymentTaskAsync(deploymentTask);
			catalog.UpdateMainThread();
			Assert.Equal(2, Volatile.Read(ref calls));
			Assert.Equal(next.Id, item.Current?.Id);
			Assert.Null(item.Pending);
			Assert.False(item.IsInstallReady);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray());
			Assert.True(savedItem.GetProperty("lifecycleTransitionBlocked").GetBoolean());
			Assert.Equal(next.Id.ToString(), savedItem.GetProperty("current").GetProperty("id").GetString());
			Assert.True(!savedItem.TryGetProperty("msiLifecycleIntent", out JsonElement intent) || intent.ValueKind == JsonValueKind.Null);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ToolOwnedTransitionDuringLegacyMsiRemovalRecordsRemovalWithoutInstalling(bool installWithCommand)
		{
			ToolId id = new ToolId("inflight-legacy-msi-transition");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.External, "Owner");
			MarketplaceTool managed = MakeManagedToolForOwnershipTransition(id, source) with { MsiProductId = LegacyMsiProductCode };
			MarketplaceToolDeployment next = MakeMarketplaceDeployment("000000000000000000000099", "2.0", directory =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), installWithCommand
					? "{\"installCommand\":{\"fileName\":\"install.exe\"}}" : "{}");
				File.WriteAllBytes(Path.Combine(directory.FullName, "legacy.msi"), Array.Empty<byte>());
			});
			managed = managed with { LatestDeployment = next };
			int calls = 0;
			bool registered = true;
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			RecordingProcessRunner commands = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(async (_, startInfo, _) =>
			{
				Interlocked.Increment(ref calls);
				Assert.Contains("/x", startInfo.ArgumentList);
				started.TrySetResult();
				await release.Task;
				Volatile.Write(ref registered, false);
				return new MsiProcessResult(true, true, false, 0, null);
			}, (FileReference _, out string productCode) =>
			{
				productCode = LegacyMsiProductCode;
				return true;
			}, _ => Volatile.Read(ref registered), () => true, () => TestSystemMsiExecPath, processRunner: commands);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, managed);
			ApplyAndFlush(catalog, managed);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			try
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(30));
				ApplyAndFlush(catalog, MakeToolOwnedTransition(id, source));
			}
			finally
			{
				release.TrySetResult();
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(1, Volatile.Read(ref calls));
			Assert.Null(commands.AwaitableLaunch);
			Assert.Null(item.Current);
			Assert.False(item.IsInstallReady);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray());
			Assert.True(savedItem.GetProperty("lifecycleTransitionBlocked").GetBoolean());
			Assert.Equal(JsonValueKind.Null, savedItem.GetProperty("current").ValueKind);
		}

		MarketplaceTool MakeManagedToolForOwnershipTransition(ToolId id, ToolSourceInfo source, Action<DirectoryInfo>? extract = null)
		{
			ToolDeploymentId currentDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
			DirectoryReference currentDirectory = CreateManagedStagingDirectory(id, currentDeploymentId);
			ToolConfig config = new ToolConfig
			{
				RunCommand = new ToolCommand { FileName = "ObservedTool.exe" },
			};
			FileReference.WriteAllText(FileReference.Combine(currentDirectory, "ObservedTool.exe"), String.Empty);
			ToolManifestJson.Save(FileReference.Combine(currentDirectory, "Toolbox.json"), config);
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(currentDeploymentId, "1.0-installed", currentDirectory, config);
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment("000000000000000000000099", "2.0", directory =>
			{
				extract?.Invoke(directory);
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});
			return MakeTool(id, "Managed tool", current: current, latest: latest, source: source);
		}

		static MarketplaceTool MakeToolOwnedTransition(ToolId id, ToolSourceInfo source)
		{
			ToolOwnedIntegration integration = new ToolOwnedIntegration(ToolOwnedDescriptorFixture.Create(id.ToString()), source);
			return new MarketplaceTool(id, integration.Name, integration.Description, null, null, source, ToolOwnedIntegration: integration);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ManagedArchiveCannotActivateToolOwnedDescriptor(bool omitDescriptorEnvelope)
		{
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create();
			string json = omitDescriptorEnvelope
				? JsonSerializer.Serialize<ToolConfig>(descriptor, ToolManifestJson.SerializerOptions)
				: JsonSerializer.Serialize(descriptor, ToolManifestJson.SerializerOptions);
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(extract: directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), json));
			await using ToolCatalog catalog = CreateCatalog();
			ToolId toolId = new ToolId("managed-archive-tool-owned-mismatch");
			ApplyAndFlush(catalog, MakeTool(toolId, "Mismatched archive", latest: deployment));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Null(item.Current);
			Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
		}

		static MarketplaceTool MakeToolOwnedMarketplaceTool()
		{
			ToolOwnedIntegration integration = new ToolOwnedIntegration(ToolOwnedDescriptorFixture.Create(), ToolboxToolMarketplace.BuiltInSource);
			return new MarketplaceTool(integration.ToolId, integration.Name, integration.Description, null, null,
				integration.Source, ToolOwnedIntegration: integration);
		}

		static string CreateRuntimeExtensionMetadataManifest(bool hasInstaller)
		{
			string installer = hasInstaller
				? $$"""
				  "installer": { "type": "msi", "path": "Tool.msi", "productCode": "{{ManifestProductCode}}" },
				  """
				: String.Empty;
			return $$"""
				{
				  "manualInstall": true,
				  {{installer}}
				  "runCommand": { "fileName": "Tool.exe" },
				  "toolExtensions": [
				    {
				      "host": "vscode",
				      "kind": "vsix",
				      "id": "example.runtime-test",
				      "policy": "optional",
				      "management": "informational",
				      "accessRequirements": [{ "experience": "", "requires": ["future-access"] }],
				      "futureExtensionMetadata": { "nested": [null, true, 42, { "fileName": "must-not-run.exe" }] }
				    }
				  ]
				}
				""";
		}
	}
}
