// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[Fact]
		public void MacTerminalHandoffKeepsPathsAndLiteralArgumentsOutsideAppleScript()
		{
			string directory = Path.Combine(_tempRoot.FullName, "project's workspace");
			string executable = Path.Combine(_tempRoot.FullName, "tool's launcher");
			DetachedLaunch launch = ToolCatalog.CreateMacTerminalLaunch(executable, directory, new[] { "", "literal ' quote", "$(touch /tmp/unsafe)\nend tell", "trailing\\" });
			Assert.Equal("/usr/bin/osascript", launch.Executable);
			Assert.Equal(directory, launch.WorkingDirectory?.FullName);
			Assert.Equal("-e", launch.Arguments[0]);
			Assert.Contains("com.apple.Terminal", launch.Arguments[1], StringComparison.Ordinal);
			Assert.DoesNotContain("/tmp/unsafe", launch.Arguments[1], StringComparison.Ordinal);
			Assert.Equal("--", launch.Arguments[2]);
			Assert.Equal("cd '" + directory.Replace("'", "'\"'\"'", StringComparison.Ordinal) + "' && '"
				+ executable.Replace("'", "'\"'\"'", StringComparison.Ordinal) + "' '' 'literal '\"'\"' quote' '$(touch /tmp/unsafe)\nend tell' 'trailing\\'", launch.Arguments[3]);
		}

		[Fact]
		public void MacTerminalHandoffRejectsNulBeforeCreatingAProcessRequest()
		{
			Assert.Throws<ArgumentException>(() => ToolCatalog.CreateMacTerminalLaunch(_tempRoot.FullName, _tempRoot.FullName, new[] { "invalid\0value" }));
		}

		static SemaphoreSlim GetOwnerInstallerGate(ToolCatalog catalog)
			=> Assert.IsType<SemaphoreSlim>(typeof(ToolCatalog).GetField("_msiSemaphore", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(catalog));

		static async Task WaitForOwnerQueueAsync(ToolCatalog catalog, IToolCatalogItem item)
		{
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
			while (true)
			{
				catalog.UpdateMainThread();
				if (item.ToolOwned?.Operation?.Message == "Waiting for other installation or removal work to finish.")
				{
					return;
				}
				await Task.Delay(10, timeout.Token);
			}
		}

		[AvaloniaFact]
		public async Task QueuedExternalSetupCanBeCanceledBeforeOwnerHandoff()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			SemaphoreSlim gate = GetOwnerInstallerGate(catalog);
			await gate.WaitAsync();
			Task<bool>? operation = null;
			try
			{
				operation = item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision);
				await WaitForOwnerQueueAsync(catalog, item);
				using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(item, catalog);
				Assert.True(card.ShowStopWaiting);
				Assert.Equal(0, runner.AwaitableStarts);
				item.Cancel();
				Assert.False(await operation.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.Equal(0, runner.AwaitableStarts);
				Assert.Empty(runner.Detached);
			}
			finally
			{
				gate.Release();
				if (operation != null)
				{
					item.Cancel();
					await operation.WaitAsync(TimeSpan.FromSeconds(5));
				}
			}
		}

		[Fact]
		public async Task DetachedExternalProcessKeepsTheSharedInstallerGateUntilExit()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			SemaphoreSlim gate = GetOwnerInstallerGate(catalog);
			Task<bool> operation = item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision);
			await runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Equal(0, gate.CurrentCount);
			item.Cancel();
			Assert.Equal(0, gate.CurrentCount);
			Assert.False(runner.Handle.Disposed);
			File.WriteAllText(descriptor.ExternalInstallation!.ExecutablePath, "owner completed setup");
			runner.Handle.Exit.SetResult(0);
			Assert.True(await operation.WaitAsync(TimeSpan.FromSeconds(5)));
			Assert.Equal(1, gate.CurrentCount);
			Assert.True(runner.Handle.Disposed);
		}

		[Fact]
		public async Task ExternalBrowserSetupDoesNotWaitForMsiOrClaimAnInstallation()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor(present: false);
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(item.ToolOwned!.OpensSetupPage);
			SemaphoreSlim gate = GetOwnerInstallerGate(catalog);
			await gate.WaitAsync();
			try
			{
				Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision).WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.Single(runner.Detached);
				Assert.Equal(0, runner.AwaitableStarts);
				catalog.UpdateMainThread();
				Assert.Equal(ExternalToolOperationStatus.HandoffOpened, item.ToolOwned!.Operation!.Status);
				Assert.Equal(ExternalToolPresence.Absent, item.ToolOwned.Observation.Presence);
			}
			finally
			{
				gate.Release();
			}
		}

		[AvaloniaFact]
		public async Task BundledExternalIconsReachCardsBeforeApplicationInstallation()
		{
			using ToolOwnedWindowsEnvironment environment = new ToolOwnedWindowsEnvironment();
			ToolboxToolMarketplace marketplace = new ToolboxToolMarketplace(ExternalCatalogProfileTests.ReadProfile("Deploy.json"),
				NullLogger<ToolboxToolMarketplace>.Instance, () => true);
			IReadOnlyList<MarketplaceTool> tools = await marketplace.GetToolsAsync(CancellationToken.None);
			await using ToolCatalog catalog = CreateExternalCatalog(attributes: _ => throw new FileNotFoundException());
			ApplyAndFlush(catalog, tools.Where(tool => tool.ToolOwnedIntegration?.ReadDescriptor().ExternalInstallation?.SourceName == "External").ToArray());
			IReadOnlyList<IToolCatalogItem> items = ((IToolCatalog)catalog).Items;
			Assert.Equal(9, items.Count);
			foreach (IToolCatalogItem item in items)
			{
				await item.RefreshStatusAsync(CancellationToken.None);
			}
			catalog.UpdateMainThread();
			foreach (IToolCatalogItem item in items)
			{
				Assert.Null(item.Current);
				Assert.Equal(ExternalToolPresence.Absent, item.ToolOwned!.Observation.Presence);
				Assert.NotNull(item.MarketplaceIcon);
				Assert.Equal(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 }, item.MarketplaceIcon.Take(8));
				using ToolsWindowItemViewModel card = new ToolsWindowItemViewModel(item, catalog);
				Assert.NotNull(card.IconImage);
				Assert.True(card.ShowIcon);
				Assert.False(card.ShowInitialsAvatar);
			}
		}

		[Fact]
		public async Task GatewayRuntimeFileVersionDoesNotBecomeApplicationVersion()
		{
			using ToolOwnedWindowsEnvironment environment = new ToolOwnedWindowsEnvironment();
			ToolboxToolMarketplace marketplace = new ToolboxToolMarketplace(ExternalCatalogProfileTests.ReadProfile("Deploy.json"),
				NullLogger<ToolboxToolMarketplace>.Instance, () => true);
			MarketplaceTool tool = Assert.Single(await marketplace.GetToolsAsync(CancellationToken.None), tool => tool.Id.ToString() == "external-epic-ai-gateway");
			bool readRuntimeVersion = false;
			await using ToolCatalog catalog = CreateExternalCatalog(attributes: _ => FileAttributes.Normal, version: _ =>
			{
				readRuntimeVersion = true;
				return "1.3.11";
			});
			ApplyAndFlush(catalog, tool);
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			Assert.Equal(ExternalToolPresence.Unknown, item.ToolOwned!.Observation.Presence);
			Assert.Contains("adapter is unavailable", item.ToolOwned.Observation.Error, StringComparison.Ordinal);
			Assert.Null(item.ObservedVersion);
			Assert.False(readRuntimeVersion);
		}

		[AvaloniaFact]
		public async Task ExternalCategoryFiltersTheSharedCatalogAndLabelsBrowserSetup()
		{
			ToolOwnedToolDescriptor first = CreateExternalDescriptor(present: false);
			first.Id = "external-first";
			first.Name = "External First";
			first.ExternalInstallation!.SourceName = "External";
			ToolOwnedToolDescriptor second = CreateExternalDescriptor(present: false);
			second.Id = "external-second";
			second.Name = "External Second";
			second.ExternalInstallation!.SourceName = "External";
			ToolOwnedToolDescriptor other = CreateExternalDescriptor(present: false);
			other.Id = "other-store";
			other.Name = "Other Store Tool";
			other.ExternalInstallation!.SourceName = "Another Store";
			MarketplaceTool managed = MakeTool(new ToolId("managed"), "Managed Tool", latest: MakeMarketplaceDeployment(), source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde"));
			await using ToolCatalog catalog = CreateExternalCatalog();
			ApplyAndFlush(catalog, ExternalMarketplaceTool(first), ExternalMarketplaceTool(second), ExternalMarketplaceTool(other), managed);
			foreach (IToolCatalogItem item in ((IToolCatalog)catalog).Items)
			{
				await item.RefreshStatusAsync(CancellationToken.None);
			}
			catalog.UpdateMainThread();
			using ToolsWindowViewModel viewModel = new ToolsWindowViewModel(catalog);
			Assert.Single(viewModel.SourceOptions, option => option.Label == "External").IsSelected = true;
			Assert.DoesNotContain(viewModel.SourceOptions, option => option.Label == "Another Store");
			Assert.Equal(new[] { "External First", "External Second", "Other Store Tool" }, viewModel.FilteredItems.Select(item => item.Name));
			Assert.All(viewModel.FilteredItems, card => Assert.Equal("External", card.SourceLabel));
			ToolsWindowItemViewModel otherCard = Assert.Single(viewModel.FilteredItems, card => card.Item.ToolOwned?.SourceName == "Another Store");
			Assert.Equal("Another Store", otherCard.SourceTooltip);
			Assert.True(otherCard.AreActionsEnabled);
			Assert.All(viewModel.FilteredItems.Where(card => card.Item.ToolOwned?.SourceName == "External"), card =>
			{
				Assert.Equal("Open setup", card.StatusText);
				Assert.StartsWith("Open setup with ", card.InstallActionTooltip, StringComparison.Ordinal);
				Assert.True(card.ShowAdd);
				Assert.False(card.CanInstall);
				Assert.False(card.AreActionsEnabled);
				Assert.Equal("External listing actions are temporarily disabled.", card.ActionsDisabledReason);
				Assert.False(card.ShowUpdate);
				Assert.False(card.ShowRemove);
			});
		}
	}
}
