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

			public FakeUnrealGameSyncInterop(int listExitCode = 0)
				: base(NullLogger<UnrealGameSyncInterop>.Instance)
			{
				_listExitCode = listExitCode;
			}

			internal override Task<(int ExitCode, string Output)> RunCommandAsync(string arguments, CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				int exitCode = arguments == "tools -List" ? _listExitCode : 0;
				return Task.FromResult((exitCode, String.Empty));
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
				false,
				Array.Empty<string>());
			cachedToolsField.SetValue(marketplace, new List<ParsedToolInfo> { cachedTool });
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

		[Theory]
		[InlineData(1, true)]
		[InlineData(0, false)]
		public async Task CatalogPrunesCachedPinnedToolOnlyAfterAuthoritativeRefresh(int listExitCode, bool expectedPresent)
		{
			// Failed discovery must retain cached catalog state. A successful empty snapshot must remove it, even when pinned.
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
	}
}
