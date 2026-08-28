// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class UnrealGameSyncMarketplaceTests : IDisposable
	{
		sealed class FakeUnrealGameSyncInterop : UnrealGameSyncInterop
		{
			readonly int _listExitCode;
			readonly string _listOutput;

			public int UpdateExitCode { get; set; }
			public string UpdateOutput { get; set; } = String.Empty;
			public bool HangUpdateCheck { get; set; }
			public TimeSpan CommandTimeout { get; set; } = TimeSpan.FromMilliseconds(25);
			internal override TimeSpan DiscoveryTimeout => CommandTimeout;

			public FakeUnrealGameSyncInterop(int listExitCode = 0, string? listOutput = null)
				: base(NullLogger<UnrealGameSyncInterop>.Instance)
			{
				_listExitCode = listExitCode;
				_listOutput = listOutput ?? String.Empty;
			}

			internal override async Task<(int ExitCode, string Output, string ErrorOutput)> RunCommandAsync(string arguments, CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (arguments == "tools -CheckAvailableUpdates")
				{
					if (HangUpdateCheck)
					{
						await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
					}
					return (UpdateExitCode, UpdateOutput, String.Empty);
				}
				int exitCode = arguments == "tools -List" ? _listExitCode : 0;
				string output = arguments == "tools -List" ? _listOutput : String.Empty;
				return (exitCode, output, String.Empty);
			}
		}

		sealed class HangingUnrealGameSyncInterop : UnrealGameSyncInterop
		{
			public HangingUnrealGameSyncInterop(TimeSpan discoveryTimeout)
				: base(NullLogger<UnrealGameSyncInterop>.Instance)
			{
				DiscoveryTimeout = discoveryTimeout;
			}

			internal override TimeSpan DiscoveryTimeout { get; }

			internal override async Task<(int ExitCode, string Output, string ErrorOutput)> RunCommandAsync(string arguments, CancellationToken cancellationToken)
			{
				if (arguments == "tools -List")
				{
					await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				}
				return (0, String.Empty, String.Empty);
			}
		}

		readonly DirectoryReference _tempRoot = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(UnrealGameSyncMarketplaceTests), Guid.NewGuid().ToString("N")));

		public void Dispose()
		{
			if (DirectoryReference.Exists(_tempRoot))
			{
				Directory.Delete(_tempRoot.FullName, recursive: true);
			}
		}

		UnrealGameSyncMarketplace CreateMarketplace(UnrealGameSyncInterop interop)
			=> new UnrealGameSyncMarketplace(
				new UnrealGameSyncMarketplaceDeploySettings(),
				interop,
				FileReference.Combine(_tempRoot, "UnrealGameSyncMarketplace.json"),
				NullLogger<UnrealGameSyncMarketplace>.Instance);

		ToolCatalog CreateCatalog(IToolMarketplace marketplace)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
			return new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry, builder, NullToolLaunchSettingsService.Instance, null, null,
				FileReference.Combine(_tempRoot, "Tools.json"), DirectoryReference.Combine(_tempRoot, "Tools"));
		}

		static void SeedCachedTool(UnrealGameSyncMarketplace marketplace)
		{
			FieldInfo cachedToolsField = typeof(UnrealGameSyncMarketplace).GetField("_cachedTools", BindingFlags.Instance | BindingFlags.NonPublic)!;
			ParsedToolInfo cachedTool = new ParsedToolInfo(
				new ToolId("cached-ugs-tool"),
				new Guid("11111111-1111-1111-1111-111111111111"),
				"Cached UGS Tool",
				"Cached before the current discovery attempt",
				true,
				Array.Empty<string>());
			cachedToolsField.SetValue(marketplace, new List<ParsedToolInfo> { cachedTool });
		}

		[Theory]
		[InlineData(0, "", false, ToolCatalogRefreshResult.Success)]
		[InlineData(1, "", false, ToolCatalogRefreshResult.Failed)]
		[InlineData(0, "Error while polling Horde for available tools: unavailable", false, ToolCatalogRefreshResult.Failed)]
		[InlineData(0, "Error while polling Perforce for available tools: unavailable", false, ToolCatalogRefreshResult.Failed)]
		[InlineData(0, "", true, ToolCatalogRefreshResult.Failed)]
		public async Task ManualRefreshRequiresSuccessfulVersionCheck(int exitCode, string output, bool hang, ToolCatalogRefreshResult expected)
		{
			SynchronizationContext? previousContext = SynchronizationContext.Current;
			SynchronizationContext.SetSynchronizationContext(null);
			try
			{
				FakeUnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listOutput: "11111111-1111-1111-1111-111111111111\tInstalledTool\tTrue\tInstalled tool")
				{
					UpdateExitCode = exitCode,
					UpdateOutput = output,
					HangUpdateCheck = hang
				};
				await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
				await using ToolCatalog catalog = CreateCatalog(marketplace);
				catalog.AutoUpdate = false;
				catalog.Start();
				await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5));

				Assert.Equal(expected, await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
				// Inventory remains complete even if checking newer versions fails.
				Assert.True(marketplace.LastRefreshWasAuthoritative);
				catalog.UpdateMainThread();
				Assert.Equal("InstalledTool", Assert.Single(((IToolCatalog)catalog).Items).Name);

				interop.UpdateExitCode = 0;
				interop.UpdateOutput = String.Empty;
				interop.HangUpdateCheck = false;
				Assert.Equal(ToolCatalogRefreshResult.Success, await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previousContext);
			}
		}

		[Fact]
		public async Task UpdateCheckCancellationIsNotReportedAsRefreshFailure()
		{
			FakeUnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop { HangUpdateCheck = true, CommandTimeout = Timeout.InfiniteTimeSpan };
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			Task<IReadOnlyList<MarketplaceTool>> refresh = marketplace.GetToolsAsync(cancellationSource.Token);
			Assert.False(refresh.IsCompleted);
			cancellationSource.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => refresh);
		}

		[Fact]
		public async Task FailedDiscoveryPreservesCachedToolsAndIsNonAuthoritative()
		{
			UnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listExitCode: 1);
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
			SeedCachedTool(marketplace);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Single(tools);
			IToolMarketplaceRefreshState refreshState = Assert.IsAssignableFrom<IToolMarketplaceRefreshState>(marketplace);
			Assert.False(refreshState.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task TimedOutDiscoveryPreservesCachedToolsAndIsNonAuthoritative()
		{
			UnrealGameSyncInterop interop = new HangingUnrealGameSyncInterop(TimeSpan.FromMilliseconds(25.0));
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
			SeedCachedTool(marketplace);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));

			Assert.Single(tools);
			IToolMarketplaceRefreshState refreshState = Assert.IsAssignableFrom<IToolMarketplaceRefreshState>(marketplace);
			Assert.False(refreshState.LastRefreshWasAuthoritative);
		}

		[Theory]
		[InlineData("Perforce", false)]
		[InlineData("Horde", false)]
		[InlineData("Perforce", true)]
		[InlineData("Horde", true)]
		public async Task ZeroExitBackendFailurePreservesCachedInventory(string backend, bool includesPartialResults)
		{
			// UGS can print a backend error and still exit zero. Neither empty nor partial output is authoritative.
			string output = $"Retrieving tools information, please wait.\nError while polling {backend} for available tools: unavailable\nAvailable Tools:\n"
				+ "Id\tName\tEnabled\tDescription\tDependencies\n";
			if (includesPartialResults)
			{
				output += "22222222-2222-2222-2222-222222222222\tPartialTool\tTrue\tIncomplete inventory\t\n";
			}
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(new FakeUnrealGameSyncInterop(listOutput: output));
			SeedCachedTool(marketplace);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Equal(new ToolId("cached-ugs-tool"), Assert.Single(tools).Id);
			Assert.False(marketplace.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task BackendErrorWordsInToolDescriptionDoNotInvalidateDiscovery()
		{
			string output = "11111111-1111-1111-1111-111111111111\tLogViewer\tTrue\tExplains Error while polling Horde for available tools: failures\t";
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(new FakeUnrealGameSyncInterop(listOutput: output));

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Single(tools);
			Assert.True(marketplace.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task DiscoveredUgsUninstallResolvesThePlatformExecutable()
		{
			// The installed UGS bundle can contain both an extensionless ELF binary and the Windows executable.
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(FileReference.Combine(_tempRoot, "ugs"), "non-Windows executable fixture");
			FileReference.WriteAllText(FileReference.Combine(_tempRoot, "ugs.exe"), "Windows executable fixture");
			string output = "11111111-1111-1111-1111-111111111111\tInstalledTool\tTrue\tAlready installed\t";
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(new FakeUnrealGameSyncInterop(listOutput: output));

			MarketplaceTool tool = Assert.Single(await marketplace.GetToolsAsync(CancellationToken.None));
			ToolCommand command = Assert.IsType<ToolCommand>(Assert.IsType<CurrentToolDeploymentInfo>(tool.CurrentDeployment).Config.UninstallCommand);
			string expectedName = OperatingSystem.IsWindows() ? "ugs.exe" : "ugs";

			Assert.Equal(expectedName, command.FileName);
			Assert.Equal(Path.Combine(_tempRoot.FullName, expectedName), ToolCommand.ResolveExecutablePath(_tempRoot.FullName, _tempRoot.FullName, command.FileName));
		}

		[Fact]
		public async Task SuccessfulEmptyDiscoveryClearsCachedToolsAndIsAuthoritative()
		{
			UnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop();
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
			SeedCachedTool(marketplace);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Empty(tools);
			IToolMarketplaceRefreshState refreshState = Assert.IsAssignableFrom<IToolMarketplaceRefreshState>(marketplace);
			Assert.True(refreshState.LastRefreshWasAuthoritative);
		}

		[Fact]
		public async Task DiscoveryReturnsOnlyToolsAlreadyInstalledThroughUnrealGameSync()
		{
			string output = "11111111-1111-1111-1111-111111111111\tInstalledTool\tTrue\tAlready installed\n"
				+ "22222222-2222-2222-2222-222222222222\tAvailableTool\tFalse\tNot installed";
			UnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listOutput: output);
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			MarketplaceTool installedTool = Assert.Single(tools);
			Assert.Equal("InstalledTool", installedTool.Name);
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(installedTool.CurrentDeployment);
			Assert.Null(current.Dir);
			Assert.NotNull(current.Config.UninstallCommand);
			Assert.False(Directory.Exists(Path.Combine(_tempRoot.FullName, "Tools")));
		}

		[Fact]
		public async Task DiscoveryWithOnlyAvailableToolsReturnsAuthoritativeEmptySnapshot()
		{
			string output = "22222222-2222-2222-2222-222222222222\tAvailableTool\tFalse\tNot installed";
			UnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listOutput: output);
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);

			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);

			Assert.Empty(tools);
			Assert.True(marketplace.LastRefreshWasAuthoritative);
		}

		[Theory]
		[InlineData(1, false)]
		[InlineData(0, false)]
		public async Task CatalogNeverShowsCachedUninstalledUnrealGameSyncTools(int listExitCode, bool expectedPresent)
		{
			// Cached uninstalled UGS tools must remain hidden even when discovery fails or the item was pinned.
			ToolId toolId = new ToolId("cached-pinned-ugs-tool");
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync");
			UnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop(listExitCode);
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
			await using ToolCatalog catalog = CreateCatalog(marketplace);
			catalog.SetMarketplaceTools(new[] { new MarketplaceTool(toolId, "Cached UGS Tool", "Cached before refresh", null, null, source) });
			catalog.UpdateMainThread();
			catalog.SetPinned(toolId, true);
			catalog.UpdateMainThread();

			catalog.Start();
			await catalog.InitialRefreshCompletedTask.WaitAsync(TimeSpan.FromSeconds(5));
			catalog.UpdateMainThread();

			Assert.Equal(expectedPresent, ((IToolCatalog)catalog).Items.Any(item => item.Id == toolId));
		}

		[Fact]
		public async Task DiscoveryCancellationIsNotSwallowed()
		{
			UnrealGameSyncInterop interop = new FakeUnrealGameSyncInterop();
			await using UnrealGameSyncMarketplace marketplace = CreateMarketplace(interop);
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			cancellationSource.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => marketplace.GetToolsAsync(cancellationSource.Token));
		}

		[Fact]
		public async Task DiscoveryCancellationDuringCommandIsNotReportedAsTimeout()
		{
			// Caller cancellation must not race the separate discovery timeout.
			UnrealGameSyncInterop interop = new HangingUnrealGameSyncInterop(Timeout.InfiniteTimeSpan);
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			Task<List<ParsedToolInfo>> discoveryTask = interop.ListToolsAsync(cancellationSource.Token);
			Assert.False(discoveryTask.IsCompleted);
			cancellationSource.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => discoveryTask);
		}
	}
}
