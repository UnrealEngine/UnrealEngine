// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Headless;
using Avalonia.Headless.XUnit;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using EpicGames.Core;
using FluentAvalonia.Styling;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public sealed class PreReleaseTests : IDisposable
	{
		readonly string _directory = Path.Combine(Path.GetTempPath(), "ToolboxPreReleaseTests", Guid.NewGuid().ToString("N"));

		public void Dispose()
		{
			if (Directory.Exists(_directory))
			{
				Directory.Delete(_directory, recursive: true);
			}
		}

		PreReleaseViewModel CreateViewModel(string channel, string toolId = "unreal-toolbox", PreReleaseDeploySettings? deploySettings = null)
		{
			return new PreReleaseViewModel(new SelfUpdateDeploySettings { ToolId = toolId },
				new TelemetryDeploySettings { Enabled = false, BuildChannel = channel },
				new FileReference(Path.Combine(_directory, "PreRelease.json")),
				NullLogger<PreReleaseViewModel>.Instance, deploySettings);
		}

		[Theory]
		[InlineData("{}")]
		[InlineData("{\"preRelease\":null}")]
		[InlineData("{\"preRelease\":{}}")]
		[InlineData("{\"preRelease\":{\"sourceNote\":null,\"supportUrl\":null,\"releaseGuidance\":null}}")]
		public void ExistingDeploymentsUseNeutralGuidance(string json)
		{
			DeploySettings settings = Assert.IsType<DeploySettings>(JsonSerializer.Deserialize<DeploySettings>(json,
				new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase }));
			PreReleaseViewModel viewModel = CreateViewModel("pre-release", deploySettings: settings.PreRelease);
			Assert.False(viewModel.HasSourceNote);
			Assert.False(viewModel.HasSupportLink);
			Assert.Null(viewModel.SupportUri);
			Assert.Contains("team that provided Toolbox", viewModel.ReleaseGuidance, StringComparison.Ordinal);
		}

		[Theory]
		[InlineData("")]
		[InlineData(" ")]
		[InlineData("not a support URL")]
		[InlineData("relative/support")]
		[InlineData("/toolbox/support")]
		[InlineData("C:\\toolbox\\support")]
		[InlineData("file:///toolbox/support")]
		[InlineData("ms-settings:about")]
		[InlineData("toolbox://support")]
		[InlineData("javascript:alert(1)")]
		[InlineData("mailto:")]
		[InlineData("mailto:?subject=Toolbox")]
		[InlineData("mailto:/toolbox/support")]
		public void MissingOrInvalidSupportLinksUseContactGuidance(string supportUrl)
		{
			PreReleaseViewModel viewModel = CreateViewModel("pre-release", deploySettings: new PreReleaseDeploySettings { SupportUrl = supportUrl });
			Assert.False(viewModel.HasSupportLink);
			Assert.Null(viewModel.SupportUri);
			Assert.Contains("team that provided Toolbox", viewModel.ReleaseGuidance, StringComparison.Ordinal);
		}

		[Theory]
		[InlineData("http://support.example.com/toolbox")]
		[InlineData("https://support.example.com/toolbox")]
		[InlineData("mailto:support@example.com?subject=Toolbox")]
		public void WebAndEmailSupportDestinationsAreAvailable(string supportUrl)
		{
			PreReleaseViewModel viewModel = CreateViewModel("pre-release", deploySettings: new PreReleaseDeploySettings { SupportUrl = supportUrl });
			Assert.True(viewModel.HasSupportLink);
			Assert.Equal(new Uri(supportUrl), viewModel.SupportUri);
		}

		[Fact]
		public void DeploymentConfiguresItsOwnSupportAndReleaseInstructions()
		{
			const string json = """
				{"preRelease":{"sourceNote":"Preview tools come from the studio feed.",
				"supportUrl":"https://support.example.com/toolbox",
				"releaseGuidance":"Install the Release package from the studio software portal."}}
				""";
			DeploySettings settings = Assert.IsType<DeploySettings>(JsonSerializer.Deserialize<DeploySettings>(json,
				new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase }));
			PreReleaseViewModel viewModel = CreateViewModel("pre-release", deploySettings: settings.PreRelease);
			Assert.True(viewModel.HasSourceNote);
			Assert.Equal("Preview tools come from the studio feed.", viewModel.SourceNote);
			Assert.True(viewModel.HasSupportLink);
			Assert.Equal(new Uri("https://support.example.com/toolbox"), viewModel.SupportUri);
			Assert.Equal("Install the Release package from the studio software portal.", viewModel.ReleaseGuidance);
		}

		[Theory]
		[InlineData("Deploy.json")]
		[InlineData("Deploy.Mac.json")]
		public void PublicProfilesUseNeutralPreReleaseGuidance(string fileName)
		{
			FileInfo? profile = FindProfile("Engine", "Source", "Programs", "UnrealToolbox", fileName);
			Assert.NotNull(profile);
			JsonConfig<DeploySettings> config = new JsonConfig<DeploySettings>(new FileReference(profile.FullName));
			Assert.True(config.LoadSettings(throwOnError: true));
			PreReleaseViewModel viewModel = CreateViewModel("pre-release", deploySettings: config.Current.PreRelease);
			Assert.False(viewModel.HasSourceNote);
			Assert.False(viewModel.HasSupportLink);
		}

		static FileInfo? FindProfile(params string[] pathParts)
		{
			DirectoryInfo? directory = new DirectoryInfo(AppContext.BaseDirectory);
			while (directory != null)
			{
				string candidate = Path.Combine(directory.FullName, Path.Combine(pathParts));
				if (File.Exists(candidate))
				{
					return new FileInfo(candidate);
				}
				directory = directory.Parent;
			}
			return null;
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void IntroductionUsesTheDeploymentSupportDestination(bool configured)
		{
			PreReleaseDeploySettings? deploySettings = configured ? new PreReleaseDeploySettings
			{
				SourceNote = "Preview tools come from the studio feed.",
				SupportUrl = "https://support.example.com/toolbox",
				ReleaseGuidance = "Install the Release package from the studio software portal."
			} : null;
			PreReleaseViewModel viewModel = CreateViewModel("pre-release", deploySettings: deploySettings);
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>().AddSingleton(viewModel).BuildServiceProvider();
			Application application = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			application.Styles.Add(theme);
			SettingsWindow? window = null;
			try
			{
				window = new SettingsWindow(services);
				window.Show();
				window.UpdateLayout();
				Dispatcher.UIThread.RunJobs();
				Button badge = Assert.IsType<Button>(window.FindControl<Button>("_preReleaseBadge"));
				Flyout flyout = Assert.IsType<Flyout>(badge.Flyout);
				Assert.True(flyout.IsOpen);
				StackPanel explanation = Assert.IsType<StackPanel>(flyout.Content);
				HyperlinkButton support = Assert.Single(explanation.Children.OfType<HyperlinkButton>());
				Assert.Equal(configured, support.IsVisible);
				TextBlock sourceNote = Assert.Single(explanation.Children.OfType<TextBlock>(), text => ReferenceEquals(text.DataContext, viewModel) && text.Text == viewModel.SourceNote);
				Assert.Equal(configured, sourceNote.IsVisible);
				Assert.Equal(viewModel.SupportUri, support.NavigateUri);
				TextBlock contact = Assert.Single(explanation.Children.OfType<TextBlock>(), text => text.Text?.StartsWith("For help", StringComparison.Ordinal) == true);
				Assert.Equal(!configured, contact.IsVisible);
				Expander release = Assert.Single(explanation.Children.OfType<Expander>());
				release.IsExpanded = true;
				window.UpdateLayout();
				Dispatcher.UIThread.RunJobs();
				StackPanel guidance = Assert.IsType<StackPanel>(release.Content);
				Assert.Contains(guidance.Children.OfType<TextBlock>(), text => text.Text == viewModel.ReleaseGuidance);
				Assert.DoesNotContain(explanation.Children.OfType<TextBlock>().Where(text => text.IsVisible), text => text.Text?.Contains("Roost", StringComparison.Ordinal) == true);
			}
			finally
			{
				window?.Close();
				Dispatcher.UIThread.RunJobs();
				application.Styles.Remove(theme);
			}
		}

		[Theory]
		[InlineData("pre-release", "unreal-toolbox-prerelease", true)]
		[InlineData("PRE-RELEASE", "unreal-toolbox", true)]
		[InlineData("", "unreal-toolbox-prerelease", true)]
		[InlineData("", "unreal-toolbox-prerelease-mac", true)]
		[InlineData("release", "unreal-toolbox", false)]
		[InlineData("dev", "unreal-toolbox", false)]
		[InlineData("", "unreal-toolbox", false)]
		public void RunningDeploymentIdentifiesPreReleaseWithoutTelemetry(string channel, string toolId, bool expected)
		{
			PreReleaseViewModel viewModel = CreateViewModel(channel, toolId);
			Assert.Equal(expected, viewModel.IsPreRelease);
			Assert.Equal(expected, viewModel.ShouldShowIntroduction);
			Assert.Equal(expected ? "Unreal Toolbox (Pre-Release)" : "Unreal Toolbox", viewModel.WindowTitle);
			Assert.Equal(expected ? "Journey (Pre-Release)" : "Journey", viewModel.GetWindowTitle("Journey"));
		}

		[Theory]
		[InlineData("pre-release", "unreal-toolbox")]
		[InlineData("", "unreal-toolbox-prerelease-mac")]
		public void IntroductionIsSavedAcrossRestartsAndShownAgainAfterReturningFromRelease(string channel, string toolId)
		{
			PreReleaseViewModel first = CreateViewModel(channel, toolId);
			first.MarkIntroductionShown();
			Assert.False(first.ShouldShowIntroduction);
			Assert.False(CreateViewModel(channel, toolId).ShouldShowIntroduction);
			CreateViewModel("dev");
			Assert.False(CreateViewModel(channel, toolId).ShouldShowIntroduction);
			CreateViewModel("release");
			Assert.True(CreateViewModel(channel, toolId).ShouldShowIntroduction);
			CreateViewModel(channel, toolId).MarkIntroductionShown();
			CreateViewModel("");
			Assert.True(CreateViewModel(channel, toolId).ShouldShowIntroduction);
		}

		[Fact]
		public void InvalidSavedSettingsAreBackedUpAndDismissalSurvivesRestart()
		{
			Directory.CreateDirectory(_directory);
			string file = Path.Combine(_directory, "PreRelease.json");
			File.WriteAllText(file, "invalid settings");
			PreReleaseViewModel viewModel = CreateViewModel("pre-release");
			Assert.True(viewModel.ShouldShowIntroduction);
			string backup = Assert.Single(Directory.GetFiles(_directory, "PreRelease.json.corrupt-*"));
			Assert.Equal("invalid settings", File.ReadAllText(backup));
			viewModel.MarkIntroductionShown();
			Assert.False(viewModel.ShouldShowIntroduction);
			Assert.False(CreateViewModel("pre-release").ShouldShowIntroduction);
			JsonConfig<PreReleaseSettings> settings = new JsonConfig<PreReleaseSettings>(new FileReference(file));
			Assert.True(settings.LoadSettings(throwOnError: true));
			Assert.True(settings.Current.IntroductionShown);
		}

		[Fact]
		public void FailedRecoveryPreservesInvalidSettingsAndKeepsTheBadgeAvailable()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "This test requires Windows file sharing to prevent the backup rename.");
			Directory.CreateDirectory(_directory);
			string file = Path.Combine(_directory, "PreRelease.json");
			File.WriteAllText(file, "invalid settings");
			using FileStream lockedFile = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.Read);
			PreReleaseViewModel viewModel = CreateViewModel("pre-release");
			Assert.True(viewModel.IsPreRelease);
			Assert.False(viewModel.ShouldShowIntroduction);
			viewModel.MarkIntroductionShown();
			Assert.Empty(Directory.GetFiles(_directory, "PreRelease.json.corrupt-*"));
			Assert.Equal("invalid settings", File.ReadAllText(file));
			Assert.False(CreateViewModel("pre-release").ShouldShowIntroduction);
		}

		[AvaloniaFact]
		public async Task AnimationFollowsSystemPreferencesAndWindowLifetimeAsync()
		{
			PreReleaseViewModel viewModel = CreateViewModel("pre-release");
			viewModel.MarkIntroductionShown();
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>().AddSingleton(viewModel).BuildServiceProvider();
			Application application = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			application.Styles.Add(theme);
			DispatcherTimer timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(10) };
			bool animationsEnabled = true;
			SettingsWindow? window = null;
			try
			{
				window = new SettingsWindow(services, () => animationsEnabled, timer);
				window.Show();
				Dispatcher.UIThread.RunJobs();
				Border glow = Assert.IsType<Border>(window.FindControl<Border>("_preReleaseGlow"));
				Assert.True(window.IsActive);
				Assert.True(timer.IsEnabled);
				Assert.Contains("pulsing", glow.Classes);
				animationsEnabled = false;
				await WaitForPulseAsync(glow, false);
				animationsEnabled = true;
				await WaitForPulseAsync(glow, true);
				window.Hide();
				Dispatcher.UIThread.RunJobs();
				Assert.False(timer.IsEnabled);
				Assert.DoesNotContain("pulsing", glow.Classes);
				window.Show();
				Dispatcher.UIThread.RunJobs();
				Assert.True(timer.IsEnabled);
				Assert.Contains("pulsing", glow.Classes);
				window.Close();
				Dispatcher.UIThread.RunJobs();
				Assert.False(timer.IsEnabled);
				Assert.DoesNotContain("pulsing", glow.Classes);
			}
			finally
			{
				window?.Close();
				Dispatcher.UIThread.RunJobs();
				application.Styles.Remove(theme);
			}
		}

		[AvaloniaTheory]
		[InlineData(typeof(DllNotFoundException), true)]
		[InlineData(typeof(DllNotFoundException), false)]
		[InlineData(typeof(EntryPointNotFoundException), true)]
		[InlineData(typeof(EntryPointNotFoundException), false)]
		[InlineData(typeof(MarshalDirectiveException), true)]
		[InlineData(typeof(MarshalDirectiveException), false)]
		[InlineData(typeof(BadImageFormatException), true)]
		[InlineData(typeof(BadImageFormatException), false)]
		[InlineData(typeof(SEHException), true)]
		[InlineData(typeof(SEHException), false)]
		[InlineData(typeof(InvalidOperationException), true)]
		[InlineData(typeof(InvalidOperationException), false)]
		[InlineData(typeof(Exception), true)]
		[InlineData(typeof(Exception), false)]
		public async Task AnimationPreferenceQueryFailuresKeepTheBadgeAvailableAsync(Type exceptionType, bool failOnActivation)
		{
			PreReleaseViewModel viewModel = CreateViewModel("pre-release");
			viewModel.MarkIntroductionShown();
			AnimationLogger logger = new AnimationLogger();
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>().AddSingleton(viewModel)
				.AddSingleton<ILogger<SettingsWindow>>(logger).BuildServiceProvider();
			Application application = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			application.Styles.Add(theme);
			DispatcherTimer timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(10) };
			Exception queryFailure = Assert.IsAssignableFrom<Exception>(Activator.CreateInstance(exceptionType));
			bool failQuery = failOnActivation;
			int queryCount = 0;
			SettingsWindow? window = null;
			try
			{
				window = new SettingsWindow(services, () =>
				{
					queryCount++;
					if (failQuery)
					{
						throw queryFailure;
					}
					return true;
				}, timer);
				window.Show();
				Dispatcher.UIThread.RunJobs();
				Button badge = Assert.IsType<Button>(window.FindControl<Button>("_preReleaseBadge"));
				Border glow = Assert.IsType<Border>(window.FindControl<Border>("_preReleaseGlow"));
				if (!failOnActivation)
				{
					Assert.Contains("pulsing", glow.Classes);
					failQuery = true;
					await WaitForPulseAsync(glow, false);
				}
				Assert.True(window.IsActive);
				Assert.True(badge.IsVisible);
				Assert.DoesNotContain("pulsing", glow.Classes);
				Assert.False(timer.IsEnabled);
				Assert.Same(queryFailure, Assert.Single(logger.Warnings));
				int queriesAfterFailure = queryCount;
				window.Hide();
				window.Show();
				Dispatcher.UIThread.RunJobs();
				Assert.Equal(queriesAfterFailure, queryCount);
				Assert.False(timer.IsEnabled);
				Assert.Single(logger.Warnings);
				Assert.True(badge.Focus());
				window.KeyPressQwerty(PhysicalKey.Enter, RawInputModifiers.None);
				window.KeyReleaseQwerty(PhysicalKey.Enter, RawInputModifiers.None);
				Dispatcher.UIThread.RunJobs();
				Assert.True(Assert.IsType<Flyout>(badge.Flyout).IsOpen);
			}
			finally
			{
				window?.Close();
				Dispatcher.UIThread.RunJobs();
				application.Styles.Remove(theme);
			}
		}

		[AvaloniaTheory]
		[InlineData(typeof(OperationCanceledException))]
		[InlineData(typeof(OutOfMemoryException))]
		[InlineData(typeof(StackOverflowException))]
		[InlineData(typeof(AccessViolationException))]
		public void CancellationAndFatalAnimationQueryFailuresPropagate(Type exceptionType)
		{
			PreReleaseViewModel viewModel = CreateViewModel("pre-release");
			viewModel.MarkIntroductionShown();
			AnimationLogger logger = new AnimationLogger();
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>().AddSingleton(viewModel)
				.AddSingleton<ILogger<SettingsWindow>>(logger).BuildServiceProvider();
			Application application = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			application.Styles.Add(theme);
			Exception queryFailure = Assert.IsAssignableFrom<Exception>(Activator.CreateInstance(exceptionType));
			SettingsWindow? window = null;
			try
			{
				window = new SettingsWindow(services, () => throw queryFailure);
				window.Show();
				Assert.Same(queryFailure, Assert.ThrowsAny<Exception>(() => Dispatcher.UIThread.RunJobs()));
				Assert.Empty(logger.Warnings);
			}
			finally
			{
				window?.Close();
				Dispatcher.UIThread.RunJobs();
				application.Styles.Remove(theme);
			}
		}

		sealed class AnimationLogger : ILogger<SettingsWindow>
		{
			public List<Exception?> Warnings { get; } = new List<Exception?>();

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (logLevel == LogLevel.Warning)
				{
					Warnings.Add(exception);
				}
			}
		}

		static async Task WaitForPulseAsync(Border glow, bool expected)
		{
			for (int attempt = 0; attempt < 100 && glow.Classes.Contains("pulsing") != expected; attempt++)
			{
				await Task.Delay(10);
				Dispatcher.UIThread.RunJobs();
			}
			Assert.Equal(expected, glow.Classes.Contains("pulsing"));
		}

		[AvaloniaTheory]
		[InlineData("pre-release", true)]
		[InlineData("release", false)]
		[InlineData("dev", false)]
		public void BadgeExplainsTheChannelOnceAndKeepsItsTextSteady(string channel, bool expected)
		{
			PreReleaseViewModel viewModel = CreateViewModel(channel);
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
				.AddSingleton(viewModel)
				.BuildServiceProvider();
			Application application = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			application.Styles.Add(theme);
			SettingsWindow? window = null;
			try
			{
				window = new SettingsWindow(services);
				window.Show();
				window.UpdateLayout();
				Dispatcher.UIThread.RunJobs();
				Button badge = Assert.IsType<Button>(window.FindControl<Button>("_preReleaseBadge"));
				Border glow = Assert.IsType<Border>(window.FindControl<Border>("_preReleaseGlow"));
				Flyout flyout = Assert.IsType<Flyout>(badge.Flyout);
				Assert.Equal(expected, badge.IsVisible);
				Assert.Equal(expected, flyout.IsOpen);
				Assert.False(viewModel.ShouldShowIntroduction);
				Assert.Equal(viewModel.WindowTitle, window.Title);
				Assert.Contains("Pre-Release", AutomationProperties.GetName(badge));
				window.SetPreReleaseAnimationEnabled(true);
				Assert.Equal(expected, glow.Classes.Contains("pulsing"));
				Assert.Equal(1, badge.Opacity);
				window.SetPreReleaseAnimationEnabled(false);
				Assert.DoesNotContain("pulsing", glow.Classes);
				if (expected)
				{
					Assert.InRange(badge.Bounds.Width, 100, 125);
					StackPanel explanation = Assert.IsType<StackPanel>(flyout.Content);
					Assert.Contains(explanation.Children.OfType<TextBlock>(), text => text.Text == "New fixes. Possibly new bugs.");
					Assert.DoesNotContain(explanation.Children.OfType<TextBlock>().Where(text => text.IsVisible), text => text.Text?.Contains("Roost", StringComparison.Ordinal) == true);
					HyperlinkButton support = Assert.Single(explanation.Children.OfType<HyperlinkButton>());
					Assert.False(support.IsVisible);
					Assert.Null(support.NavigateUri);
					Button dismiss = Assert.Single(explanation.Children.OfType<Button>(), button => button.Content as string == "Got it");
					dismiss.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
					Assert.False(flyout.IsOpen);
					Dispatcher.UIThread.RunJobs();
					Point position = Assert.IsType<Point>(badge.TranslatePoint(new Point(badge.Bounds.Width / 2, badge.Bounds.Height / 2), window));
					window.MouseMove(position);
					window.MouseDown(position, MouseButton.Left);
					window.MouseUp(position, MouseButton.Left);
					Dispatcher.UIThread.RunJobs();
					Assert.True(flyout.IsOpen);
					flyout.Hide();
					Dispatcher.UIThread.RunJobs();
					Assert.True(badge.Focus());
					window.KeyPressQwerty(PhysicalKey.Enter, RawInputModifiers.None);
					window.KeyReleaseQwerty(PhysicalKey.Enter, RawInputModifiers.None);
					Dispatcher.UIThread.RunJobs();
					Assert.True(flyout.IsOpen);
					flyout.Hide();
					window.Close();
					window = new SettingsWindow(services);
					window.Show();
					Dispatcher.UIThread.RunJobs();
					Assert.False(Assert.IsType<Flyout>(Assert.IsType<Button>(window.FindControl<Button>("_preReleaseBadge")).Flyout).IsOpen);
				}
			}
			finally
			{
				window?.Close();
				Dispatcher.UIThread.RunJobs();
				application.Styles.Remove(theme);
			}
		}
	}
}
