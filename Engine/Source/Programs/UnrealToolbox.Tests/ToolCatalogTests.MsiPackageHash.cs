// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Win32.SafeHandles;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		static readonly ToolSourceInfo s_verifiedArchiveSource = new ToolSourceInfo(ToolSourceKind.External, "verified-archive.example");

		static MarketplaceToolDeployment MakeHashedMsiDeployment(string id, Action<DirectoryInfo> writeTool, Action<DirectoryInfo, Dictionary<string, string>>? afterExtract = null)
			=> new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse(id)), "1.0.0")
			{
				ExtractAsync = (_, _) => throw new InvalidOperationException("Toolbox must use the hashed extraction when the source provides it."),
				ExtractWithMsiHashesAsync = (directory, _) =>
				{
					writeTool(directory);
					Dictionary<string, string> hashes = new Dictionary<string, string>();
					foreach (string package in Directory.EnumerateFiles(directory.FullName, "*.msi", SearchOption.AllDirectories))
					{
						hashes.Add(Path.GetRelativePath(directory.FullName, package), Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(package))));
					}
					afterExtract?.Invoke(directory, hashes);
					return Task.FromResult<IReadOnlyDictionary<string, string>>(hashes);
				},
			};

		static void WriteLaunchItPackage(DirectoryInfo directory, bool legacyMsi)
		{
			if (legacyMsi)
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				File.WriteAllBytes(Path.Combine(directory.FullName, "LaunchIt.msi"), Array.Empty<byte>());
			}
			else
			{
				WriteManifestMsi(directory, "Toolbox.json", "nested/LaunchIt.msi", ManifestProductCode);
			}
		}

		static bool IsBlocked(Action change)
		{
			try
			{
				change();
				return false;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				return true;
			}
		}

		// Another user can write to the staging and tool folders, so the package msiexec reads must still be the one in the verified download.
		[Theory]
		[InlineData(false, "matches")]
		[InlineData(false, "changed")]
		[InlineData(false, "unlisted")]
		[InlineData(true, "matches")]
		[InlineData(true, "changed")]
		[InlineData(true, "unlisted")]
		public async Task MsiInstallRunsOnlyThePackageFromTheVerifiedDownload(bool legacyMsi, string package)
		{
			ToolId toolId = new ToolId("launchit-verified-msi");
			string productCode = legacyMsi ? LegacyMsiProductCode : ManifestProductCode;
			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			CapturingTelemetry telemetry = new CapturingTelemetry("verified-msi");
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				(FileReference _, out string code) =>
				{
					code = productCode;
					return true;
				},
				code => code == productCode && Volatile.Read(ref runnerCalls) > 0,
				() => true,
				() => TestSystemMsiExecPath,
				telemetry: telemetry);

			MarketplaceToolDeployment deployment = MakeHashedMsiDeployment("000000000000000000000301", directory => WriteLaunchItPackage(directory, legacyMsi), (directory, hashes) =>
			{
				string packagePath = Path.Combine(directory.FullName, Assert.Single(hashes.Keys));
				if (package == "changed")
				{
					File.WriteAllText(packagePath, "changed");
				}
				else if (package == "unlisted")
				{
					hashes.Clear();
				}
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: deployment, source: s_verifiedArchiveSource, msiProductId: legacyMsi ? LegacyMsiProductCode : null));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			if (package == "matches")
			{
				Assert.Equal(1, Volatile.Read(ref runnerCalls));
				Assert.NotNull(item.Current);
			}
			else
			{
				Assert.Equal(0, Volatile.Read(ref runnerCalls));
				Assert.Null(item.Current);
				Assert.True(item.Pending?.Failed);
			}

			// Refused packages are counted apart from malformed manifests.
			ToolboxTelemetryEvent completed = Assert.Single(GetCompletionEvents(telemetry));
			Assert.Equal(ToolboxTelemetryEventNames.ToolInstallCompleted, completed.EventName);
			Assert.Equal(package == "matches" ? "none" : "msiHashMismatch", completed.Properties["errorKind"]);
		}

		// The hash check only holds if nobody can change the package between the check and msiexec reading it.
		[Fact]
		public async Task MsiPackageStaysReadOnlyWhileMsiexecRuns()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows file sharing modes.");

			ToolId toolId = new ToolId("launchit-leased-msi");
			bool readAllowed = false;
			bool writeBlocked = false;
			bool renameBlocked = false;
			bool folderRenameBlocked = false;
			MsiCommandRunner runner = (_, start, _) =>
			{
				string packagePath = start.ArgumentList[1];
				string packageFolder = Path.GetDirectoryName(packagePath)!;
				readAllowed = !IsBlocked(() => new FileStream(packagePath, FileMode.Open, FileAccess.Read, FileShare.Read).Dispose());
				writeBlocked = IsBlocked(() => new FileStream(packagePath, FileMode.Open, FileAccess.Write, FileShare.ReadWrite | FileShare.Delete).Dispose());
				renameBlocked = IsBlocked(() => File.Move(packagePath, packagePath + ".moved"));
				folderRenameBlocked = IsBlocked(() => Directory.Move(packageFolder, packageFolder + "-moved"));
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				(FileReference _, out string code) =>
				{
					code = ManifestProductCode;
					return true;
				},
				code => code == ManifestProductCode && Volatile.Read(ref readAllowed),
				() => true,
				() => TestSystemMsiExecPath);
			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: MakeHashedMsiDeployment("000000000000000000000302", directory => WriteLaunchItPackage(directory, legacyMsi: false)), source: s_verifiedArchiveSource));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.True(readAllowed);
			Assert.True(writeBlocked);
			Assert.True(renameBlocked);
			Assert.True(folderRenameBlocked);
			Assert.NotNull(item.Current);
		}

		// A handoff retry reuses the retained package without a new download, so only the hash saved with the retry record can prove it is unchanged.
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task InstallHandoffRetryRefusesRetainedPackageChangedSinceDownload(bool restart)
		{
			ToolId id = new ToolId("launchit-handoff-retry");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000304"));
			int calls = 0;
			int extractions = 0;
			bool installed = false;
			string? packagePath = null;
			MsiCommandRunner runner = (_, start, _) =>
			{
				packagePath = start.ArgumentList[1];
				calls++;
				installed = true;
				return Task.FromResult(new MsiProcessResult(true, true, false, calls == 1 ? 1603 : 0, null));
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, null, "1.0.0");
				return true;
			};
			MsiProductResolver resolver = (_, _, _, _) => installed
				? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null))
				: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			MarketplaceTool tool = MakeTool(id, "LaunchIt", latest: MakeHashedMsiDeployment(deploymentId.ToString(), directory =>
			{
				extractions++;
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true);
				string manifest = Path.Combine(directory.FullName, "Toolbox.json");
				System.Text.Json.Nodes.JsonObject config = JsonNode.Parse(File.ReadAllText(manifest))!.AsObject();
				config["installer"]!["installHandoff"] = "coordinator.exe";
				File.WriteAllText(manifest, config.ToJsonString());
				File.WriteAllBytes(Path.Combine(directory.FullName, "coordinator.exe"), Array.Empty<byte>());
			}), source: s_verifiedArchiveSource);
			CapturingTelemetry telemetry = new CapturingTelemetry("handoff-retry");
			ToolCatalog Create() => CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException(),
				_ => false, () => true, () => TestSystemMsiExecPath,
				msiPackageIdentityReader: identityReader, msiProductResolver: resolver, telemetry: telemetry);
			async Task<IToolCatalogItem> RetryAsync(ToolCatalog catalog)
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, tool);
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				catalog.UpdateMainThread();
				return item;
			}
			async Task TamperThenRetryAsync(ToolCatalog catalog)
			{
				int completionsBefore = GetCompletionEvents(telemetry).Count;
				File.WriteAllText(packagePath!, "changed");
				IToolCatalogItem item = await RetryAsync(catalog);
				Assert.Equal(1, calls);
				Assert.Null(item.Current);
				Assert.True(item.Pending?.Failed);
				// Toolbox never substitutes another package for this installation, so the user may discard it instead.
				Assert.True(item.CanDiscardInterruptedInstallation);
				IReadOnlyList<ToolboxTelemetryEvent> completions = GetCompletionEvents(telemetry);
				Assert.Equal(completionsBefore + 1, completions.Count);
				Assert.Equal("msiHashMismatch", completions[^1].Properties["errorKind"]);

				File.WriteAllBytes(packagePath!, Array.Empty<byte>());
				item = await RetryAsync(catalog);
				Assert.Equal(2, calls);
				Assert.Equal(1, extractions);
				Assert.Equal(deploymentId, item.Current?.Id);
			}
			await using (ToolCatalog catalog = Create())
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, tool);
				Assert.Single(((IToolCatalog)catalog).Items).Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				Assert.Equal(1, calls);
				using (JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
				{
					JsonElement intent = saved.RootElement.GetProperty("items")[0].GetProperty("msiLifecycleIntent");
					Assert.Equal(Convert.ToHexString(SHA256.HashData(Array.Empty<byte>())), intent.GetProperty("expectedPackageSha256").GetString());
				}
				if (!restart)
				{
					await TamperThenRetryAsync(catalog);
				}
			}
			if (restart)
			{
				await using ToolCatalog catalog = Create();
				await TamperThenRetryAsync(catalog);
			}
		}

		[Fact]
		public void ExpectedMsiHashComesOnlyFromAVerifiedDownload()
		{
			Dictionary<string, string> extracted = new Dictionary<string, string> { [Path.Combine("nested", "LaunchIt.msi")] = "AA" };

			Assert.Equal("AA", ToolCatalog.GetExpectedMsiSha256(extracted, Path.Combine("nested", "LaunchIt.msi"), retainedSha256: "BB"));
			Assert.Equal("BB", ToolCatalog.GetExpectedMsiSha256(null, "LaunchIt.msi", retainedSha256: "BB"));
			Exception unlisted = Assert.ThrowsAny<Exception>(() => ToolCatalog.GetExpectedMsiSha256(extracted, "Other.msi", retainedSha256: "BB"));
			Assert.Equal(ToolboxTelemetryErrorKind.MsiHashMismatch, ToolCatalog.ClassifyErrorKind(unlisted));
			Exception unavailable = Assert.ThrowsAny<Exception>(() => ToolCatalog.GetExpectedMsiSha256(null, "LaunchIt.msi", retainedSha256: null));
			Assert.Equal(ToolboxTelemetryErrorKind.MsiHashUnavailable, ToolCatalog.ClassifyErrorKind(unavailable));
			Assert.Equal(unavailable.Message, ToolCatalog.GetDeploymentFailureMessage("LaunchIt", unavailable));
		}

		// Every source now reports MSI hashes. One that does not must not get an unchecked msiexec run.
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task MsiFromADeploymentWithoutHashesIsRefusedWithGuidance(bool legacyMsi)
		{
			ToolId toolId = new ToolId("launchit-unhashed-msi");
			string productCode = legacyMsi ? LegacyMsiProductCode : ManifestProductCode;
			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			CapturingTelemetry telemetry = new CapturingTelemetry("unhashed-msi");
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				(FileReference _, out string code) =>
				{
					code = productCode;
					return true;
				},
				code => code == productCode && Volatile.Read(ref runnerCalls) > 0,
				() => true,
				() => TestSystemMsiExecPath,
				telemetry: telemetry);
			MarketplaceToolDeployment deployment = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000305")), "1.0.0")
			{
				ExtractAsync = (directory, _) =>
				{
					WriteLaunchItPackage(directory, legacyMsi);
					return Task.CompletedTask;
				},
			};
			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: deployment, source: s_verifiedArchiveSource, msiProductId: legacyMsi ? LegacyMsiProductCode : null));

			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Null(item.Current);
			Assert.True(item.Pending?.Failed);
			Assert.StartsWith("Toolbox could not verify this MSI package against its download", item.Pending?.Message, StringComparison.Ordinal);
			Assert.Equal("msiHashUnavailable", Assert.Single(GetCompletionEvents(telemetry)).Properties["errorKind"]);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.False(saved.RootElement.GetProperty("items")[0].TryGetProperty("msiLifecycleIntent", out _));
		}

		// An installation recorded before Toolbox saved package hashes cannot prove its retained package is unchanged, so Repair is not offered.
		[Fact]
		public async Task MsiRepairIsNotOfferedForARetainedPackageWithoutASavedHash()
		{
			int repairs = 0;
			MsiCommandRunner runner = (_, start, _) =>
			{
				if (start.ArgumentList[0] == "/favums")
				{
					Interlocked.Increment(ref repairs);
				}
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			await using (ToolCatalog catalog = CreateRepairCatalog(runner))
			{
				await InstallRepairFixtureAsync(catalog);
			}
			System.Text.Json.Nodes.JsonObject state = JsonNode.Parse(FileReference.ReadAllText(_configFile))!.AsObject();
			Assert.True(state["items"]![0]!.AsObject().Remove("currentMsiPackageSha256"));
			FileReference.WriteAllText(_configFile, state.ToJsonString());

			await using ToolCatalog restarted = CreateRepairCatalog(runner);
			restarted.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.False(item.CanRepair);
			CurrentToolDeploymentInfo? before = item.Current;
			item.Repair();
			restarted.UpdateMainThread();

			Assert.Null(GetDeploymentTaskOrNull(restarted, item.Id));
			Assert.Equal(0, Volatile.Read(ref repairs));
			Assert.Equal(before?.Id, item.Current?.Id);
			Assert.Null(item.Pending);
		}

		[Fact]
		public void RetainedMsiPackageIsReusedOnlyWithItsSavedHash()
		{
			ToolDeploymentId retained = new ToolDeploymentId(BinaryId.Parse("000000000000000000000306"));
			MarketplaceToolDeployment live = MakeMarketplaceDeployment(retained.ToString());

			Assert.Equal(ToolCatalog.RetainedMsiPackageSource.Retained, ToolCatalog.GetRetainedMsiPackageSource("AA", retained, null));
			Assert.Equal(ToolCatalog.RetainedMsiPackageSource.Download, ToolCatalog.GetRetainedMsiPackageSource(null, retained, live));
			Assert.Equal(ToolCatalog.RetainedMsiPackageSource.Unavailable, ToolCatalog.GetRetainedMsiPackageSource(null, retained, live with { IsCached = true }));
			Assert.Equal(ToolCatalog.RetainedMsiPackageSource.Unavailable, ToolCatalog.GetRetainedMsiPackageSource(null, retained, MakeMarketplaceDeployment("000000000000000000000307")));
			Assert.Equal(ToolCatalog.RetainedMsiPackageSource.Unavailable, ToolCatalog.GetRetainedMsiPackageSource(null, retained, null));
		}

		// An interrupted handoff recorded before Toolbox saved package hashes cannot trust its retained package.
		// Toolbox downloads the same deployment again, verifies it, and saves its hash before the installer resumes.
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task InstallHandoffWithoutASavedHashResumesFromAVerifiedDownloadOfTheSameDeployment(bool offeredAgain)
		{
			ToolId id = new ToolId("launchit-unhashed-handoff");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000308"));
			int calls = 0;
			int extractions = 0;
			bool installed = false;
			string? packagePath = null;
			string? hashSavedBeforeResume = null;
			MsiCommandRunner runner = (_, start, _) =>
			{
				packagePath = start.ArgumentList[1];
				if (++calls == 2)
				{
					using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
					hashSavedBeforeResume = saved.RootElement.GetProperty("items")[0].GetProperty("msiLifecycleIntent").GetProperty("expectedPackageSha256").GetString();
				}
				installed = true;
				return Task.FromResult(new MsiProcessResult(true, true, false, calls == 1 ? 1603 : 0, null));
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, null, "1.0.0");
				return true;
			};
			MsiProductResolver resolver = (_, _, _, _) => installed
				? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null))
				: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			MarketplaceToolDeployment deployment = MakeHashedMsiDeployment(deploymentId.ToString(), directory =>
			{
				extractions++;
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true);
				string manifest = Path.Combine(directory.FullName, "Toolbox.json");
				System.Text.Json.Nodes.JsonObject config = JsonNode.Parse(File.ReadAllText(manifest))!.AsObject();
				config["installer"]!["installHandoff"] = "coordinator.exe";
				File.WriteAllText(manifest, config.ToJsonString());
				File.WriteAllBytes(Path.Combine(directory.FullName, "coordinator.exe"), Array.Empty<byte>());
			});
			ToolCatalog Create() => CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException(),
				_ => false, () => true, () => TestSystemMsiExecPath,
				msiPackageIdentityReader: identityReader, msiProductResolver: resolver);
			await using (ToolCatalog catalog = Create())
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, MakeTool(id, "LaunchIt", latest: deployment, source: s_verifiedArchiveSource));
				Assert.Single(((IToolCatalog)catalog).Items).Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				Assert.Equal(1, calls);
			}
			// Model an intent saved by an earlier Toolbox, and a retained package changed since its download.
			System.Text.Json.Nodes.JsonObject state = JsonNode.Parse(FileReference.ReadAllText(_configFile))!.AsObject();
			Assert.True(state["items"]![0]!["msiLifecycleIntent"]!.AsObject().Remove("expectedPackageSha256"));
			FileReference.WriteAllText(_configFile, state.ToJsonString());
			File.WriteAllText(packagePath!, "changed");

			await using ToolCatalog restarted = Create();
			restarted.AutoUpdate = false;
			MarketplaceToolDeployment newer = MakeHashedMsiDeployment("000000000000000000000309", _ => throw new InvalidOperationException("Never replace an interrupted installation with another release."));
			ApplyAndFlush(restarted, MakeTool(id, "LaunchIt", latest: offeredAgain ? deployment : newer, source: s_verifiedArchiveSource));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.True(item.IsInstallHandoffPending);
			item.Install();
			if (offeredAgain)
			{
				await WaitForDeploymentTaskAsync(GetDeploymentTask(restarted, id));
			}
			restarted.UpdateMainThread();

			if (offeredAgain)
			{
				Assert.Equal(2, calls);
				Assert.Equal(2, extractions);
				Assert.Equal(Convert.ToHexString(SHA256.HashData(Array.Empty<byte>())), hashSavedBeforeResume);
				Assert.Empty(File.ReadAllBytes(packagePath!));
				Assert.Equal(deploymentId, item.Current?.Id);
				Assert.Null(item.Pending);
			}
			else
			{
				Assert.Equal(1, calls);
				Assert.Equal(1, extractions);
				Assert.Null(item.Current);
				Assert.True(item.IsInstallHandoffPending);
				Assert.StartsWith("Toolbox could not verify the package kept from the interrupted installation", item.LifecycleError, StringComparison.Ordinal);
			}
		}

		// When an interrupted installation's package can be neither verified nor downloaded again, the user can discard it in Toolbox
		// without running its installer, then install the current release.
		[Fact]
		public async Task DiscardingAnUnverifiableInterruptedInstallationLetsTheCurrentReleaseInstall()
		{
			ToolId id = new ToolId("launchit-discard-handoff");
			ToolDeploymentId currentReleaseId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000341"));
			List<string> packages = new List<string>();
			bool installed = false;
			MsiCommandRunner runner = (_, start, _) =>
			{
				int calls;
				lock (packages)
				{
					packages.Add(start.ArgumentList[1]);
					calls = packages.Count;
				}
				Volatile.Write(ref installed, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, calls == 1 ? 1603 : 0, null));
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, null, "1.0.0");
				return true;
			};
			MsiProductResolver resolver = (_, _, _, _) => Volatile.Read(ref installed)
				? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null))
				: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			MarketplaceToolDeployment interrupted = MakeHashedMsiDeployment("000000000000000000000340", directory =>
			{
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true);
				string manifest = Path.Combine(directory.FullName, "Toolbox.json");
				System.Text.Json.Nodes.JsonObject config = JsonNode.Parse(File.ReadAllText(manifest))!.AsObject();
				config["installer"]!["installHandoff"] = "coordinator.exe";
				File.WriteAllText(manifest, config.ToJsonString());
				File.WriteAllBytes(Path.Combine(directory.FullName, "coordinator.exe"), Array.Empty<byte>());
			});
			MarketplaceToolDeployment currentRelease = MakeHashedMsiDeployment(currentReleaseId.ToString(), directory =>
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true));
			ToolCatalog Create() => CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException(),
				_ => false, () => true, () => TestSystemMsiExecPath,
				msiPackageIdentityReader: identityReader, msiProductResolver: resolver);
			await using (ToolCatalog catalog = Create())
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, MakeTool(id, "LaunchIt", latest: interrupted, source: s_verifiedArchiveSource));
				Assert.Single(((IToolCatalog)catalog).Items).Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			}
			// Model an intent saved by an earlier Toolbox, which recorded no package hash.
			System.Text.Json.Nodes.JsonObject state = JsonNode.Parse(FileReference.ReadAllText(_configFile))!.AsObject();
			Assert.True(state["items"]![0]!["msiLifecycleIntent"]!.AsObject().Remove("expectedPackageSha256"));
			FileReference.WriteAllText(_configFile, state.ToJsonString());

			await using ToolCatalog restarted = Create();
			restarted.AutoUpdate = false;
			ApplyAndFlush(restarted, MakeTool(id, "LaunchIt", latest: interrupted, source: s_verifiedArchiveSource));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.True(item.IsInstallHandoffPending);
			// The same release can be downloaded and verified again, so there is nothing to discard.
			Assert.False(item.CanDiscardInterruptedInstallation);
			// A cached release may still be the same deployment, so the catalog must be refreshed first.
			ApplyAndFlush(restarted, MakeTool(id, "LaunchIt", latest: currentRelease with { IsCached = true }, source: s_verifiedArchiveSource));
			Assert.False(item.CanDiscardInterruptedInstallation);
			await Assert.ThrowsAsync<InvalidOperationException>(() => item.DiscardInterruptedInstallationAsync());
			Assert.True(item.IsInstallHandoffPending);

			ApplyAndFlush(restarted, MakeTool(id, "LaunchIt", latest: currentRelease, source: s_verifiedArchiveSource));
			Assert.True(item.CanDiscardInterruptedInstallation);
			// A retry leaves guidance that only this interrupted installation set, so discarding it clears that guidance too.
			item.Install();
			restarted.UpdateMainThread();
			Assert.StartsWith("Toolbox could not verify the package kept from the interrupted installation", item.LifecycleError, StringComparison.Ordinal);
			Assert.True(item.CanDiscardInterruptedInstallation);
			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(item, restarted);
			Assert.True(card.ShowDiscardInterruptedInstallation);
			Assert.Contains("without running its installer", card.DiscardInterruptedInstallationPrompt, StringComparison.Ordinal);
			Assert.Contains("not available to download again", card.DiscardInterruptedInstallationPrompt, StringComparison.Ordinal);

			await card.DiscardInterruptedInstallationAsync();
			restarted.UpdateMainThread();

			Assert.Single(packages);
			Assert.False(item.IsInstallHandoffPending);
			Assert.False(item.CanDiscardInterruptedInstallation);
			Assert.False(card.ShowDiscardInterruptedInstallation);
			Assert.Null(item.LifecycleError);
			Assert.Null(item.Pending);
			using (JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
			{
				Assert.False(saved.RootElement.GetProperty("items")[0].TryGetProperty("msiLifecycleIntent", out _));
			}

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(restarted, id));
			restarted.UpdateMainThread();

			Assert.Equal(2, packages.Count);
			Assert.Contains(currentReleaseId.ToString(), packages[1], StringComparison.OrdinalIgnoreCase);
			Assert.Equal(currentReleaseId, item.Current?.Id);
		}

		// A package kept with a saved hash is the only one Toolbox runs for that installation, so when it changed or went missing the user can discard
		// the installation. Discarding is refused for an MCP origin and while a process runs from the kept folder. It keeps lifecycle guidance and
		// blocks it did not set, clears the failure of the discarded attempt, and lets cleanup retire the kept folder.
		[Theory]
		[InlineData(false, false)]
		[InlineData(true, true)]
		public async Task DiscardIsOfferedWhenTheKeptPackageFailsItsCheck(bool deletePackage, bool unrelatedBlock)
		{
			ToolId id = new ToolId("launchit-discard-kept");
			string deploymentId = "000000000000000000000343";
			int calls = 0;
			int cleanups = 0;
			bool installed = false;
			int? runningProcess = null;
			string? probedDirectory = null;
			string? packagePath = null;
			MsiCommandRunner runner = (_, start, _) =>
			{
				packagePath = start.ArgumentList[1];
				Interlocked.Increment(ref calls);
				Volatile.Write(ref installed, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 1603, null));
			};
			// Like msi.dll, the identity reader cannot read a package whose bytes changed. Each read is counted, so a refusal can show it read nothing.
			int identityReads = 0;
			MsiPackageIdentityReader identityReader = (FileReference package, out MsiPackageIdentityInfo? identity) =>
			{
				Interlocked.Increment(ref identityReads);
				bool readable = File.Exists(package.FullName) && File.ReadAllBytes(package.FullName).Length == 0;
				identity = readable ? new MsiPackageIdentityInfo(ManifestProductCode, null, "1.0.0") : null;
				return readable;
			};
			MsiProductResolver resolver = (_, _, _, _) => Volatile.Read(ref installed)
				? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null))
				: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			MarketplaceTool tool = MakeTool(id, "LaunchIt", latest: MakeHashedMsiDeployment(deploymentId, directory =>
			{
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true);
				string manifest = Path.Combine(directory.FullName, "Toolbox.json");
				System.Text.Json.Nodes.JsonObject config = JsonNode.Parse(File.ReadAllText(manifest))!.AsObject();
				config["installer"]!["installHandoff"] = "coordinator.exe";
				File.WriteAllText(manifest, config.ToJsonString());
				File.WriteAllBytes(Path.Combine(directory.FullName, "coordinator.exe"), Array.Empty<byte>());
			}), source: s_verifiedArchiveSource);
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException(),
				_ => false, () => true, () => TestSystemMsiExecPath,
				requestCleanup: () => Interlocked.Increment(ref cleanups),
				msiPackageIdentityReader: identityReader, msiProductResolver: resolver,
				toolProcessIdProbe: directory =>
				{
					probedDirectory = directory;
					return runningProcess;
				});
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, tool);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.True(item.IsInstallHandoffPending);
			// The kept package still matches its saved hash, so it can be retried and there is nothing to discard.
			Assert.False(item.CanDiscardInterruptedInstallation);
			int identityReadsBeforeChange = Volatile.Read(ref identityReads);
			Assert.True(identityReadsBeforeChange > 0);

			if (deletePackage)
			{
				File.Delete(packagePath!);
			}
			else
			{
				File.WriteAllText(packagePath!, "changed");
			}
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(1, calls);
			Assert.True(item.Pending?.Failed);
			// The kept package is checked before Windows Installer reads it, so its identity is never read and the failure offers Discard.
			Assert.Equal(identityReadsBeforeChange, Volatile.Read(ref identityReads));
			Assert.StartsWith(deletePackage ? "The kept installation files are missing, changed, or no longer valid" : "The MSI package changed after Toolbox downloaded it.", item.Pending?.Message, StringComparison.Ordinal);
			Assert.True(item.CanDiscardInterruptedInstallation);
			// The prompt says the kept package changed or went missing, rather than that the release cannot be downloaded again.
			using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(item, catalog);
			Assert.Contains("changed or is missing", card.DiscardInterruptedInstallationPrompt, StringComparison.Ordinal);
			Assert.DoesNotContain("not available to download again", card.DiscardInterruptedInstallationPrompt, StringComparison.Ordinal);

			await Assert.ThrowsAsync<InvalidOperationException>(() => InvokeCatalogAsync(catalog, "DiscardInterruptedInstallationAsync", GetCatalogItemObject(catalog, id), true));
			catalog.UpdateMainThread();
			Assert.True(item.IsInstallHandoffPending);

			runningProcess = 4321;
			Exception running = await Assert.ThrowsAnyAsync<Exception>(() => item.DiscardInterruptedInstallationAsync());
			catalog.UpdateMainThread();
			Assert.Equal("ToolProcessRunningException", running.GetType().Name);
			Assert.Contains("Close it, then try again", card.GetRecoveryFailureMessage(running), StringComparison.Ordinal);
			Assert.EndsWith(Path.Combine(id.ToString(), deploymentId), probedDirectory, StringComparison.Ordinal);
			Assert.True(item.IsInstallHandoffPending);

			runningProcess = null;
			string unrelated = unrelatedBlock ? "The MSI registration could not be confirmed." : "Unrelated recovery guidance.";
			MethodInfo setLifecycleState = typeof(ToolCatalog).GetMethod(unrelatedBlock ? "SetMsiLifecycleBlocked" : "SetLifecycleError", BindingFlags.Instance | BindingFlags.NonPublic)!;
			setLifecycleState.Invoke(catalog, new[] { GetCatalogItemObject(catalog, id), unrelated });
			int cleanupsBefore = Volatile.Read(ref cleanups);
			await item.DiscardInterruptedInstallationAsync();
			catalog.UpdateMainThread();

			Assert.False(item.IsInstallHandoffPending);
			Assert.False(item.CanDiscardInterruptedInstallation);
			Assert.Equal(unrelated, item.LifecycleError);
			Assert.Null(item.Pending);
			Assert.Equal(cleanupsBefore + 1, Volatile.Read(ref cleanups));
			Assert.Equal(1, calls);

			// Only a block set for something else still stops the next installation.
			item.Install();
			if (!unrelatedBlock)
			{
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			}
			catalog.UpdateMainThread();
			Assert.Equal(unrelatedBlock ? 1 : 2, calls);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task DiscardReservesTheToolUntilItsStateWriteCompletes(bool failWrite)
		{
			ToolId id = new ToolId("discard-state-write");
			ToolDeploymentId retainedId = ToolDeploymentId.Parse("000000000000000000000345");
			DirectoryReference retained = CreateManagedStagingDirectory(id, retainedId);
			MsiLifecycleIntent intent = new MsiLifecycleIntent(MsiLifecycleOperation.Install, _toolsDir.FullName, retainedId,
				"1.0.0", ManifestProductCode, null, null, null, null, InstallHandoff: "coordinator.exe");
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[] { new { id = id.ToString(), name = "Discard state write", description = "Test tool",
					sourceKind = s_verifiedArchiveSource.Kind, sourceDetail = s_verifiedArchiveSource.Detail, msiLifecycleIntent = intent } },
			}));
			byte[] savedBefore = FileReference.ReadAllBytes(_configFile);
			TaskCompletionSource writeEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseWrite = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int writes = 0;
			int cleanups = 0;
			int extracts = 0;
			int installerCalls = 0;
			CatalogStateWriter writer = async (file, data, cancellationToken) =>
			{
				if (Interlocked.Increment(ref writes) == 1)
				{
					writeEntered.TrySetResult();
					await releaseWrite.Task.WaitAsync(cancellationToken);
					if (failWrite)
					{
						throw new IOException("Discard state write failed.");
					}
				}
				FileReference.WriteAllBytes(file, data);
			};
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams((_, _, _) =>
			{
				Interlocked.Increment(ref installerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			}, (FileReference _, out string code) => throw new InvalidOperationException(),
				_ => false, () => true, () => TestSystemMsiExecPath,
				requestCleanup: () => Interlocked.Increment(ref cleanups), stateWriter: writer,
				msiPackageIdentityReader: (FileReference _, out MsiPackageIdentityInfo? identity) =>
				{
					identity = new MsiPackageIdentityInfo(ManifestProductCode, null, "1.0.0");
					return true;
				},
				msiProductResolver: (_, _, _, _) => Volatile.Read(ref installerCalls) > 0
					? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null))
					: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null));
			MarketplaceToolDeployment latest = MakeHashedMsiDeployment("000000000000000000000346", directory =>
			{
				Interlocked.Increment(ref extracts);
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode);
			});
			ApplyAndFlush(catalog, MakeTool(id, "Discard state write", latest: latest, source: s_verifiedArchiveSource));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(item.CanDiscardInterruptedInstallation);
			PendingToolDeploymentInfo? previousPending = item.Pending;
			string? previousError = item.LifecycleError;
			Task discard = item.DiscardInterruptedInstallationAsync();
			try
			{
				await writeEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));
				catalog.UpdateMainThread();
				Assert.True(item.IsInstallHandoffPending);
				Assert.False(item.CanDiscardInterruptedInstallation);
				Assert.False(item.Pending?.Failed);
				object reserved = GetDeploymentTask(catalog, id);
				item.Install();
				Assert.Same(reserved, GetDeploymentTask(catalog, id));
				Assert.Equal(0, Volatile.Read(ref extracts));
				Assert.Equal(0, Volatile.Read(ref installerCalls));
				Assert.Equal(0, Volatile.Read(ref cleanups));
				Assert.False(catalog.CleanupOnce());
				Assert.True(DirectoryReference.Exists(retained));
			}
			finally
			{
				releaseWrite.TrySetResult();
			}
			if (failWrite)
			{
				await Assert.ThrowsAsync<IOException>(() => discard);
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				catalog.UpdateMainThread();
				Assert.True(item.IsInstallHandoffPending);
				Assert.True(item.CanDiscardInterruptedInstallation);
				Assert.Same(previousPending, item.Pending);
				Assert.Equal(previousError, item.LifecycleError);
				Assert.Equal(savedBefore, FileReference.ReadAllBytes(_configFile));
				Assert.Equal(0, Volatile.Read(ref cleanups));
				await item.DiscardInterruptedInstallationAsync();
			}
			else
			{
				await discard;
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.False(item.IsInstallHandoffPending);
			Assert.Null(item.Pending);
			Assert.Equal(1, Volatile.Read(ref cleanups));
			using (JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
			{
				Assert.False(saved.RootElement.GetProperty("items")[0].TryGetProperty("msiLifecycleIntent", out _));
			}
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(1, Volatile.Read(ref extracts));
			Assert.Equal(1, Volatile.Read(ref installerCalls));
			Assert.Equal(latest.Id, item.Current?.Id);
		}

		// Only a failure of the kept package itself offers Discard: its hash, or its file missing, linked or swapped. Other refusals do not.
		[Fact]
		public void OnlyFailuresOfTheKeptPackageOfferDiscard()
		{
			MethodInfo isRejection = typeof(ToolCatalog).GetMethod("IsRetainedMsiPackageRejection", BindingFlags.Static | BindingFlags.NonPublic)!;
			Exception Create(string name) => (Exception)Activator.CreateInstance(typeof(ToolCatalog).GetNestedType(name, BindingFlags.NonPublic)!, "Refused.")!;
			bool Rejects(Exception exception) => (bool)isRejection.Invoke(null, new object[] { exception })!;

			Assert.True(Rejects(Create("MsiPackageHashMismatchException")));
			Assert.True(Rejects(Create("MsiPackageHashUnavailableException")));
			Assert.True(Rejects(new ToolCatalog.MsiPackageLeaseException("The MSI package path contains a link.")));
			// Discard is offered for these, so their message reaches the user instead of a generic failure.
			Assert.Equal("The MSI package path contains a link.", ToolCatalog.GetDeploymentFailureMessage("LaunchIt", new ToolCatalog.MsiPackageLeaseException("The MSI package path contains a link.")));
			Assert.StartsWith("The kept installation files are missing, changed, or no longer valid", ToolCatalog.GetDeploymentFailureMessage("LaunchIt",
				new ToolCatalog.RetainedMsiPackageChangedException(new InvalidDataException("Stricter validation."))), StringComparison.Ordinal);
			Assert.True(Rejects(new ToolCatalog.RetainedMsiPackageChangedException(new InvalidDataException("MSI installer manifest has invalid field 'installer.path'."))));
			Assert.True(Rejects(new FileNotFoundException("Missing.")));
			Assert.True(Rejects(new DirectoryNotFoundException("Missing.")));
			Assert.False(Rejects(new InvalidDataException("MSI package 'package.msi' ProductVersion does not match marketplace version '1.0.0'.")));
			Assert.False(Rejects(new InvalidOperationException("Changed.")));
		}

		// Windows Installer reads a package only after its hash is verified, for a fresh download as well as a kept package. The seams record the
		// order of identity reads and msiexec runs: a verified package is read, then installed, and a package that fails its hash is never read at all.
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task MsiPackageIsVerifiedBeforeItsIdentityIsRead(bool verified)
		{
			ToolId toolId = new ToolId("launchit-verify-first");
			List<string> calls = new List<string>();
			MsiCommandRunner runner = (_, _, _) =>
			{
				lock (calls)
				{
					calls.Add("msiexec");
				}
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				lock (calls)
				{
					calls.Add("identity");
				}
				identity = new MsiPackageIdentityInfo(ManifestProductCode, null, "1.0.0");
				return true;
			};
			LevelCapturingLogger logger = new LevelCapturingLogger();
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) =>
				{
					code = ManifestProductCode;
					return true;
				},
				code => code == ManifestProductCode && calls.Contains("msiexec"), () => true, () => TestSystemMsiExecPath,
				msiPackageIdentityReader: identityReader, logger: logger);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", source: s_verifiedArchiveSource, latest: MakeHashedMsiDeployment("000000000000000000000345",
				directory => WriteLaunchItPackage(directory, legacyMsi: false),
				(_, hashes) =>
				{
					if (!verified)
					{
						foreach (string key in hashes.Keys.ToList())
						{
							hashes[key] = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes("published package")));
						}
					}
				})));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			if (verified)
			{
				Assert.Equal(new[] { "identity", "msiexec" }, calls);
				Assert.Null(item.Pending);
			}
			else
			{
				Assert.Empty(calls);
				Assert.Equal("The MSI package changed after Toolbox downloaded it. Toolbox did not run it.", item.Pending?.Message);
			}
			// A package that fails verification is logged with both hashes, and nothing reads it afterward.
			Assert.Equal(!verified, logger.Entries.Any(entry => entry.Level == Microsoft.Extensions.Logging.LogLevel.Warning && entry.Message.Contains("SHA-256", StringComparison.Ordinal)));
		}

		// A kept package whose hash still matches but whose ProductVersion no longer matches the release is refused, without offering Discard.
		[Fact]
		public async Task AProductVersionMismatchDoesNotOfferDiscard()
		{
			ToolId id = new ToolId("launchit-discard-version");
			int calls = 0;
			string productVersion = "1.0.0";
			bool installed = false;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref calls);
				Volatile.Write(ref installed, true);
				return Task.FromResult(new MsiProcessResult(true, true, false, 1603, null));
			};
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ManifestProductCode, null, Volatile.Read(ref productVersion));
				return true;
			};
			MsiProductResolver resolver = (_, _, _, _) => Volatile.Read(ref installed)
				? new MsiProductResolution(MsiProductResolutionStatus.Installed, new MsiProductInstance(ManifestProductCode, MsiInstallContext.Machine, null))
				: new MsiProductResolution(MsiProductResolutionStatus.NotInstalled, null);
			MarketplaceTool tool = MakeTool(id, "LaunchIt", latest: MakeHashedMsiDeployment("000000000000000000000344", directory =>
			{
				WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true, windowsMsiProductVersion: true);
				string manifest = Path.Combine(directory.FullName, "Toolbox.json");
				System.Text.Json.Nodes.JsonObject config = JsonNode.Parse(File.ReadAllText(manifest))!.AsObject();
				config["installer"]!["installHandoff"] = "coordinator.exe";
				File.WriteAllText(manifest, config.ToJsonString());
				File.WriteAllBytes(Path.Combine(directory.FullName, "coordinator.exe"), Array.Empty<byte>());
			}), source: s_verifiedArchiveSource);
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(runner,
				(FileReference _, out string code) => throw new InvalidOperationException(),
				_ => false, () => true, () => TestSystemMsiExecPath,
				msiPackageIdentityReader: identityReader, msiProductResolver: resolver);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, tool);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(1, calls);
			Assert.True(item.IsInstallHandoffPending);

			Volatile.Write(ref productVersion, "2.0.0");
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();

			Assert.Equal(1, calls);
			Assert.True(item.Pending?.Failed);
			Assert.True(item.IsInstallHandoffPending);
			Assert.False(item.CanDiscardInterruptedInstallation);
		}

		// The file ID check catches a link swapped in and back while the lease opened, so a leased file whose identity differs from the file now at
		// the path is refused. The identity reader is replaced here so the branch runs on every platform.
		[Fact]
		public void MsiPackageLeaseIsRefusedWhenThePathNowNamesAnotherFile()
		{
			FileReference package = FileReference.Combine(_tempRoot, "Lease", "package.msi");
			DirectoryReference.CreateDirectory(package.Directory);
			FileReference.WriteAllText(package, "package");
			using FileStream lease = new FileStream(package.FullName, FileMode.Open, FileAccess.Read, FileShare.Read);
			int reads = 0;

			// The first read identifies the lease, the second the file now at the path.
			ToolCatalog.MsiPackageLeaseException exception = Assert.Throws<ToolCatalog.MsiPackageLeaseException>(() => ToolCatalog.ThrowIfLeaseIsNotPackage(lease, package, _ => (1u, (ulong)Interlocked.Increment(ref reads))));
			Assert.Equal("The MSI package at its path is not the file Toolbox opened.", exception.Message);
			Assert.Equal(2, reads);
			ToolCatalog.ThrowIfLeaseIsNotPackage(lease, package, _ => (1u, 7ul));
			reads = 0;
			Assert.Throws<ToolCatalog.MsiPackageLeaseException>(() => ToolCatalog.ThrowIfLeaseIsNotPackage(lease, package,
				_ => (1ul, ((UInt128)(ulong)Interlocked.Increment(ref reads) << 64) | 7ul)));
		}

		[DllImport("kernel32.dll", EntryPoint = "CreateFileW", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)]
		static extern SafeFileHandle OpenMsiTestDirectory(string path, uint access, FileShare share, IntPtr security, uint creation, uint flags, IntPtr template);

		[Fact]
		public void MsiPackageLeasePinsEachDirectoryUntilDisposed()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows directory sharing modes.");
			FileReference package = FileReference.Combine(_tempRoot, "Pinned", "nested", "package.msi");
			DirectoryReference.CreateDirectory(package.Directory);
			FileReference.WriteAllText(package, "package");
			string[] directories = { package.Directory.FullName, Path.GetDirectoryName(package.Directory.FullName)!, _tempRoot.FullName };

			using (FileStream fileOnly = new FileStream(package.FullName, FileMode.Open, FileAccess.Read, FileShare.Read))
			{
				// A file lease alone permits delete access to its directories.
				foreach (string path in directories)
				{
					using SafeFileHandle directory = OpenMsiTestDirectory(path, 0x10000, FileShare.ReadWrite | FileShare.Delete, IntPtr.Zero, 3, 0x02200000, IntPtr.Zero);
					Assert.False(directory.IsInvalid);
				}
			}

			using (ToolCatalog.MsiPackageLease lease = ToolCatalog.OpenMsiPackageLease(package))
			{
				Assert.Equal("package", File.ReadAllText(lease.PackageFile.FullName));
				foreach (string path in directories)
				{
					using SafeFileHandle directory = OpenMsiTestDirectory(path, 0x10000, FileShare.ReadWrite | FileShare.Delete, IntPtr.Zero, 3, 0x02200000, IntPtr.Zero);
					int error = Marshal.GetLastWin32Error();
					Assert.True(directory.IsInvalid);
					Assert.Equal(32, error);
					Assert.True(IsBlocked(() => Directory.Move(path, path + "-moved")));
				}
				File.WriteAllText(Path.Combine(package.Directory.FullName, "another.txt"), "allowed");
			}

			foreach (string path in directories)
			{
				using SafeFileHandle directory = OpenMsiTestDirectory(path, 0x10000, FileShare.ReadWrite | FileShare.Delete, IntPtr.Zero, 3, 0x02200000, IntPtr.Zero);
				Assert.False(directory.IsInvalid);
			}
			FileReference.WriteAllText(package, "released");
		}

		[Fact]
		public void MsiPackageLeaseReleasesPartialPinsWhenAParentCannotBePinned()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows directory sharing modes.");
			FileReference package = FileReference.Combine(_tempRoot, "PinFailure", "nested", "package.msi");
			DirectoryReference.CreateDirectory(package.Directory);
			FileReference.WriteAllText(package, "package");
			using (SafeFileHandle blocker = OpenMsiTestDirectory(Path.GetDirectoryName(package.Directory.FullName)!, 0x10000, FileShare.ReadWrite | FileShare.Delete, IntPtr.Zero, 3, 0x02200000, IntPtr.Zero))
			{
				Assert.False(blocker.IsInvalid);
				Assert.Throws<IOException>(() => ToolCatalog.OpenMsiPackageLease(package));
				using SafeFileHandle directory = OpenMsiTestDirectory(package.Directory.FullName, 0x10000, FileShare.ReadWrite | FileShare.Delete, IntPtr.Zero, 3, 0x02200000, IntPtr.Zero);
				Assert.False(directory.IsInvalid);
				FileReference.WriteAllText(package, "released");
			}
			Directory.Move(package.Directory.FullName, package.Directory.FullName + "-moved");
		}

		// A junction redirects the package path like a symbolic link, but any user can create one. The verified bytes behind it are refused anyway.
		[Fact]
		public async Task MsiPackageReachedThroughAJunctionIsRefusedBeforeMsiexec()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses an NTFS junction, which needs no symbolic link privilege.");
			ToolId toolId = new ToolId("launchit-junction-msi");
			int runnerCalls = 0;
			string outside = Path.Combine(_tempRoot.FullName, "JunctionTarget");
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				(_, _, _) =>
				{
					Interlocked.Increment(ref runnerCalls);
					return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
				},
				(FileReference _, out string code) =>
				{
					code = ManifestProductCode;
					return true;
				},
				code => code == ManifestProductCode && Volatile.Read(ref runnerCalls) > 0,
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment deployment = MakeHashedMsiDeployment("000000000000000000000342", directory => WriteLaunchItPackage(directory, legacyMsi: false), (directory, _) =>
			{
				// The package behind the junction has the verified bytes, so only the link check can refuse it.
				string nested = Path.Combine(directory.FullName, "nested");
				Directory.CreateDirectory(outside);
				File.Copy(Path.Combine(nested, "LaunchIt.msi"), Path.Combine(outside, "LaunchIt.msi"));
				Directory.Delete(nested, recursive: true);
				// Without long path support, cmd.exe cannot create a link past MAX_PATH, and the staging folder exceeds it on build agents.
				// The junction is made at a short path and moved into place.
				string junction = Path.Combine(_tempRoot.FullName, "Junction");
				using Process mklink = Process.Start(new ProcessStartInfo("cmd.exe") { ArgumentList = { "/c", "mklink", "/J", junction, outside }, UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true })!;
				mklink.StandardOutput.ReadToEnd();
				mklink.WaitForExit();
				Assert.Equal(0, mklink.ExitCode);
				Directory.Move(junction, nested);
				Assert.True(ManagedToolStorage.IsReparsePoint(nested));
			});
			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: deployment, source: s_verifiedArchiveSource));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Null(item.Current);
			Assert.True(item.Pending?.Failed);
			Assert.True(File.Exists(Path.Combine(outside, "LaunchIt.msi")));
			// Remove the junction before recursive fixture cleanup removes its target.
			Directory.Delete(Path.Combine(_toolsDir.FullName, toolId.ToString(), deployment.Id.ToString(), "nested"));
		}
	}
}
