// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		public async Task CatalogDoesNotReportClosedWhenTheApplicationChangesDuringAStoppedProcessScan()
		{
			CurrentToolDeploymentInfo current = MakeCurrent();
			string stoppedExecutable = CopyCloseFixture(current, "StoppedRecorder");
			string runningExecutable = CopyCloseFixture(current, "RunningRecorder");
			current.Config.RunCommand = new ToolCommand { FileName = stoppedExecutable };
			using ToolCloseTestProcess child = new ToolCloseTestProcess(runningExecutable);
			bool changeApplication = false;
			ToolProcessSnapshot snapshot = new ToolProcessSnapshot(_ =>
			{
				if (changeApplication)
				{
					current.Config.RunCommand = new ToolCommand { FileName = runningExecutable };
				}
				return new[] { child.Identity };
			});
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("close-test");
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance,
				null, null, _configFile, _toolsDir, processSnapshot: snapshot);
			ApplyAndFlush(catalog, MakeTool(new ToolId("close-recorder"), "Close recorder", current: current));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			changeApplication = true;
			ToolCloseResult result = await item.CloseAsync((_, _) => throw new InvalidOperationException("A changed application must be rechecked before Force Close."));
			Assert.False(result.Closed);
			Assert.NotNull(result.Error);
			Assert.False(child.Process.HasExited);
		}

		[Fact]
		public async Task CatalogDoesNotReportClosedWhenTheApplicationChangesDuringShutdown()
		{
			CurrentToolDeploymentInfo current = MakeCurrent();
			string executable = CopyCloseFixture(current, "OriginalRecorder");
			string replacement = CopyCloseFixture(current, "ReplacementRecorder");
			current.Config.RunCommand = new ToolCommand { FileName = executable };
			using ToolCloseTestProcess child = new ToolCloseTestProcess(executable);
			using ToolCloseTestProcess other = new ToolCloseTestProcess(replacement);
			await using ToolMcpCloseInvokerTests.RunningMcpServer server = await ToolMcpCloseInvokerTests.RunningMcpServer.StartAsync(async token =>
			{
				current.Config.RunCommand = new ToolCommand { FileName = replacement };
				child.Process.StandardInput.Close();
				await child.Process.WaitForExitAsync(token);
			});
			current.Config.CloseMcp = new ToolMcpCloseCommand { Url = server.Url, Tool = "request_shutdown" };
			await using ToolCatalog catalog = CreateCloseCatalog(child, other);
			ApplyAndFlush(catalog, MakeTool(new ToolId("close-recorder"), "Close recorder", current: current));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			ToolCloseResult result = await item.CloseAsync((_, _) => throw new InvalidOperationException("A cooperative close must not request Force Close."));
			Assert.False(result.Closed);
			Assert.NotNull(result.Error);
			Assert.True(child.Process.HasExited);
			Assert.False(other.Process.HasExited);
		}

		[Theory]
		[InlineData("CloseRecorder")]
		[InlineData("nodeeditor")]
		public async Task CatalogCloseForcesOnlyTheApprovedApplicationAndPublishesStoppedStatus(string name)
		{
			CurrentToolDeploymentInfo current = MakeCurrent();
			string executable = CopyCloseFixture(current, name);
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

		[Fact]
		public async Task CatalogSendsTheDeclaredCloseRequestWhenTheProcessCannotBeIdentified()
		{
			CurrentToolDeploymentInfo current = MakeCurrent();
			string executable = CopyCloseFixture(current, "CloseRecorder");
			current.Config.RunCommand = new ToolCommand { FileName = executable };
			await using ToolMcpCloseInvokerTests.RunningMcpServer server = await ToolMcpCloseInvokerTests.RunningMcpServer.StartAsync();
			current.Config.CloseMcp = new ToolMcpCloseCommand { Url = server.Url, Tool = "request_shutdown" };
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("close-test");
			// A process whose image path cannot be read matches by name only, so its identity stays unknown.
			ToolProcessSnapshot snapshot = new ToolProcessSnapshot(_ => new[] { new ToolProcessSnapshot.ProcessInfo("CloseRecorder", null) });
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance,
				null, null, _configFile, _toolsDir, processSnapshot: snapshot);
			ApplyAndFlush(catalog, MakeTool(new ToolId("close-recorder"), "Close recorder", current: current));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			int prompts = 0;
			ToolCloseResult result = await item.CloseAsync((_, _) => { prompts++; return Task.FromResult(false); });
			Assert.Equal("request_shutdown", server.Call.GetProperty("name").GetString());
			Assert.False(result.Closed);
			Assert.NotNull(result.Error);
			Assert.Equal(0, prompts);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task CatalogWaitsForUnidentifiedApplicationToFinishDeclaredShutdown(bool includesIdentifiedProcess)
		{
			CurrentToolDeploymentInfo current = MakeCurrent();
			string executable = CopyCloseFixture(current, "CloseRecorder");
			current.Config.RunCommand = new ToolCommand { FileName = executable };
			using ToolCloseTestProcess child = new ToolCloseTestProcess(executable);
			using ToolCloseTestProcess? identified = includesIdentifiedProcess ? new ToolCloseTestProcess(executable) : null;
			TaskCompletionSource requested = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource scanned = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task shutdown = Task.Run(async () =>
			{
				await scanned.Task.WaitAsync(TimeSpan.FromSeconds(5), TestContext.Current.CancellationToken);
				await Task.Delay(TimeSpan.FromMilliseconds(200), TestContext.Current.CancellationToken);
				child.Process.StandardInput.Close();
				await child.Process.WaitForExitAsync(TestContext.Current.CancellationToken).WaitAsync(TimeSpan.FromSeconds(5));
			});
			await using ToolMcpCloseInvokerTests.RunningMcpServer server = await ToolMcpCloseInvokerTests.RunningMcpServer.StartAsync(async token =>
			{
				if (identified != null)
				{
					identified.Process.StandardInput.Close();
					await identified.Process.WaitForExitAsync(token);
				}
				requested.TrySetResult();
			});
			current.Config.CloseMcp = new ToolMcpCloseCommand { Url = server.Url, Tool = "request_shutdown" };
			ToolProcessSnapshot snapshot = new ToolProcessSnapshot(_ =>
			{
				ToolProcessSnapshot.ProcessInfo[] observed = (child.Process.HasExited ? Array.Empty<ToolProcessSnapshot.ProcessInfo>() : new[] { new ToolProcessSnapshot.ProcessInfo("CloseRecorder", null) })
					.Concat(identified is { Process.HasExited: false } ? new[] { identified.Identity } : Array.Empty<ToolProcessSnapshot.ProcessInfo>()).ToArray();
				if (requested.Task.IsCompleted)
				{
					scanned.TrySetResult();
				}
				return observed;
			});
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("close-test");
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance,
				null, null, _configFile, _toolsDir, processSnapshot: snapshot);
			ApplyAndFlush(catalog, MakeTool(new ToolId("close-recorder"), "Close recorder", current: current));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			try
			{
				ToolCloseResult result = await item.CloseAsync((_, _) => throw new InvalidOperationException("An unidentified application cannot be forced."),
					TestContext.Current.CancellationToken).WaitAsync(TimeSpan.FromSeconds(5));
				Assert.True(result.Closed);
				Assert.True(child.Process.HasExited, "The declared request must retain the actual shutdown wait.");
			}
			finally
			{
				scanned.TrySetResult();
				await shutdown.WaitAsync(TimeSpan.FromSeconds(5), TestContext.Current.CancellationToken);
			}
		}

		[Fact]
		public async Task ManagedRuntimeStatusReadsThePublishedObservationWithoutResolvingFilesAgain()
		{
			CurrentToolDeploymentInfo current = MakeCurrent();
			string executable = CopyCloseFixture(current, "RuntimeRecorder");
			current.Config.RunCommand = new ToolCommand { FileName = Path.GetFileName(executable) };
			using ToolCloseTestProcess child = new ToolCloseTestProcess(executable);
			await using ToolCatalog catalog = CreateCloseCatalog(child);
			ApplyAndFlush(catalog, MakeTool(new ToolId("runtime-recorder"), "Runtime recorder", current: current));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			catalog.RefreshRuntimeStatuses();
			catalog.UpdateMainThread();
			Assert.Equal(ToolRuntimeStatus.Running, item.RuntimeStatus);
			File.Move(executable, executable + ".away");
			Assert.Equal(ToolRuntimeStatus.Running, item.RuntimeStatus);
			current.Config.RunCommand = new ToolCommand { FileName = "ChangedApplication.exe" };
			Assert.Equal(ToolRuntimeStatus.Unknown, item.RuntimeStatus);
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
