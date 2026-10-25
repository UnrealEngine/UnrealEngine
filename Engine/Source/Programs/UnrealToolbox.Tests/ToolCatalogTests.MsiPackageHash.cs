// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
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
	}
}
