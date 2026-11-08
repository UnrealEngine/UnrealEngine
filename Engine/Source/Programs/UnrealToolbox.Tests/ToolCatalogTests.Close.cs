// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		string CopyCloseFixture(CurrentToolDeploymentInfo current, string name)
		{
			string source = OperatingSystem.IsWindows() ? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "findstr.exe") : "/bin/cat";
			string target = Path.Combine(current.Dir!.FullName, name + (OperatingSystem.IsWindows() ? ".exe" : String.Empty));
			File.Copy(source, target);
			if (!OperatingSystem.IsWindows())
			{
				File.SetUnixFileMode(target, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
			}
			return target;
		}

		ToolCatalog CreateCloseCatalog(params ToolCloseTestProcess[] children)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("close-test");
			ToolProcessSnapshot snapshot = new ToolProcessSnapshot(_ => children.Where(child => !child.Process.HasExited).Select(child => child.Identity).ToArray());
			return new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance,
				null, null, _configFile, _toolsDir, processSnapshot: snapshot);
		}

		[Fact]
		public async Task CatalogCloseForcesOnlyTheApprovedApplicationAndPublishesStoppedStatus()
		{
			CurrentToolDeploymentInfo current = MakeCurrent();
			string executable = CopyCloseFixture(current, "CloseRecorder");
			string otherExecutable = CopyCloseFixture(current, "UnrelatedRecorder");
			current.Config.RunCommand = new ToolCommand { FileName = executable };
			using ToolCloseTestProcess child = new ToolCloseTestProcess(executable);
			using ToolCloseTestProcess unrelated = new ToolCloseTestProcess(otherExecutable);
			await using ToolCatalog catalog = CreateCloseCatalog(child, unrelated);
			ApplyAndFlush(catalog, MakeTool(new ToolId("close-recorder"), "Close recorder", current: current));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			catalog.RefreshRuntimeStatuses();
			catalog.UpdateMainThread();
			Assert.Equal(ToolRuntimeStatus.Running, item.RuntimeStatus);
			int prompts = 0;
			ToolCloseResult result = await item.CloseAsync((_, _) => { prompts++; return Task.FromResult(true); });
			catalog.UpdateMainThread();
			Assert.True(result.Closed);
			Assert.Equal(1, prompts);
			Assert.True(child.Process.HasExited);
			Assert.False(unrelated.Process.HasExited);
			Assert.Equal(ToolRuntimeStatus.NotRunning, item.RuntimeStatus);
			Assert.Same(current, item.Current);
		}

		[Fact]
		public async Task CatalogRefusesForceWhenTheDeclaredApplicationChangesDuringConfirmation()
		{
			CurrentToolDeploymentInfo current = MakeCurrent();
			string executable = CopyCloseFixture(current, "CloseRecorder");
			current.Config.RunCommand = new ToolCommand { FileName = executable };
			using ToolCloseTestProcess child = new ToolCloseTestProcess(executable);
			await using ToolCatalog catalog = CreateCloseCatalog(child);
			ApplyAndFlush(catalog, MakeTool(new ToolId("close-recorder"), "Close recorder", current: current));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			ToolCloseResult result = await item.CloseAsync((_, _) =>
			{
				current.Config.RunCommand = new ToolCommand { FileName = "ChangedApplication.exe" };
				return Task.FromResult(true);
			});
			Assert.False(result.Closed);
			Assert.NotNull(result.Error);
			Assert.False(child.Process.HasExited);
		}

		[Fact]
		public async Task CatalogUsesTheManifestMcpCloseOverrideAgainstTheRunningServer()
		{
			CurrentToolDeploymentInfo current = MakeCurrent();
			string executable = CopyCloseFixture(current, "CloseRecorder");
			current.Config.RunCommand = new ToolCommand { FileName = executable };
			using ToolCloseTestProcess child = new ToolCloseTestProcess(executable);
			await using ToolMcpCloseInvokerTests.RunningMcpServer server = await ToolMcpCloseInvokerTests.RunningMcpServer.StartAsync(async token =>
			{
				child.Process.StandardInput.Close();
				await child.Process.WaitForExitAsync(token);
			});
			current.Config.CloseMcp = new ToolMcpCloseCommand { Url = server.Url, Tool = "request_shutdown" };
			await using ToolCatalog catalog = CreateCloseCatalog(child);
			ApplyAndFlush(catalog, MakeTool(new ToolId("close-recorder"), "Close recorder", current: current));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			int prompts = 0;
			ToolCloseResult result = await item.CloseAsync((_, _) => { prompts++; return Task.FromResult(false); });
			Assert.True(result.Closed);
			Assert.Equal(0, prompts);
			Assert.True(child.Process.HasExited);
			Assert.Equal("request_shutdown", server.Call.GetProperty("name").GetString());
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(true, false)]
		[InlineData(false, true)]
		[InlineData(true, true)]
		public async Task CatalogUpdatesUseDeclaredCloseBeforeReplacingTheApplication(bool automatic, bool startsDuringDownload)
		{
			ToolId toolId = new ToolId("update-close-recorder");
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(ToolDeploymentId.Parse("000000000000000000000001"), "1.0",
				CreateManagedStagingDirectory(toolId, ToolDeploymentId.Parse("000000000000000000000001")), new ToolConfig());
			string executable = CopyCloseFixture(current, "UpdateCloseRecorder");
			current.Config.RunCommand = new ToolCommand { FileName = executable };
			ToolCloseTestProcess? child = startsDuringDownload ? null : new ToolCloseTestProcess(executable);
			try
			{
				await using ToolMcpCloseInvokerTests.RunningMcpServer server = await ToolMcpCloseInvokerTests.RunningMcpServer.StartAsync(async token =>
				{
					Assert.NotNull(child);
					child.Process.StandardInput.Close();
					await child.Process.WaitForExitAsync(token);
				});
				current.Config.CloseMcp = new ToolMcpCloseCommand { Url = server.Url, Tool = "request_shutdown" };
				ToolProcessSnapshot snapshot = new ToolProcessSnapshot(_ => child is { Process.HasExited: false } ? new[] { child.Identity } : Array.Empty<ToolProcessSnapshot.ProcessInfo>());
				IToolboxTelemetry telemetry = new NullToolboxTelemetry("update-close-test");
				await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
					new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance,
					null, null, _configFile, _toolsDir, processSnapshot: snapshot);
				catalog.AutoUpdate = automatic;
				MarketplaceToolDeployment latest = MakeMarketplaceDeployment(version: "2.0", extract: directory =>
				{
					if (startsDuringDownload)
					{
						child = new ToolCloseTestProcess(executable);
					}
					else
					{
						Assert.True(child!.Process.HasExited);
					}
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
				});
				ApplyAndFlush(catalog, MakeTool(toolId, "Update close recorder", latest: latest, current: current));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				if (!automatic)
				{
					item.Install();
				}
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
				catalog.UpdateMainThread();
				Assert.NotNull(child);
				Assert.True(child.Process.HasExited);
				Assert.Equal("request_shutdown", server.Call.GetProperty("name").GetString());
				Assert.Equal(latest.Id, item.Current!.Id);
				Assert.Null(item.Pending);
			}
			finally
			{
				child?.Dispose();
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task CatalogUpdateDefersWithoutForcingAndCanRetry(bool automatic)
		{
			ToolId toolId = new ToolId("deferred-close-recorder");
			CurrentToolDeploymentInfo current = new CurrentToolDeploymentInfo(ToolDeploymentId.Parse("000000000000000000000001"), "1.0",
				CreateManagedStagingDirectory(toolId, ToolDeploymentId.Parse("000000000000000000000001")), new ToolConfig());
			string executable = CopyCloseFixture(current, "DeferredCloseRecorder");
			current.Config.RunCommand = new ToolCommand { FileName = executable };
			string savedFile = Path.Combine(current.Dir!.FullName, "saved.txt");
			File.WriteAllText(savedFile, "keep this data");
			using ToolCloseTestProcess child = new ToolCloseTestProcess(executable);
			await using ToolCatalog catalog = CreateCloseCatalog(child);
			catalog.AutoUpdate = automatic;
			int extractions = 0;
			MarketplaceToolDeployment latest = MakeMarketplaceDeployment(version: "2.0", extract: directory =>
			{
				extractions++;
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			});
			MarketplaceTool tool = MakeTool(toolId, "Deferred close recorder", latest: latest, current: current);
			ApplyAndFlush(catalog, tool);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			if (!automatic)
			{
				item.Install();
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			Assert.False(child.Process.HasExited);
			Assert.Equal(0, extractions);
			Assert.Equal(current.Id, item.Current!.Id);
			Assert.Equal("keep this data", File.ReadAllText(savedFile));
			Assert.Contains("Update postponed", item.Pending!.Message, StringComparison.Ordinal);
			child.Process.StandardInput.Close();
			await child.Process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(5));
			ApplyAndFlush(catalog, tool);
			if (!automatic)
			{
				item.Install();
			}
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, toolId));
			catalog.UpdateMainThread();
			Assert.Equal(1, extractions);
			Assert.Equal(latest.Id, item.Current!.Id);
			Assert.Null(item.Pending);
		}
	}
}
