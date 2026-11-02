// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Media.Transformation;
using Avalonia.Threading;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.Artifacts;
using UnrealToolbox.Plugins.GitHubMarketplace;
using UnrealToolbox.Plugins.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Sanity tests for test-pipeline wiring, basic Toolbox converters, and Avalonia UI construction.
	/// The plain xUnit tests cover non-Avalonia behavior. AvaloniaFact tests run under the headless
	/// Avalonia platform and construct representative controls and windows.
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
		public void DesignTimeSettingsWindowIgnoresNavigationSelection()
		{
			SettingsWindow window = new SettingsWindow();
			try
			{
				FANavigationView navigationView = Assert.IsType<FANavigationView>(window.FindControl<FANavigationView>("_navView"));
				FANavigationViewItem aboutItem = Assert.IsType<FANavigationViewItem>(Assert.Single(navigationView.FooterMenuItems));

				navigationView.SelectedItem = aboutItem;

				ContentControl contentHost = Assert.IsType<ContentControl>(window.FindControl<ContentControl>("_contentHost"));
				Assert.Null(contentHost.Content);
			}
			finally
			{
				window.Close();
			}
		}

		[Fact]
		public void BoolToRotateConverterReturnsTransformOperationsForAnimation()
		{
			Assert.IsType<TransformOperations>(BoolToRotateConverter.Instance.Convert(false, typeof(TransformOperations), null, CultureInfo.InvariantCulture));
			Assert.IsType<TransformOperations>(BoolToRotateConverter.Instance.Convert(true, typeof(TransformOperations), null, CultureInfo.InvariantCulture));
		}

		[Theory]
		[InlineData("tool", true)]
		[InlineData("A1+.-", true)]
		[InlineData("", false)]
		[InlineData("1tool", false)]
		[InlineData("a/b", false)]
		[InlineData("\u00e9pic", false)]
		[InlineData("a\u03b2", false)]
		public void UrlSchemeValidationMatchesRfc3986AsciiGrammar(string scheme, bool expected)
		{
			Assert.Equal(expected, App.IsValidUrlScheme(scheme));
		}

		[Fact]
		public void ProtocolRegistrationFailureDoesNotAbortRemainingProtocols()
		{
			List<string> registered = new List<string>();

			App.RegisterProtocolHandlers(new[] { "blocked", "working" }, protocol =>
			{
				if (protocol == "blocked")
				{
					throw new UnauthorizedAccessException("Registry writes are blocked.");
				}
				registered.Add(protocol);
			}, NullLogger.Instance);

			Assert.Equal(new[] { "working" }, registered);
		}

		[Theory]
		[InlineData("artifact.txt")]
		[InlineData("artifact with spaces.txt")]
		public void RevealLaunchSelectsFilesWithoutOpeningThem(string fileName)
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("UnrealToolbox-Reveal-");
			string file = Path.Combine(directory.FullName, fileName);
			File.WriteAllText(file, "test");
			try
			{
				DetachedLaunch windowsFile = App.CreateRevealLaunch(file, isWindows: true, isMacOS: false);
				DetachedLaunch macFile = App.CreateRevealLaunch(file, isWindows: false, isMacOS: true);
				DetachedLaunch linuxFile = App.CreateRevealLaunch(file, isWindows: false, isMacOS: false);

				Assert.Equal("explorer.exe", windowsFile.Executable);
				Assert.Equal(new[] { "/select,", file }, windowsFile.Arguments);
				Assert.Equal("open", macFile.Executable);
				Assert.Equal(new[] { "-R", file }, macFile.Arguments);
				Assert.Equal("xdg-open", linuxFile.Executable);
				Assert.Equal(new[] { directory.FullName }, linuxFile.Arguments);

				Assert.Equal(new[] { directory.FullName }, App.CreateRevealLaunch(directory.FullName, isWindows: true, isMacOS: false).Arguments);
				Assert.Equal(new[] { directory.FullName }, App.CreateRevealLaunch(directory.FullName, isWindows: false, isMacOS: true).Arguments);
				Assert.Equal(new[] { directory.FullName }, App.CreateRevealLaunch(directory.FullName, isWindows: false, isMacOS: false).Arguments);
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[AvaloniaFact]
		public void AboutLogLinkRevealsFileInBrowser()
		{
			NullToolboxPluginHost host = new NullToolboxPluginHost();
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IToolboxPluginHost>(host)
				.BuildServiceProvider();
			AboutPage page = new AboutPage(new SettingsContext(null, services));
			HyperlinkButton logLink = Assert.IsType<HyperlinkButton>(page.FindControl<HyperlinkButton>("_logFileButton"));

			logLink.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));

			Assert.Equal(Program.LogFile.FullName, logLink.Content);
			Assert.Equal(Program.LogFile.FullName, host.RevealedPath);
		}

		[AvaloniaFact]
		public void AboutLogRevealFailureIsShownAndCanBeRetried()
		{
			NullToolboxPluginHost host = new NullToolboxPluginHost { FailReveal = true };
			using ServiceProvider services = new ServiceCollection().AddSingleton<IToolboxPluginHost>(host).BuildServiceProvider();
			AboutPage page = new AboutPage(new SettingsContext(null, services));
			HyperlinkButton logLink = Assert.IsType<HyperlinkButton>(page.FindControl<HyperlinkButton>("_logFileButton"));
			TextBlock error = Assert.IsType<TextBlock>(page.FindControl<TextBlock>("_logFileErrorText"));

			logLink.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));

			Assert.True(error.IsVisible);
			Assert.Equal("The log file could not be shown. Check that the file still exists.", error.Text);
			Assert.Null(host.RevealedPath);
			host.FailReveal = false;

			logLink.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));

			Assert.False(error.IsVisible);
			Assert.Equal(Program.LogFile.FullName, host.RevealedPath);
		}

		[AvaloniaFact]
		public async Task MigratedAvaloniaShellWindowsConstruct()
		{
			JsonConfig<GeneralSettings> generalSettings = new JsonConfig<GeneralSettings>(new FileReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "Smoke", "GeneralSettings.json")));
			JsonConfig<ToolsSettings> toolsSettings = new JsonConfig<ToolsSettings>(new FileReference(Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", "Smoke", "ToolsSettings.json")));
			toolsSettings.Current.ShowInstalledOnly = true;
			await using ServiceProvider services = new ServiceCollection()
				.AddLogging()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
				.AddSingleton<IToolboxPluginHost, NullToolboxPluginHost>()
				.AddSingleton<IToolCatalog, NullToolCatalog>()
				.AddSingleton<IToolLaunchSettingsService>(_ => NullToolLaunchSettingsService.Instance)
				.AddSingleton<IToolExtensionManager>(_ => NullToolExtensionManager.Instance)
				.AddSingleton(generalSettings)
				.AddSingleton(toolsSettings)
				.AddSingleton<IToolboxTelemetry>(_ => new NullToolboxTelemetry("smoke-test"))
				.AddSingleton(sp => new ToolboxTelemetryEventBuilder(sp.GetRequiredService<IToolboxTelemetry>().SessionId, "test", "test"))
				.AddSingleton<IProcessRunner, ProcessRunner>()
				.AddSingleton<ToolsPlugin>()
				.AddSingleton<IToolboxPlugin>(sp => sp.GetRequiredService<ToolsPlugin>())
				.BuildServiceProvider();

			// Window construction forces AvaloniaXamlLoader to resolve the Avalonia 12
			// shell controls used by the windows.
			List<Window> windows = new List<Window>();
			try
			{
				SettingsWindow settingsWindow = new SettingsWindow(services);
				windows.Add(settingsWindow);
				FANavigationView navigationView = Assert.IsType<FANavigationView>(settingsWindow.FindControl<FANavigationView>("_navView"));
				FANavigationViewItem toolsItem = Assert.IsType<FANavigationViewItem>(Assert.Single(navigationView.MenuItems, item => item is FANavigationViewItem { Content: "Tools" }));
				FANavigationViewItem settingsItem = Assert.IsType<FANavigationViewItem>(Assert.Single(navigationView.MenuItems, item => item is FANavigationViewItem { Content: "Settings" }));
				FANavigationViewItem aboutItem = Assert.IsType<FANavigationViewItem>(Assert.Single(navigationView.FooterMenuItems));
				Assert.NotNull(toolsItem.IconSource);
				Assert.NotNull(settingsItem.IconSource);
				Assert.NotNull(aboutItem.IconSource);
				foreach (FAIconSource icon in new[] { toolsItem.IconSource, settingsItem.IconSource, aboutItem.IconSource })
				{
					if (icon is FAPathIconSource pathIcon)
					{
						Assert.Equal(Stretch.None, pathIcon.Stretch);
					}
				}
				Assert.DoesNotContain(navigationView.MenuItems, item => item is FANavigationViewItem { Content: "General" });
				settingsWindow.ShowPage(ToolboxPage.Tools);
				settingsWindow.ShowPage(ToolboxPage.GeneralSettings);
				settingsWindow.ShowPage(ToolboxPage.About);
				settingsWindow.ShowToolsForUgs();

				using GeneralSettingsPage generalSettingsPage = new GeneralSettingsPage(new SettingsContext(settingsWindow, services));
				using ToolsView toolsView = new ToolsView(services);
				GitHubMarketplaceSettingsPage gitHubMarketplaceSettingsPage = new GitHubMarketplaceSettingsPage();
				DownloadOptionsWindow downloadOptionsWindow = new DownloadOptionsWindow();
				windows.Add(downloadOptionsWindow);
				DownloadProgressWindow downloadProgressWindow = new DownloadProgressWindow();
				windows.Add(downloadProgressWindow);

				Assert.NotNull(generalSettingsPage);
				Assert.NotNull(toolsView);
				Assert.True(Assert.IsType<ToolsWindowViewModel>(toolsView.DataContext).ShowInstalledOnly);
				Assert.NotNull(gitHubMarketplaceSettingsPage);
				Assert.NotNull(downloadOptionsWindow);
				Assert.NotNull(downloadProgressWindow);
			}
			finally
			{
				foreach (Window window in windows)
				{
					window.Close();
				}
			}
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

		[AvaloniaFact]
		public async Task ToolboxWindowMarshalsWorkerThreadOperationsToTheUiThread()
		{
			Window window = new Window();
			window.Show();
			App.ToolboxWindow handle = new App.ToolboxWindow(window);
			TaskCompletionSource<bool> closed = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			handle.Closed += () => closed.TrySetResult(Dispatcher.UIThread.CheckAccess());

			await Task.Run(() =>
			{
				handle.Activate();
				handle.Close();
			});

			Assert.True(await closed.Task.WaitAsync(TimeSpan.FromSeconds(5)));
		}

		sealed class NullToolboxPluginHost : IToolboxPluginHost
		{
			public string? RevealedPath { get; private set; }
			public bool FailReveal { get; set; }

			public void UpdateStatus()
			{
			}

			public void OpenToolboxPage(ToolboxPage page)
			{
			}

			public void OpenToolsForUgs()
			{
			}

			public void OpenPluginSettings(Type pluginType)
			{
			}

			public IToolboxWindow ShowWindow(Control content, string title)
				=> new NullToolboxWindow();

			public void RevealInFileBrowser(string path)
			{
				if (FailReveal)
				{
					throw new FileNotFoundException("The fixture log is missing.", path);
				}
				RevealedPath = path;
			}

			public void ExitApplication()
			{
			}
		}

		sealed class NullToolboxWindow : IToolboxWindow
		{
#pragma warning disable CS0067 // Smoke test window never closes.
			public event Action? Closed;
#pragma warning restore CS0067

			public void Activate()
			{
			}

			public void Close()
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

			public Task<ToolCatalogRefreshResult> RequestUpdateAsync(CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				RequestUpdate();
				return Task.FromResult(ToolCatalogRefreshResult.Success);
			}

			public void RequestUpdate()
			{
			}

			public void SetPinned(ToolId id, bool pinned)
			{
			}
		}
	}
}
