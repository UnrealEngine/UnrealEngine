// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using Avalonia;
using Avalonia.Headless.XUnit;
using Microsoft.Extensions.DependencyInjection;
using UnrealToolbox.Plugins.Artifacts;
using UnrealToolbox.Plugins.GitHubMarketplace;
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
		public void MigratedAvaloniaShellWindowsConstruct()
		{
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
				.BuildServiceProvider();

			// Window construction forces AvaloniaXamlLoader to resolve the Avalonia 12
			// shell controls used by the windows.
			SettingsWindow settingsWindow = new SettingsWindow();
			using GeneralSettingsPage generalSettingsPage = new GeneralSettingsPage(new SettingsContext(settingsWindow, services));
			using ToolsView toolsView = new ToolsView();
			using ToolsWindow toolsWindow = new ToolsWindow();
			using MigrationWindow migrationWindow = new MigrationWindow();
			GitHubMarketplaceSettingsPage gitHubMarketplaceSettingsPage = new GitHubMarketplaceSettingsPage();
			DownloadOptionsWindow downloadOptionsWindow = new DownloadOptionsWindow();
			DownloadProgressWindow downloadProgressWindow = new DownloadProgressWindow();

			Assert.NotNull(generalSettingsPage);
			Assert.NotNull(toolsView);
			Assert.NotNull(toolsWindow);
			Assert.NotNull(migrationWindow);
			Assert.NotNull(gitHubMarketplaceSettingsPage);
			Assert.NotNull(downloadOptionsWindow);
			Assert.NotNull(downloadProgressWindow);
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
	}
}
