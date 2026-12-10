// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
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
		// A manifest MSI is found only once its package is extracted, so the catalog decides before msiexec or removal of anything.
		// The same request from the Toolbox UI still installs.
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task McpInstallOfAnMsiFailsBeforeMsiexecWhileToolboxInstallRunsIt(bool legacyMsi)
		{
			ToolId toolId = new ToolId("launchit-mcp-msi-install");
			string productCode = legacyMsi ? LegacyMsiProductCode : ManifestProductCode;
			int runnerCalls = 0;
			MsiCommandRunner runner = (_, _, _) =>
			{
				Interlocked.Increment(ref runnerCalls);
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			CapturingTelemetry telemetry = new CapturingTelemetry("mcp-msi-install");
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
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: MakeHashedMsiDeployment("000000000000000000000310", directory => WriteLaunchItPackage(directory, legacyMsi)),
				source: s_verifiedArchiveSource, msiProductId: legacyMsi ? LegacyMsiProductCode : null));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			// A legacy product ID is declared by the source. A manifest MSI is unknown until download.
			Assert.Equal(legacyMsi, item.RunsWindowsInstallerOrElevates);

			item.InstallFromMcp();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(0, Volatile.Read(ref runnerCalls));
			Assert.Null(item.Current);
			Assert.True(item.Pending?.Failed);
			Assert.Equal(ToolCatalog.McpInstallerRefusedException.RefusalMessage, item.Pending?.Message);
			Assert.Equal("mcpInstallerRefused", Assert.Single(GetCompletionEvents(telemetry)).Properties["errorKind"]);
			using (JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile)))
			{
				Assert.False(saved.RootElement.GetProperty("items")[0].TryGetProperty("msiLifecycleIntent", out _));
			}

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(1, Volatile.Read(ref runnerCalls));
			Assert.NotNull(item.Current);
			Assert.Null(item.Pending);
			Assert.True(item.RunsWindowsInstallerOrElevates);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task McpRemovalOfAnMsiFailsBeforeMsiexecWhileToolboxRemovalRunsIt(bool legacyMsi)
		{
			ToolId toolId = new ToolId("launchit-mcp-msi-removal");
			string productCode = legacyMsi ? LegacyMsiProductCode : ManifestProductCode;
			List<string> operations = new List<string>();
			bool installed = false;
			MsiCommandRunner runner = (_, start, _) =>
			{
				lock (operations)
				{
					operations.Add(start.ArgumentList[0]);
				}
				Volatile.Write(ref installed, start.ArgumentList[0] == "/I");
				return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
			};
			await using ToolCatalog catalog = CreateCatalogWithMsiSeams(
				runner,
				(FileReference _, out string code) =>
				{
					code = productCode;
					return true;
				},
				code => code == productCode && Volatile.Read(ref installed),
				() => true,
				() => TestSystemMsiExecPath);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "LaunchIt", latest: MakeHashedMsiDeployment("000000000000000000000311", directory => WriteLaunchItPackage(directory, legacyMsi)),
				source: s_verifiedArchiveSource, msiProductId: legacyMsi ? LegacyMsiProductCode : null));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.True(item.RunsWindowsInstallerOrElevates);

			item.UninstallFromMcp();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(new[] { "/I" }, operations);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.True(item.Pending?.Failed);
			Assert.Equal(ToolCatalog.McpInstallerRefusedException.RefusalMessage, item.Pending?.Message);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(new[] { "/I", "/x" }, operations);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task McpInstallWithAnElevatedCommandStartsNoProcessWhileToolboxInstallElevates()
		{
			ToolId toolId = new ToolId("elevated-mcp-install");
			RecordingProcessRunner processRunner = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalog(processRunner);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Elevated Tool", source: s_verifiedArchiveSource, latest: MakeMarketplaceDeployment("000000000000000000000312", "1.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """{"installCommand":{"fileName":"install.exe"},"requiresElevation":true}"""))));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.False(item.RunsWindowsInstallerOrElevates);

			item.InstallFromMcp();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Null(processRunner.AwaitableLaunch);
			Assert.Null(item.Current);
			Assert.Equal(ToolCatalog.McpInstallerRefusedException.RefusalMessage, item.Pending?.Message);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.IsType<ElevatedLaunch>(processRunner.AwaitableLaunch);
			Assert.NotNull(item.Current);
			Assert.Null(item.Pending);
			Assert.True(item.RunsWindowsInstallerOrElevates);
		}

		[Fact]
		public async Task McpRemovalWithAnElevatedCommandStartsNoProcessWhileToolboxRemovalElevates()
		{
			ToolId toolId = new ToolId("elevated-mcp-removal");
			RecordingProcessRunner processRunner = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalog(processRunner);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "Elevated Tool", source: s_verifiedArchiveSource, latest: MakeMarketplaceDeployment("000000000000000000000313", "1.0", directory =>
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """{"uninstallCommand":{"fileName":"uninstall.exe"},"requiresElevation":true}"""))));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			Assert.NotNull(item.Current);
			Assert.Null(processRunner.AwaitableLaunch);
			Assert.True(item.RunsWindowsInstallerOrElevates);

			item.UninstallFromMcp();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Null(processRunner.AwaitableLaunch);
			Assert.NotNull(item.Current);
			Assert.Equal(ToolCatalog.McpInstallerRefusedException.RefusalMessage, item.Pending?.Message);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.IsType<ElevatedLaunch>(processRunner.AwaitableLaunch);
			Assert.Null(item.Current);
		}

		// UGS runs the install action the tool defines, which Toolbox cannot inspect, so an agent cannot start it.
		[Fact]
		public async Task McpUpdateOfAUgsToolRunsNoUgsCommandWhileToolboxUpdateRunsIt()
		{
			ToolId toolId = new ToolId("ugs-mcp-update");
			ToolDeploymentId previousDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000314"));
			ToolDeploymentId updatedDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000315"));
			CurrentToolDeploymentInfo previous = new CurrentToolDeploymentInfo(previousDeploymentId, "11111111-1111-1111-1111-111111111111", null,
				new ToolConfig { UninstallCommand = new ToolCommand { FileName = "ugs" } });
			int installs = 0;
			MarketplaceToolDeployment updated = MakeMarketplaceDeployment(updatedDeploymentId.ToString(), previous.Version, _ => Interlocked.Increment(ref installs));
			CapturingTelemetry telemetry = new CapturingTelemetry("mcp-ugs-update");
			await using ToolCatalog catalog = CreateCatalog(telemetry);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS Tool", current: previous, latest: updated, source: new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(item.RunsWindowsInstallerOrElevates);

			item.InstallFromMcp();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(0, Volatile.Read(ref installs));
			Assert.Equal(previousDeploymentId, item.Current?.Id);
			Assert.True(item.Pending?.Failed);
			Assert.Equal(ToolCatalog.McpInstallerRefusedException.RefusalMessage, item.Pending?.Message);
			Assert.Equal("mcpInstallerRefused", Assert.Single(GetCompletionEvents(telemetry)).Properties["errorKind"]);

			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Equal(1, Volatile.Read(ref installs));
			Assert.Equal(updatedDeploymentId, item.Current?.Id);
			Assert.Null(item.Pending);
		}

		// UGS runs the uninstall action the tool defines, which Toolbox cannot inspect, so an agent cannot start it.
		[Fact]
		public async Task McpRemovalOfAUgsToolRunsNoUgsCommandWhileToolboxRemovalRunsIt()
		{
			ToolId toolId = new ToolId("ugs-mcp-removal");
			RecordingProcessRunner processRunner = new RecordingProcessRunner();
			int verifications = 0;
			await using ToolCatalog catalog = CreateCatalogWithUgsVerifier(processRunner, (_, _) => { Interlocked.Increment(ref verifications); return Task.CompletedTask; });
			catalog.AutoUpdate = false;
			CurrentToolDeploymentInfo current = MakeCurrent("11111111-1111-1111-1111-111111111111", new ToolConfig { UninstallCommand = new ToolCommand { FileName = "ugs.exe" } });
			ApplyAndFlush(catalog, MakeTool(toolId, "UGS Tool", current: current, source: new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(item.RunsWindowsInstallerOrElevates);

			item.UninstallFromMcp();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.Null(processRunner.AwaitableLaunch);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.True(item.Pending?.Failed);
			Assert.Equal(ToolCatalog.McpInstallerRefusedException.RefusalMessage, item.Pending?.Message);

			item.Uninstall();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();

			Assert.IsType<CapturedLaunch>(processRunner.AwaitableLaunch);
			Assert.Equal(1, Volatile.Read(ref verifications));
			Assert.Null(item.Current);
		}

		// The elevated launch checks the origin too, so a future path that skips the earlier decision still cannot elevate for MCP.
		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ElevatedLaunchItselfRefusesAnMcpOperation(bool elevated)
		{
			RecordingProcessRunner processRunner = new RecordingProcessRunner();
			await using ToolCatalog catalog = CreateCatalog(processRunner);
			ApplyAndFlush(catalog, MakeTool(new ToolId("mcp-launch-check"), "Launch check", latest: MakeMarketplaceDeployment()));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Type contextType = typeof(ToolCatalog).GetNestedType("ToolOperationContext", BindingFlags.NonPublic)!;
			object context = Activator.CreateInstance(contextType)!;
			contextType.GetProperty("RequestedByMcp")!.SetValue(context, true);
			MethodInfo runCommand = typeof(ToolCatalog).GetMethod("RunCommandAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;

			Task<int> run = Assert.IsAssignableFrom<Task<int>>(runCommand.Invoke(catalog, new object[] { item, new ToolCommand { FileName = "action.exe" }, _tempRoot.FullName, elevated, true, context, CancellationToken.None }));

			if (elevated)
			{
				await Assert.ThrowsAsync<ToolCatalog.McpInstallerRefusedException>(() => run);
				Assert.Null(processRunner.AwaitableLaunch);
			}
			else
			{
				Assert.Equal(0, await run);
				Assert.IsType<CapturedLaunch>(processRunner.AwaitableLaunch);
			}
		}
	}
}
