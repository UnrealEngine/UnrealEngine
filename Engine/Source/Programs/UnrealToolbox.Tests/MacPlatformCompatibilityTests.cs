// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Text.Json;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class MacPlatformCompatibilityTests
	{
		[Fact]
		public void MacStartupDoesNotCreateNamedCommandEvent()
		{
			Assert.Null(Program.CreateNamedEvent("UnrealToolbox-Test-Command", isWindows: false));
		}

		[Fact]
		public void MacStartupCannotCreateSelfUpdateState()
		{
			Assert.False(Program.ShouldCreateSelfUpdateState(Array.Empty<string>(), isWindows: false));
		}

		[Fact]
		public void MacPackageReadsVersionWithoutSelfUpdateState()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("UnrealToolbox-Version-");
			try
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Version.json"), """{"version":"6.0-test"}""");

				Assert.Equal("6.0-test", App.GetAppVersion(directory.FullName, currentUpdateVersion: null));
				Assert.Equal("6.1-update", App.GetAppVersion(directory.FullName, currentUpdateVersion: "6.1-update"));
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public void NoUpdateStillDisablesWindowsSelfUpdate()
		{
			Assert.False(Program.ShouldCreateSelfUpdateState(new[] { "-NoUpdate" }, isWindows: true));
			Assert.True(Program.ShouldCreateSelfUpdateState(Array.Empty<string>(), isWindows: true));
		}

		[Fact]
		public void MacRuntimeDisablesWindowsOnlyIntegrationsEvenWhenConfigured()
		{
			DeploySettings settings = CreateWindowsFeaturesEnabledSettings();

			App.RuntimeFeatures features = App.GetRuntimeFeatures(settings, isWindows: false);

			Assert.False(features.SelfUpdateEnabled);
			Assert.False(features.HordeAgentEnabled);
			Assert.False(features.GitHubMarketplaceEnabled);
			Assert.False(features.UnrealGameSyncMarketplaceEnabled);
		}

		[Fact]
		public void WindowsRuntimePreservesConfiguredIntegrations()
		{
			DeploySettings settings = CreateWindowsFeaturesEnabledSettings();

			App.RuntimeFeatures features = App.GetRuntimeFeatures(settings, isWindows: true);

			Assert.True(features.SelfUpdateEnabled);
			Assert.True(features.HordeAgentEnabled);
			Assert.True(features.GitHubMarketplaceEnabled);
			Assert.True(features.UnrealGameSyncMarketplaceEnabled);
		}

		[AvaloniaFact]
		public void RepeatedTrayMenuRefreshReusesAttachedNativeMenu()
		{
			// Avalonia's macOS exporter aborts if an initialized tray icon is assigned a different menu.
			using TrayIcon trayIcon = new TrayIcon();

			NativeMenu firstMenu = App.GetOrCreateTrayMenu(trayIcon);
			NativeMenu secondMenu = App.GetOrCreateTrayMenu(trayIcon);

			Assert.Same(firstMenu, secondMenu);
			Assert.Same(firstMenu, trayIcon.Menu);
		}

		[Fact]
		public void ExistingProfilesKeepSelfUpdateEnabledByDefault()
		{
			JsonSerializerOptions options = new JsonSerializerOptions
			{
				PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
			};

			DeploySettings settings = JsonSerializer.Deserialize<DeploySettings>("""{"selfUpdate":{"toolId":"existing-tool"}}""", options)!;

			Assert.True(settings.SelfUpdate.Enabled);
			Assert.Equal("existing-tool", settings.SelfUpdate.ToolId);
		}

		[Fact]
		public void PublicMacLaunchProfileKeepsOptionalServicesOutOfLaunchBaseline()
		{
			// Milestone 1 proves packaging and launch without requiring optional services or credentials.
			FileInfo deployProfile = FindRepositoryFile("Engine", "Source", "Programs", "UnrealToolbox", "Deploy.Mac.json");
			string content = File.ReadAllText(deployProfile.FullName);
			JsonSerializerOptions options = new JsonSerializerOptions
			{
				PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
				PropertyNameCaseInsensitive = true,
			};
			DeploySettings settings = JsonSerializer.Deserialize<DeploySettings>(content, options)!;
			using JsonDocument document = JsonDocument.Parse(content);

			Assert.False(settings.HordeAgent.Enabled);
			Assert.False(settings.HordeProxy.Enabled);
			Assert.False(settings.HordeMarketplace.Enabled);
			Assert.False(settings.GitHubMarketplace.Enabled);
			Assert.Equal(String.Empty, settings.GitHubMarketplace.DefaultServerUrl);
			Assert.False(settings.UnrealGameSyncMarketplace.Enabled);
			Assert.False(settings.SelfUpdate.Enabled);
			Assert.False(document.RootElement.GetProperty("selfUpdate").TryGetProperty("toolId", out _));
			Assert.False(settings.Telemetry.Enabled);
			Assert.False(settings.Telemetry.DryRun);
			Assert.Equal("dev", settings.Telemetry.BuildChannel);
			Assert.Equal(String.Empty, settings.Telemetry.Audience);
			Assert.Equal(String.Empty, settings.Telemetry.EndpointUrl);
			Assert.Empty(settings.ToolExtensions.Hosts);
			Assert.Empty(settings.ToolExtensions.Sources);
		}

		[Fact]
		public async Task NonWindowsNotificationStartupIsANoop()
		{
			await using ToolboxNotificationManager manager = new ToolboxNotificationManager(NullLogger<ToolboxNotificationManager>.Instance);

			Assert.False(manager.Start(isWindows: false));
		}

		static FileInfo FindRepositoryFile(params string[] pathParts)
		{
			DirectoryInfo? directory = new DirectoryInfo(AppContext.BaseDirectory);
			while (directory != null)
			{
				string candidate = directory.FullName;
				foreach (string pathPart in pathParts)
				{
					candidate = Path.Combine(candidate, pathPart);
				}
				if (File.Exists(candidate))
				{
					return new FileInfo(candidate);
				}
				directory = directory.Parent;
			}
			throw new FileNotFoundException($"Unable to find repository file: {Path.Combine(pathParts)}");
		}

		static DeploySettings CreateWindowsFeaturesEnabledSettings()
		{
			DeploySettings settings = new DeploySettings();
			settings.SelfUpdate.Enabled = true;
			settings.HordeAgent.Enabled = true;
			settings.GitHubMarketplace.Enabled = true;
			settings.UnrealGameSyncMarketplace.Enabled = true;
			return settings;
		}
	}
}
