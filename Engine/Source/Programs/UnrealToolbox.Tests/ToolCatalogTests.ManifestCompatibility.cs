// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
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
