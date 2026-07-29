// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Headless.XUnit;
using EpicGames.Horde.Tools;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.DependencyInjection;
using UnrealToolbox.Plugins.Artifacts;
using UnrealToolbox.Plugins.GitHubMarketplace;
using UnrealToolbox.Plugins.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Sanity tests that prove the UnrealToolbox.Tests pipeline is wired correctly.
	/// One plain xUnit fact (no Avalonia required) and one [AvaloniaFact] that asserts the
	/// headless platform is initialized. If either of these regresses, no UI-level assertion
	/// in the rest of the suite is trustworthy.
	/// </summary>
	public class SmokeTests
	{
		[Fact]
		public void PipelineRunsXUnitTests()
		{
			Assert.True(true);
		}

		[AvaloniaFact]
		public void PipelineHeadlessAvaloniaConfigured()
		{
			Assert.NotNull(Application.Current);
		}

		[AvaloniaFact]
		public async Task MigratedAvaloniaShellWindowsConstruct()
		{
			await using ServiceProvider services = new ServiceCollection()
				.AddLogging()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
				.AddSingleton<IToolboxPluginHost, NullToolboxPluginHost>()
				.AddSingleton<IToolCatalog, NullToolCatalog>()
				.AddSingleton<IToolExtensionManager>(_ => NullToolExtensionManager.Instance)
				.AddSingleton<IToolboxTelemetry>(_ => new NullToolboxTelemetry("smoke-test"))
				.AddSingleton(sp => new ToolboxTelemetryEventBuilder(sp.GetRequiredService<IToolboxTelemetry>().SessionId, "test", "test"))
				.AddSingleton<ToolsPlugin>()
				.AddSingleton<IToolboxPlugin>(sp => sp.GetRequiredService<ToolsPlugin>())
				.BuildServiceProvider();

			// Window construction forces AvaloniaXamlLoader to resolve the Avalonia 12
			// shell controls used by the windows.
			SettingsWindow settingsWindow = new SettingsWindow(services);
			settingsWindow.ShowPage(ToolboxPage.Tools);
			settingsWindow.ShowPage(ToolboxPage.GeneralSettings);
			settingsWindow.ShowPage(ToolboxPage.About);
			settingsWindow.ShowToolsForUgs();

			using GeneralSettingsPage generalSettingsPage = new GeneralSettingsPage(new SettingsContext(settingsWindow, services));
			using ToolsView toolsView = new ToolsView(services);
			using MigrationWindow migrationWindow = new MigrationWindow();
			GitHubMarketplaceSettingsPage gitHubMarketplaceSettingsPage = new GitHubMarketplaceSettingsPage();
			DownloadOptionsWindow downloadOptionsWindow = new DownloadOptionsWindow();
			DownloadProgressWindow downloadProgressWindow = new DownloadProgressWindow();

			Assert.NotNull(generalSettingsPage);
			Assert.NotNull(toolsView);
			Assert.NotNull(migrationWindow);
			Assert.NotNull(gitHubMarketplaceSettingsPage);
			Assert.NotNull(downloadOptionsWindow);
			Assert.NotNull(downloadProgressWindow);
		}

		[AvaloniaFact]
		public void FluentAvaloniaPreviewControlsConstruct()
		{
			FAIconSource icon = new FASymbolIconSource { Symbol = FASymbol.Help };
			FANavigationView navigationView = new FANavigationView();
			FANavigationViewItem item = new FANavigationViewItem { Content = "General", IconSource = icon };
			FASymbolIcon symbolIcon = new FASymbolIcon { Symbol = FASymbol.Help };
			FAContentDialog dialog = new FAContentDialog();
			FAProgressRing progressRing = new FAProgressRing();

			navigationView.MenuItems.Add(item);

			Assert.Same(item, navigationView.MenuItems[0]);
			Assert.Equal(FASymbol.Help, symbolIcon.Symbol);
			Assert.Equal(FASymbol.Help, ((FASymbolIconSource)icon).Symbol);
			Assert.NotNull(dialog);
			Assert.NotNull(progressRing);
		}

		sealed class NullHordeClientProvider : IHordeClientProvider
		{
#pragma warning disable CS0067 // Smoke test provider never raises state changes.
			public event Action? OnStateChanged;
			public event Action? OnAccessTokenStateChanged;
#pragma warning restore CS0067

			public void Reset()
			{
			}

			public IHordeClientRef? GetClientRef()
				=> null;
		}

		sealed class NullToolboxPluginHost : IToolboxPluginHost
		{
			public void UpdateStatus()
			{
			}

			public void OpenToolboxPage(ToolboxPage page)
			{
			}

			public void OpenToolsForUgs()
			{
			}

			public void ExitApplication()
			{
			}
		}

		sealed class NullToolCatalog : IToolCatalog
		{
#pragma warning disable CS0067 // Smoke test catalog never raises item changes.
			public event Action? OnItemsChanged;
#pragma warning restore CS0067

			public bool AutoUpdate { get; set; }

			public Task InitialRefreshCompletedTask { get; } = Task.CompletedTask;

			public IReadOnlyList<IToolCatalogItem> Items { get; } = Array.Empty<IToolCatalogItem>();

			public void RequestUpdate()
			{
			}

			public void SetPinned(ToolId id, bool pinned)
			{
			}
		}
	}
}
