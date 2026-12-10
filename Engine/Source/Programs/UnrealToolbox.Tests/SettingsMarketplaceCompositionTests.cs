// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.GitHubMarketplace;
using UnrealToolbox.Plugins.HordeProxy;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class SettingsMarketplaceCompositionTests
	{
		[AvaloniaFact]
		public void FixedMarketplaceSettingsAreComposedBeforeGitHubWithoutNavigationTab()
		{
			TestFixedMarketplacePlugin fixedPlugin = new TestFixedMarketplacePlugin();
			TestGitHubMarketplacePlugin gitHubPlugin = new TestGitHubMarketplacePlugin();
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
				.AddSingleton<IToolboxPlugin>(gitHubPlugin)
				.AddSingleton<IToolboxPlugin>(fixedPlugin)
				.BuildServiceProvider();
			SettingsWindow window = new SettingsWindow(services);

			FANavigationView navigationView = Assert.IsType<FANavigationView>(window.FindControl<FANavigationView>("_navView"));
			Assert.DoesNotContain(navigationView.MenuItems, item => item is FANavigationViewItem { Content: "Test Marketplace" });

			ContentControl contentHost = Assert.IsType<ContentControl>(window.FindControl<ContentControl>("_contentHost"));
			GeneralSettingsPage generalSettingsPage = Assert.IsType<GeneralSettingsPage>(contentHost.Content);
			StackPanel marketplaceSettings = Assert.IsType<StackPanel>(generalSettingsPage.FindControl<StackPanel>("_marketplaceSettings"));
			StackPanel fixedMarketplaceSettings = Assert.IsType<StackPanel>(generalSettingsPage.FindControl<StackPanel>("_fixedMarketplaceSettings"));
			ContentControl gitHubMarketplaceSettings = Assert.IsType<ContentControl>(generalSettingsPage.FindControl<ContentControl>("_gitHubMarketplaceSettings"));

			Assert.True(marketplaceSettings.IsVisible);
			Assert.Same(fixedPlugin.FactoryBorder, Assert.Single(fixedMarketplaceSettings.Children));
			Assert.Same(gitHubPlugin.FactoryBorder, gitHubMarketplaceSettings.Content);
			Assert.True(marketplaceSettings.Children.IndexOf(fixedMarketplaceSettings) < marketplaceSettings.Children.IndexOf(gitHubMarketplaceSettings));
		}

		[Fact]
		public void HordeProxyDoesNotExposeSettingsPage()
		{
			HordeProxyPlugin plugin = (HordeProxyPlugin)RuntimeHelpers.GetUninitializedObject(typeof(HordeProxyPlugin));

			Assert.False(plugin.HasSettingsPage());
		}

		[AvaloniaFact]
		public void GeneralSettingsCheckForToolUpdatesRequestsCatalogRefresh()
		{
			RecordingToolCatalog toolCatalog = new RecordingToolCatalog();
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
				.AddSingleton<IToolCatalog>(toolCatalog)
				.BuildServiceProvider();
			using GeneralSettingsPage page = new GeneralSettingsPage(new SettingsContext(null, services));

			Button button = Assert.IsType<Button>(page.FindControl<Button>("_checkForToolUpdatesButton"));
			Assert.NotNull(button.Command);
			button.Command.Execute(null);

			Assert.Equal(1, toolCatalog.RequestUpdateCount);
			GeneralSettingsViewModel viewModel = Assert.IsType<GeneralSettingsViewModel>(page.DataContext);
			Assert.Equal("Tool versions refreshed.", viewModel.ToolUpdateStatus);
			Assert.False(viewModel.HasToolUpdateError);
			Assert.False(toolCatalog.AutoUpdate);
		}

		[AvaloniaTheory]
		[InlineData(ToolCatalogRefreshResult.Success, false, "Tool versions refreshed.")]
		[InlineData(ToolCatalogRefreshResult.AuthenticationRequired, true, "Authentication required.")]
		[InlineData(ToolCatalogRefreshResult.Failed, true, "Unable to refresh all tool sources.")]
		[InlineData(ToolCatalogRefreshResult.Unavailable, true, "No tool sources are available")]
		public async Task ManualCheckShowsProgressAndOutcomeWithoutEnablingAutoUpdate(ToolCatalogRefreshResult result, bool hasError, string expectedMessage)
		{
			TaskCompletionSource<ToolCatalogRefreshResult> completion = new TaskCompletionSource<ToolCatalogRefreshResult>(TaskCreationOptions.RunContinuationsAsynchronously);
			RecordingToolCatalog toolCatalog = new RecordingToolCatalog { RefreshTask = completion.Task };
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
				.AddSingleton<IToolCatalog>(toolCatalog)
				.BuildServiceProvider();
			using GeneralSettingsPage page = new GeneralSettingsPage(new SettingsContext(null, services));
			GeneralSettingsViewModel viewModel = Assert.IsType<GeneralSettingsViewModel>(page.DataContext);
			Button button = Assert.IsType<Button>(page.FindControl<Button>("_checkForToolUpdatesButton"));
			TextBlock status = Assert.IsType<TextBlock>(page.FindControl<TextBlock>("_toolUpdateStatusText"));
			FAProgressRing progressRing = Assert.IsType<FAProgressRing>(page.FindControl<FAProgressRing>("_toolUpdateProgressRing"));
			Assert.False(progressRing.IsVisible);

			Task check = viewModel.CheckForToolUpdatesAsync();
			Assert.True(viewModel.IsCheckingForToolUpdates);
			Assert.True(progressRing.IsVisible);
			Assert.False(button.IsEnabled);
			Assert.True(status.IsVisible);
			Assert.Equal("Checking for tool updates...", status.Text);
			await viewModel.CheckForToolUpdatesAsync();
			Assert.Equal(1, toolCatalog.RequestUpdateCount);

			completion.SetResult(result);
			await check.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.False(viewModel.IsCheckingForToolUpdates);
			Assert.False(progressRing.IsVisible);
			Assert.True(button.IsEnabled);
			Assert.Equal(hasError, viewModel.HasToolUpdateError);
			Assert.Equal(hasError, status.Classes.Contains("error"));
			Assert.StartsWith(expectedMessage, status.Text);
			Assert.False(toolCatalog.AutoUpdate);
		}

		[AvaloniaTheory]
		[InlineData(ToolCatalogRefreshResult.Failed)]
		[InlineData(ToolCatalogRefreshResult.AuthenticationRequired)]
		public async Task ManualCheckShowsSourceRecoveryGuidanceAndClearsItOnSuccess(ToolCatalogRefreshResult result)
		{
			const string recoveryMessage = "Package verification was interrupted. Contact Toolbox support with the logs.";
			RecordingToolCatalog toolCatalog = new RecordingToolCatalog
			{
				RefreshTask = Task.FromResult(result),
				RefreshError = recoveryMessage,
			};
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
				.AddSingleton<IToolCatalog>(toolCatalog)
				.BuildServiceProvider();
			using GeneralSettingsPage page = new GeneralSettingsPage(new SettingsContext(null, services));
			GeneralSettingsViewModel viewModel = Assert.IsType<GeneralSettingsViewModel>(page.DataContext);
			TextBlock status = Assert.IsType<TextBlock>(page.FindControl<TextBlock>("_toolUpdateStatusText"));

			await viewModel.CheckForToolUpdatesAsync();
			Assert.True(viewModel.HasToolUpdateError);
			Assert.Contains(recoveryMessage, status.Text);
			if (result == ToolCatalogRefreshResult.AuthenticationRequired)
			{
				Assert.Contains("Authentication required.", status.Text);
			}

			toolCatalog.RefreshTask = Task.FromResult(ToolCatalogRefreshResult.Success);
			await viewModel.CheckForToolUpdatesAsync();
			Assert.False(viewModel.HasToolUpdateError);
			Assert.Equal("Tool versions refreshed.", status.Text);
			Assert.False(toolCatalog.AutoUpdate);
		}

		[AvaloniaFact]
		public async Task ClosingSettingsCancelsOnlyItsManualCheckWait()
		{
			TaskCompletionSource<ToolCatalogRefreshResult> completion = new TaskCompletionSource<ToolCatalogRefreshResult>(TaskCreationOptions.RunContinuationsAsynchronously);
			RecordingToolCatalog toolCatalog = new RecordingToolCatalog { RefreshTask = completion.Task };
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
				.AddSingleton<IToolCatalog>(toolCatalog)
				.BuildServiceProvider();
			using GeneralSettingsPage page = new GeneralSettingsPage(new SettingsContext(null, services));
			GeneralSettingsViewModel viewModel = Assert.IsType<GeneralSettingsViewModel>(page.DataContext);
			FAProgressRing progressRing = Assert.IsType<FAProgressRing>(page.FindControl<FAProgressRing>("_toolUpdateProgressRing"));

			Task check = viewModel.CheckForToolUpdatesAsync();
			Assert.True(progressRing.IsVisible);
			page.Dispose();
			await check.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.True(toolCatalog.RefreshCancellationToken.IsCancellationRequested);
			Assert.False(completion.Task.IsCompleted);
			Assert.False(viewModel.IsCheckingForToolUpdates);
			Assert.False(progressRing.IsVisible);
		}

		[AvaloniaFact]
		public async Task FailedManualCheckCanBeRetriedAndClearsItsError()
		{
			RecordingToolCatalog toolCatalog = new RecordingToolCatalog { RefreshTask = Task.FromException<ToolCatalogRefreshResult>(new InvalidOperationException("Test failure")) };
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
				.AddSingleton<IToolCatalog>(toolCatalog)
				.BuildServiceProvider();
			using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null, services));

			await viewModel.CheckForToolUpdatesAsync();
			Assert.True(viewModel.HasToolUpdateError);
			Assert.Contains("View the log in About", viewModel.ToolUpdateStatus);
			Assert.False(viewModel.IsCheckingForToolUpdates);
			toolCatalog.RefreshTask = Task.FromResult(ToolCatalogRefreshResult.Success);
			await viewModel.CheckForToolUpdatesAsync();
			Assert.False(viewModel.HasToolUpdateError);
			Assert.Equal("Tool versions refreshed.", viewModel.ToolUpdateStatus);
			Assert.Equal(2, toolCatalog.RequestUpdateCount);
		}

		[AvaloniaFact]
		public async Task GitHubMarketplaceSettingsAreComposedIntoGeneralSettingsOnlyWhenPluginIsRegistered()
		{
			TestGitHubMarketplacePlugin plugin = new TestGitHubMarketplacePlugin();

			await using (ServiceProvider enabledServices = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
				.AddSingleton<IToolboxPlugin>(plugin)
				.BuildServiceProvider())
			{
				Assert.False(plugin.HasSettingsPage());

				SettingsWindow enabledWindow = new SettingsWindow(enabledServices);
				FANavigationView enabledNavigationView = Assert.IsType<FANavigationView>(enabledWindow.FindControl<FANavigationView>("_navView"));
				Assert.DoesNotContain(enabledNavigationView.MenuItems, item => item is FANavigationViewItem { Content: "GitHub Marketplaces" });

				ContentControl enabledContentHost = Assert.IsType<ContentControl>(enabledWindow.FindControl<ContentControl>("_contentHost"));
				GeneralSettingsPage enabledGeneralSettingsPage = Assert.IsType<GeneralSettingsPage>(enabledContentHost.Content);
				ContentControl enabledMarketplaceSettings = Assert.IsType<ContentControl>(enabledGeneralSettingsPage.FindControl<ContentControl>("_gitHubMarketplaceSettings"));
				Assert.True(enabledMarketplaceSettings.IsVisible);
				Assert.Same(plugin.FactoryBorder, enabledMarketplaceSettings.Content);
			}

			await using (ServiceProvider disabledServices = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
				.BuildServiceProvider())
			{
				SettingsWindow disabledWindow = new SettingsWindow(disabledServices);
				ContentControl disabledContentHost = Assert.IsType<ContentControl>(disabledWindow.FindControl<ContentControl>("_contentHost"));
				GeneralSettingsPage disabledGeneralSettingsPage = Assert.IsType<GeneralSettingsPage>(disabledContentHost.Content);
				ContentControl disabledMarketplaceSettings = Assert.IsType<ContentControl>(disabledGeneralSettingsPage.FindControl<ContentControl>("_gitHubMarketplaceSettings"));
				Assert.False(disabledMarketplaceSettings.IsVisible);
				Assert.Null(disabledMarketplaceSettings.Content);
			}
		}

		[AvaloniaFact]
		public void OpeningGeneralStartsAnAccessCheckForConfiguredGitHubMarketplace()
		{
			DirectoryReference temporaryDataDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "SettingsMarketplaceComposition", Guid.NewGuid().ToString("N")));
			DirectoryReference.CreateDirectory(temporaryDataDir);

			try
			{
				FileReference tokenStoreFile = FileReference.Combine(temporaryDataDir, "GitHubTokens.dat");
				FileReference marketplaceConfigFile = FileReference.Combine(temporaryDataDir, "GitHubMarketplace.json");
				GitHubTokenStore tokenStore = new GitHubTokenStore(tokenStoreFile, NullLogger<GitHubTokenStore>.Instance);
				if (OperatingSystem.IsWindows())
				{
					tokenStore.SaveToken(GitHubTokenResolver.GetHostname(null), "stored-test-token");
				}
				GitHubTokenResolver tokenResolver = new GitHubTokenResolver(tokenStore, NullLogger<GitHubTokenResolver>.Instance);
				RecordingGitHubToolMarketplace marketplace = new RecordingGitHubToolMarketplace(tokenResolver, marketplaceConfigFile, NullLogger<GitHubToolMarketplace>.Instance);
				GitHubMarketplaceSettings settings = new GitHubMarketplaceSettings();
				settings.Marketplaces.Add(new GitHubMarketplaceEntry { Name = "Configured", IndexRepo = "invalid-repository" });
				marketplace.UpdateSettings(settings);

				GitHubMarketplacePlugin plugin = new GitHubMarketplacePlugin(marketplace, tokenStore, new GitHubMarketplaceDeploySettings());
				using ServiceProvider services = new ServiceCollection()
					.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
					.AddSingleton<IToolboxPlugin>(plugin)
					.BuildServiceProvider();
				using GeneralSettingsPage generalSettingsPage = new GeneralSettingsPage(new SettingsContext(null, services));

				ContentControl marketplaceSettingsHost = Assert.IsType<ContentControl>(generalSettingsPage.FindControl<ContentControl>("_gitHubMarketplaceSettings"));
				GitHubMarketplaceSettingsPage marketplaceSettingsPage = Assert.IsType<GitHubMarketplaceSettingsPage>(marketplaceSettingsHost.Content);
				GitHubMarketplaceSettingsViewModel viewModel = Assert.IsType<GitHubMarketplaceSettingsViewModel>(marketplaceSettingsPage.DataContext);
				GitHubMarketplaceEntryViewModel marketplaceEntry = Assert.Single(viewModel.Marketplaces);

				Assert.Equal(1, marketplace.CheckAccessCallCount);
				Assert.False(marketplace.LastAccessCheckWasInteractive);
				if (OperatingSystem.IsWindows())
				{
					Assert.Equal("Authenticated", marketplaceEntry.AuthStatus);
					Assert.True(marketplaceEntry.IsAuthenticated);
				}
				Assert.Equal("Connected", marketplaceEntry.AccessStatus);
				Assert.True(marketplaceEntry.AccessOk);
				Assert.False(marketplaceEntry.IsAccessNeutral);
				Assert.False(marketplaceEntry.IsAccessError);

				marketplaceEntry.UpdateFrom(new GitHubMarketplaceEntry { Name = "Updated", IndexRepo = "updated/repository" });

				Assert.Equal("Checking...", marketplaceEntry.AccessStatus);
				Assert.True(marketplaceEntry.IsAccessNeutral);
				Assert.False(marketplaceEntry.AccessOk);
				Assert.False(marketplaceEntry.IsAccessError);
			}
			finally
			{
				if (DirectoryReference.Exists(temporaryDataDir))
				{
					Directory.Delete(temporaryDataDir.FullName, recursive: true);
				}
			}
		}

		[Fact]
		public async Task MarketplaceAccessFailureSetsErrorStatus()
		{
			DirectoryReference temporaryDataDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "SettingsMarketplaceComposition", Guid.NewGuid().ToString("N")));
			DirectoryReference.CreateDirectory(temporaryDataDir);

			try
			{
				FileReference tokenStoreFile = FileReference.Combine(temporaryDataDir, "GitHubTokens.dat");
				FileReference marketplaceConfigFile = FileReference.Combine(temporaryDataDir, "GitHubMarketplace.json");
				GitHubTokenStore tokenStore = new GitHubTokenStore(tokenStoreFile, NullLogger<GitHubTokenStore>.Instance);
				GitHubTokenResolver tokenResolver = new GitHubTokenResolver(tokenStore, NullLogger<GitHubTokenResolver>.Instance);
				ThrowingGitHubToolMarketplace marketplace = new ThrowingGitHubToolMarketplace(tokenResolver, marketplaceConfigFile, NullLogger<GitHubToolMarketplace>.Instance);
				GitHubMarketplacePlugin plugin = new GitHubMarketplacePlugin(marketplace, tokenStore, new GitHubMarketplaceDeploySettings());
				GitHubMarketplaceSettingsViewModel parent = new GitHubMarketplaceSettingsViewModel(SettingsContext.Default, plugin);
				GitHubMarketplaceEntryViewModel marketplaceEntry = new GitHubMarketplaceEntryViewModel(parent, new GitHubMarketplaceEntry { Name = "Configured", IndexRepo = "owner/repo" });

				await marketplaceEntry.CheckAccessAsync(allowInteractive: false);

				Assert.Equal("Access check failed.", marketplaceEntry.AccessStatus);
				Assert.False(marketplaceEntry.AccessOk);
				Assert.False(marketplaceEntry.IsAccessNeutral);
				Assert.True(marketplaceEntry.IsAccessError);
			}
			finally
			{
				if (DirectoryReference.Exists(temporaryDataDir))
				{
					Directory.Delete(temporaryDataDir.FullName, recursive: true);
				}
			}
		}

		[Fact]
		public async Task StaleAccessCheckDoesNotOverwriteNewerCheckStatus()
		{
			DirectoryReference temporaryDataDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "SettingsMarketplaceComposition", Guid.NewGuid().ToString("N")));
			DirectoryReference.CreateDirectory(temporaryDataDir);

			try
			{
				FileReference tokenStoreFile = FileReference.Combine(temporaryDataDir, "GitHubTokens.dat");
				FileReference marketplaceConfigFile = FileReference.Combine(temporaryDataDir, "GitHubMarketplace.json");
				GitHubTokenStore tokenStore = new GitHubTokenStore(tokenStoreFile, NullLogger<GitHubTokenStore>.Instance);
				GitHubTokenResolver tokenResolver = new GitHubTokenResolver(tokenStore, NullLogger<GitHubTokenResolver>.Instance);
				DeferredGitHubToolMarketplace marketplace = new DeferredGitHubToolMarketplace(tokenResolver, marketplaceConfigFile, NullLogger<GitHubToolMarketplace>.Instance);
				GitHubMarketplacePlugin plugin = new GitHubMarketplacePlugin(marketplace, tokenStore, new GitHubMarketplaceDeploySettings());
				GitHubMarketplaceSettingsViewModel parent = new GitHubMarketplaceSettingsViewModel(SettingsContext.Default, plugin);
				GitHubMarketplaceEntryViewModel marketplaceEntry = new GitHubMarketplaceEntryViewModel(parent, new GitHubMarketplaceEntry { Name = "Configured", IndexRepo = "owner/repo" });

				Task firstAccessCheck = marketplaceEntry.CheckAccessAsync(allowInteractive: false);
				Task secondAccessCheck = marketplaceEntry.CheckAccessAsync(allowInteractive: true);

				Assert.Equal(2, marketplace.CheckAccessCallCount);

				marketplace.CompleteAccessCheck(1, null);
				await secondAccessCheck;

				marketplace.CompleteAccessCheck(0, GitHubToolMarketplace.NotAuthenticatedError);
				await firstAccessCheck;

				Assert.Equal("Connected", marketplaceEntry.AccessStatus);
				Assert.True(marketplaceEntry.AccessOk);
				Assert.False(marketplaceEntry.IsAccessNeutral);
				Assert.False(marketplaceEntry.IsAccessError);
			}
			finally
			{
				if (DirectoryReference.Exists(temporaryDataDir))
				{
					Directory.Delete(temporaryDataDir.FullName, recursive: true);
				}
			}
		}

		[Fact]
		public async Task CancelledBackgroundAccessCheckRestoresNotCheckedStatus()
		{
			DirectoryReference temporaryDataDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "SettingsMarketplaceComposition", Guid.NewGuid().ToString("N")));
			DirectoryReference.CreateDirectory(temporaryDataDir);

			try
			{
				FileReference tokenStoreFile = FileReference.Combine(temporaryDataDir, "GitHubTokens.dat");
				FileReference marketplaceConfigFile = FileReference.Combine(temporaryDataDir, "GitHubMarketplace.json");
				GitHubTokenStore tokenStore = new GitHubTokenStore(tokenStoreFile, NullLogger<GitHubTokenStore>.Instance);
				GitHubTokenResolver tokenResolver = new GitHubTokenResolver(tokenStore, NullLogger<GitHubTokenResolver>.Instance);
				DeferredGitHubToolMarketplace marketplace = new DeferredGitHubToolMarketplace(tokenResolver, marketplaceConfigFile, NullLogger<GitHubToolMarketplace>.Instance);
				GitHubMarketplaceSettings settings = new GitHubMarketplaceSettings();
				settings.Marketplaces.Add(new GitHubMarketplaceEntry { Name = "Configured", IndexRepo = "owner/repo" });
				marketplace.UpdateSettings(settings);
				GitHubMarketplacePlugin plugin = new GitHubMarketplacePlugin(marketplace, tokenStore, new GitHubMarketplaceDeploySettings());
				GitHubMarketplaceSettingsViewModel parent = new GitHubMarketplaceSettingsViewModel(SettingsContext.Default, plugin);
				GitHubMarketplaceEntryViewModel marketplaceEntry = Assert.Single(parent.Marketplaces);
				TaskCompletionSource<bool> notChecked = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);

				marketplaceEntry.PropertyChanged += OnEntryPropertyChanged;
				try
				{
					Assert.Equal(1, marketplace.CheckAccessCallCount);

					marketplace.CancelAccessCheck(0);
					await notChecked.Task.WaitAsync(TimeSpan.FromSeconds(5));

					Assert.Equal("Not checked", marketplaceEntry.AccessStatus);
					Assert.False(marketplaceEntry.AccessOk);
					Assert.True(marketplaceEntry.IsAccessNeutral);
					Assert.False(marketplaceEntry.IsAccessError);
				}
				finally
				{
					marketplaceEntry.PropertyChanged -= OnEntryPropertyChanged;
				}

				void OnEntryPropertyChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs args)
				{
					if (args.PropertyName == nameof(GitHubMarketplaceEntryViewModel.AccessStatus) && marketplaceEntry.AccessStatus == "Not checked")
					{
						notChecked.TrySetResult(true);
					}
				}
			}
			finally
			{
				if (DirectoryReference.Exists(temporaryDataDir))
				{
					Directory.Delete(temporaryDataDir.FullName, recursive: true);
				}
			}
		}

		sealed class TestGitHubMarketplacePlugin : GitHubMarketplacePlugin
		{
			public Border FactoryBorder { get; } = new Border();

			public TestGitHubMarketplacePlugin()
				: base(null!, null!, null!)
			{
			}

			public override Control CreateSettingsPage(SettingsContext context)
				=> FactoryBorder;
		}

		sealed class TestFixedMarketplacePlugin : ToolboxPluginBase, IFixedMarketplaceSettingsProvider
		{
			public Border FactoryBorder { get; } = new Border();

			public override string Name => "Test Marketplace";

			public Control CreateMarketplaceSettings(SettingsContext context)
				=> FactoryBorder;
		}

		sealed class RecordingGitHubToolMarketplace : GitHubToolMarketplace
		{
			public int CheckAccessCallCount { get; private set; }
			public bool LastAccessCheckWasInteractive { get; private set; }

			public RecordingGitHubToolMarketplace(GitHubTokenResolver tokenResolver, FileReference configFile, ILogger<GitHubToolMarketplace> logger)
				: base(tokenResolver, configFile, logger)
			{
			}

			public override Task<string?> CheckAccessAsync(string? serverUrl, string indexRepo, bool allowInteractive)
			{
				CheckAccessCallCount++;
				LastAccessCheckWasInteractive = allowInteractive;
				return Task.FromResult<string?>(null);
			}
		}

		sealed class ThrowingGitHubToolMarketplace : GitHubToolMarketplace
		{
			public ThrowingGitHubToolMarketplace(GitHubTokenResolver tokenResolver, FileReference configFile, ILogger<GitHubToolMarketplace> logger)
				: base(tokenResolver, configFile, logger)
			{
			}

			public override Task<string?> CheckAccessAsync(string? serverUrl, string indexRepo, bool allowInteractive)
				=> Task.FromException<string?>(new InvalidOperationException("Simulated access failure."));
		}

		sealed class DeferredGitHubToolMarketplace : GitHubToolMarketplace
		{
			readonly TaskCompletionSource<string?>[] _accessCheckCompletions =
			{
				new TaskCompletionSource<string?>(TaskCreationOptions.RunContinuationsAsynchronously),
				new TaskCompletionSource<string?>(TaskCreationOptions.RunContinuationsAsynchronously)
			};

			public int CheckAccessCallCount { get; private set; }

			public DeferredGitHubToolMarketplace(GitHubTokenResolver tokenResolver, FileReference configFile, ILogger<GitHubToolMarketplace> logger)
				: base(tokenResolver, configFile, logger)
			{
			}

			public override Task<string?> CheckAccessAsync(string? serverUrl, string indexRepo, bool allowInteractive)
			{
				return _accessCheckCompletions[CheckAccessCallCount++].Task;
			}

			public void CompleteAccessCheck(int callIndex, string? error)
			{
				_accessCheckCompletions[callIndex].SetResult(error);
			}

			public void CancelAccessCheck(int callIndex)
			{
				_accessCheckCompletions[callIndex].SetCanceled();
			}
		}

		sealed class RecordingToolCatalog : IToolCatalog
		{
			public int RequestUpdateCount { get; private set; }
			public Task<ToolCatalogRefreshResult> RefreshTask { get; set; } = Task.FromResult(ToolCatalogRefreshResult.Success);
			public string? RefreshError { get; set; }
			public CancellationToken RefreshCancellationToken { get; private set; }

			public Task<ToolCatalogRefreshResult> RequestUpdateAsync(CancellationToken cancellationToken)
			{
				RequestUpdate();
				RefreshCancellationToken = cancellationToken;
				return RefreshTask.WaitAsync(cancellationToken);
			}

			public bool AutoUpdate { get; set; }

			public Task InitialRefreshCompletedTask => Task.CompletedTask;

			public IReadOnlyList<IToolCatalogItem> Items => Array.Empty<IToolCatalogItem>();

#pragma warning disable CS0067 // The settings test does not observe catalog item changes.
			public event Action? OnItemsChanged;
#pragma warning restore CS0067

			public void RequestUpdate()
			{
				RequestUpdateCount++;
			}

			public void SetPinned(ToolId id, bool pinned)
			{
			}
		}

	}
}
