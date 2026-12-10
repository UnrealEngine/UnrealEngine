// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text.Json;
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
		const string RetiredOwnedMsiPackage = "BBBBBBBB-BBBB-4BBB-8BBB-BBBBBBBBBBBB";
		const string RetiredOwnedMsiSid = "S-1-5-21-123";

		ToolCatalog CreateRetiredOwnedMsiCatalog(MsiCommandRunner runner)
		{
			DirectoryReference.CreateDirectory(_tempRoot);
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("retired-owned-msi-tests");
			return new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance,
				null, null, _configFile, _toolsDir, msiCommandRunner: runner,
				msiPackageIdentityReader: (FileReference _, out MsiPackageIdentityInfo? identity) =>
				{
					identity = new MsiPackageIdentityInfo(ManifestProductCode, null, "1.0.0", RetiredOwnedMsiPackage);
					return true;
				},
				msiProductResolver: (_, _, _, _) => new MsiProductResolution(MsiProductResolutionStatus.Installed,
					new MsiProductInstance(ManifestProductCode, MsiInstallContext.UserUnmanaged, RetiredOwnedMsiSid)),
				msiProductPackageCodeReader: _ => RetiredOwnedMsiPackage, isWindows: () => true,
				msiExecutablePath: () => TestSystemMsiExecPath,
				ownedMsiStateDirectory: Path.Combine(_tempRoot.FullName, "Lifecycle"));
		}

		MarketplaceTool MakeRetiredOwnedMsiTool()
			=> MakeTool(new ToolId("retired-owned-msi"), "Retired owned MSI",
				source: new ToolSourceInfo(ToolSourceKind.Horde, "retired-test.example"),
				latest: MakeMarketplaceDeployment("000000000000000000000771", "1.0.0", directory =>
				{
					WriteManifestMsi(directory, "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true);
					string path = Path.Combine(directory.FullName, "Toolbox.json");
					File.WriteAllText(path, File.ReadAllText(path).Replace("\"type\":\"msi\"", "\"type\":\"msi\",\"requiresToolbox\":true", StringComparison.Ordinal));
				}));

		DirectoryReference CreateRetiredOwnedDeployment(ToolId toolId, ToolDeploymentId deploymentId)
		{
			Assert.True(ManagedToolStorage.TryClaimToolDirectory(_toolsDir.FullName, toolId, out string? error), error);
			DirectoryReference deploymentDirectory = ManagedToolStorage.GetDeploymentDirectory(_toolsDir.FullName, toolId, deploymentId);
			DirectoryReference.CreateDirectory(deploymentDirectory);
			WriteManifestMsi(deploymentDirectory.ToDirectoryInfo(), "Toolbox.json", "package.msi", ManifestProductCode, manualInstall: true);
			string manifestPath = Path.Combine(deploymentDirectory.FullName, "Toolbox.json");
			File.WriteAllText(manifestPath, File.ReadAllText(manifestPath).Replace("\"type\":\"msi\"", "\"type\":\"msi\",\"requiresToolbox\":true", StringComparison.Ordinal));
			return deploymentDirectory;
		}

		[Fact]
		public async Task RetiredOwnedMsiManifestIsRejectedBeforeNativeExecution()
		{
			int calls = 0;
			await using ToolCatalog catalog = CreateRetiredOwnedMsiCatalog((_, _, _) =>
			{
				calls++;
				throw new InvalidOperationException("The retired worker must not run.");
			});
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeRetiredOwnedMsiTool());
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, item.Id));
			catalog.UpdateMainThread();

			Assert.Equal(0, calls);
			Assert.Null(item.Current);
			Assert.True(item.Pending?.Failed);
			Assert.Contains("retired", item.LifecycleError, StringComparison.OrdinalIgnoreCase);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.False(Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).TryGetProperty("msiLifecycleIntent", out _));
		}

		[Fact]
		public async Task RetiredOwnedMsiStateBlocksRepairAndUninstallWithoutNativeExecution()
		{
			ToolId toolId = new ToolId("retired-owned-msi-state");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000771"));
			DirectoryReference.CreateDirectory(_toolsDir);
			CreateRetiredOwnedDeployment(toolId, deploymentId);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Retired owned MSI",
						description = "Historical state",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "retired-test.example",
						managedToolsRoot = _toolsDir.FullName,
						current = new { id = deploymentId.ToString(), version = "1.0.0" },
						currentMsiIsManifest = true,
						currentMsiProductCode = ManifestProductCode,
						currentMsiUpgradeCode = (string?)null,
						currentMsiInstallContext = MsiInstallContext.UserUnmanaged,
						currentMsiUserSid = RetiredOwnedMsiSid,
						currentMsiRequiresToolbox = true,
					},
				},
			}));

			int calls = 0;
			await using ToolCatalog catalog = CreateRetiredOwnedMsiCatalog((_, _, _) =>
			{
				calls++;
				throw new InvalidOperationException("The retired worker must not run.");
			});
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			Assert.False(item.CanRepair);
			Assert.Contains("retired", item.LifecycleError, StringComparison.OrdinalIgnoreCase);
			item.Repair();
			item.Uninstall();
			Assert.Equal(0, calls);
			Assert.NotNull(item.Current);
			Assert.Null(item.Pending);
		}

		[Fact]
		public async Task RetiredOwnedMsiRetryIntentRemainsEvidenceWithoutOfferingRetry()
		{
			ToolId toolId = new ToolId("retired-owned-msi-retry");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000771"));
			Guid operationId = Guid.Parse("aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee");
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Retired owned MSI retry",
						description = "Historical operation",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "retired-test.example",
						managedToolsRoot = _toolsDir.FullName,
						latestMarketplace = new { id = deploymentId.ToString(), version = "1.0.0" },
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
							declaredUpgradeCode = (string?)null,
							intendedInstallContext = (int)MsiInstallContext.UserUnmanaged,
							intendedUserSid = RetiredOwnedMsiSid,
							expectedPackageCode = RetiredOwnedMsiPackage,
							toolboxOperationId = operationId,
							toolboxRetryAllowed = true,
						},
					},
				},
			}));

			int calls = 0;
			await using ToolCatalog catalog = CreateRetiredOwnedMsiCatalog((_, _, _) =>
			{
				calls++;
				throw new InvalidOperationException("The retired worker must not run.");
			});
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			Assert.False(item.IsOwnedMsiRetryPending);
			Assert.Contains("retired", item.LifecycleError, StringComparison.OrdinalIgnoreCase);
			item.Install();
			Assert.Equal(0, calls);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement intent = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).GetProperty("msiLifecycleIntent");
			Assert.Equal(operationId, intent.GetProperty("toolboxOperationId").GetGuid());
			Assert.True(intent.GetProperty("toolboxRetryAllowed").GetBoolean());
		}

		[Theory]
		[InlineData("missing", RetiredOwnedMsiPackage, false, "retired")]
		[InlineData("dirty", RetiredOwnedMsiPackage, false, "retired")]
		[InlineData("different", RetiredOwnedMsiPackage, false, "retired")]
		[InlineData("clean", RetiredOwnedMsiPackage, true, "retired")]
		[InlineData("clean", "{BBBBBBBB-BBBB-4BBB-8BBB-BBBBBBBBBBBB}", true, "retired")]
		[InlineData("clean", "bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb", true, "retired")]
		[InlineData("clean", "{bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb}", true, "retired")]
		[InlineData("clean", "CCCCCCCC-CCCC-4CCC-8CCC-CCCCCCCCCCCC", false, "retired")]
		[InlineData("clean", "not-a-guid", false, "invalid")]
		[InlineData("clean", null, false, "invalid")]
		public async Task RetiredOwnedMsiReceiptRecoveryUsesOnlyMatchingCleanEvidence(string receipt, string? expectedPackageCode, bool recover, string expectedExplanation)
		{
			ToolId toolId = new ToolId("retired-owned-msi-receipt");
			ToolDeploymentId deploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000772"));
			Guid operationId = Guid.Parse("aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee");
			DirectoryReference.CreateDirectory(_toolsDir);
			CreateRetiredOwnedDeployment(toolId, deploymentId);
			FileReference.WriteAllText(_configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = toolId.ToString(),
						name = "Retired owned MSI receipt",
						description = "Historical receipt",
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "retired-test.example",
						managedToolsRoot = _toolsDir.FullName,
						currentMsiIsManifest = true,
						currentMsiProductCode = ManifestProductCode,
						currentMsiManualInstall = true,
						currentMsiRequiresElevation = false,
						msiLifecycleIntent = new
						{
							operation = (int)MsiLifecycleOperation.Install,
							managedStagingRoot = _toolsDir.FullName,
							deploymentId = deploymentId.ToString(),
							marketplaceVersion = "1.0.0",
							expectedProductCode = ManifestProductCode,
							intendedInstallContext = (int)MsiInstallContext.UserUnmanaged,
							intendedUserSid = RetiredOwnedMsiSid,
							expectedPackageCode,
							toolboxOperationId = operationId,
						},
					},
				},
			}));
			string lifecycleDirectory = Path.Combine(_tempRoot.FullName, "Lifecycle");
			if (receipt != "missing")
			{
				Guid receiptOperation = receipt == "different" ? Guid.NewGuid() : operationId;
				using ToolboxMsiGate gate = ToolboxMsiGate.Begin(toolId.ToString(), receiptOperation, true, lifecycleDirectory);
				if (receipt != "dirty")
				{
					gate.Complete();
				}
			}

			int calls = 0;
			await using ToolCatalog catalog = CreateRetiredOwnedMsiCatalog((_, _, _) =>
			{
				calls++;
				throw new InvalidOperationException("Receipt recovery must not rerun the retired worker.");
			});
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			Assert.Equal(recover, item.Current != null);
			Assert.False(item.IsOwnedMsiRetryPending);
			Assert.Contains(expectedExplanation, item.LifecycleError, StringComparison.OrdinalIgnoreCase);
			Assert.Equal(0, calls);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray());
			Assert.Equal(!recover, savedItem.TryGetProperty("msiLifecycleIntent", out _));
			if (recover)
			{
				Assert.True(savedItem.GetProperty("currentMsiRequiresToolbox").GetBoolean());
			}

			string? lifecycleError = item.LifecycleError;
			CurrentToolDeploymentInfo? current = item.Current;
			ApplyAndFlush(catalog, MakeTool(toolId, "Retired owned MSI receipt",
				source: new ToolSourceInfo(ToolSourceKind.Horde, "retired-test.example")));
			Assert.Same(current, item.Current);
			Assert.False(item.CanRepair);
			Assert.Equal(lifecycleError, item.LifecycleError);
			Assert.Equal(0, calls);
		}
	}
}
