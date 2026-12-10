// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using System.Xml.Linq;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Headless.XUnit;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.Artifacts;
using UnrealToolbox.Plugins.Tools;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class MacPlatformCompatibilityTests
	{
		[Fact]
		public void MacSignalFromAnotherProcessReachesTheRunningInstance()
		{
			Assert.SkipWhen(OperatingSystem.IsWindows(), "macOS signals use Unix domain sockets.");
			DirectoryInfo directory = Directory.CreateTempSubdirectory("UnrealToolbox-MacSignal-");
			try
			{
				FileReference socketFile = FileReference.Combine(new DirectoryReference(directory.FullName), "Signals.sock");
				using InstanceSignalReceiver receiver = new InstanceSignalReceiver(new[] { Program.ToolsEventName }, isWindows: false, socketFile, NullLogger.Instance);
				using InstanceSignal signal = InstanceSignal.Create(Program.ToolsEventName, isWindows: false, socketFile);

				Assert.True(receiver.IsListening);
				signal.Set();

				Assert.True(receiver[Program.ToolsEventName].WaitOne(TimeSpan.FromSeconds(10)));
			}
			finally
			{
				TryDeleteDirectory(directory);
			}
		}

		[Fact]
		public void MacReopenOpensTools()
		{
			Assert.Equal(Program.ToolsEventName, App.GetActivationSignal(new ActivatedEventArgs(ActivationKind.Reopen)));
		}

		[Theory]
		[InlineData(ActivationKind.Background)]
		[InlineData(ActivationKind.File)]
		public void MacActivationOtherThanReopenSetsNoSignal(ActivationKind kind)
		{
			Assert.Null(App.GetActivationSignal(new ActivatedEventArgs(kind)));
		}

		[Fact]
		public void MacUrlActivationSetsNoSignalBesidesItsCommand()
		{
			Assert.Null(App.GetActivationSignal(new ProtocolActivatedEventArgs(new Uri("unreal-toolbox://tool/example"))));
		}

		[Fact]
		public void MacLaunchDefersOnlyTools()
		{
			string[] undelivered = { Program.RefreshEventName, Program.ToolsEventName, Program.CommandEventName };

			(IReadOnlyList<string> replay, bool toolsDeferred) = App.SplitStartupSignals(undelivered, isMacOS: true);

			Assert.True(toolsDeferred);
			Assert.Equal(new[] { Program.RefreshEventName, Program.CommandEventName }, replay);
		}

		[Fact]
		public void OtherPlatformsReplayToolsAtOnce()
		{
			string[] undelivered = { Program.ToolsEventName, Program.CommandEventName };

			(IReadOnlyList<string> replay, bool toolsDeferred) = App.SplitStartupSignals(undelivered, isMacOS: false);

			Assert.False(toolsDeferred);
			Assert.Equal(undelivered, replay);
		}

		[Fact]
		public void QuietMacLaunchDefersNothing()
		{
			string[] undelivered = { Program.CommandEventName };

			(IReadOnlyList<string> replay, bool toolsDeferred) = App.SplitStartupSignals(undelivered, isMacOS: true);

			Assert.False(toolsDeferred);
			Assert.Equal(undelivered, replay);
		}

		[Theory]
		[InlineData(false, true)]
		[InlineData(true, false)]
		public void DeferredToolsOpenUnlessALinkArrived(bool urlActivationReceived, bool expected)
		{
			Assert.Equal(expected, App.ShouldOpenDeferredTools(urlActivationReceived));
		}

		[Theory]
		[InlineData("/Applications/Unreal Toolbox.app/Contents/MacOS/UnrealToolbox", true)]
		[InlineData("/Users/user/Builds/Unreal Toolbox.app/Contents/MacOS/UnrealToolbox", true)]
		[InlineData(null, false)]
		[InlineData("/Users/user/UnrealToolbox/bin/Development/net10.0/UnrealToolbox", false)]
		[InlineData("/Volumes/Unreal Toolbox/Unreal Toolbox.app/Contents/MacOS/UnrealToolbox", false)]
		[InlineData("/private/var/folders/lq/x/T/AppTranslocation/0A1B/d/Unreal Toolbox.app/Contents/MacOS/UnrealToolbox", false)]
		public void RelaunchOnLoginIsDisabledOnlyForBundlesInAStableLocation(string? processPath, bool expected)
		{
			Assert.SkipWhen(OperatingSystem.IsWindows(), "macOS bundle paths are not fully qualified on Windows.");
			Assert.Equal(expected, App.ShouldDisableRelaunchOnLogin(processPath));
		}

		[Fact]
		public void MacApplicationCallsDoNothingWithoutAnApplication()
		{
			// The test host has no NSApplication, so neither call may create one or throw.
			Assert.False(MacApplication.DisableRelaunchOnLogin(NullLogger.Instance));
			Assert.False(MacApplication.Activate(NullLogger.Instance));
		}

		[Fact]
		public void MacBundleDeclaresTheUrlSchemesPluginsHandle()
		{
			FileInfo template = FindRepositoryFile("Engine", "Source", "Programs", "UnrealToolbox", "Build", "Mac", "Info.plist.template");
			XElement urlSchemesKey = XDocument.Load(template.FullName).Descendants("key").Single(x => x.Value == "CFBundleURLSchemes");
			XElement urlSchemes = Assert.IsType<XElement>(urlSchemesKey.ElementsAfterSelf().First());

			Assert.Equal(new[] { ToolDeepLink.UrlScheme, UnrealOnboardPlugin.UrlScheme, ArtifactsPlugin.UrlScheme }, urlSchemes.Elements("string").Select(x => x.Value));
		}

		[Fact]
		public void LoginItemNamesTheBundleIdentifierOfTheApp()
		{
			// System Settings shows the login item as Unreal Toolbox only while AssociatedBundleIdentifiers matches the bundle.
			FileInfo template = FindRepositoryFile("Engine", "Source", "Programs", "UnrealToolbox", "Build", "Mac", "Info.plist.template");
			XElement identifierKey = XDocument.Load(template.FullName).Descendants("key").Single(x => x.Value == "CFBundleIdentifier");

			Assert.Equal(MacLoginItem.BundleIdentifier, identifierKey.ElementsAfterSelf().First().Value);
		}

		[Fact]
		public void MacUrlActivationQueuesTheUrlUnchanged()
		{
			Uri url = new Uri("unreal-toolbox://tool/example?source=Horde");

			Command? command = App.GetActivationCommand(new ProtocolActivatedEventArgs(url));

			Assert.NotNull(command);
			Assert.Equal(CommandType.OpenUrl, command.Type);
			Assert.Equal(url.OriginalString, command.Argument);
		}

		[Theory]
		[InlineData(ActivationKind.Reopen)]
		[InlineData(ActivationKind.Background)]
		public void MacActivationWithoutUrlQueuesNothing(ActivationKind kind)
		{
			Assert.Null(App.GetActivationCommand(new ActivatedEventArgs(kind)));
		}

		[Fact]
		public void MacStartupCannotCreateSelfUpdateState()
		{
			SelfUpdateDeploySettings settings = new SelfUpdateDeploySettings { LinuxToolId = "example-toolbox-linux" };
			Assert.False(Program.ShouldCreateSelfUpdateState(Array.Empty<string>(), settings.IsSupported(isWindows: false, isLinux: false)));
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
				TryDeleteDirectory(directory);
			}
		}

		[Fact]
		public void NoUpdateStillDisablesWindowsSelfUpdate()
		{
			Assert.False(Program.ShouldCreateSelfUpdateState(new[] { "-NoUpdate" }, isSupported: true));
			Assert.True(Program.ShouldCreateSelfUpdateState(Array.Empty<string>(), isSupported: true));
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

		[Fact]
		public void MacManagedRootNormalizationAndComparisonUseProjectContextSemantics()
		{
			Assert.SkipUnless(OperatingSystem.IsMacOS(), "Uses macOS path comparison semantics.");

			string root = Path.Combine(Path.GetTempPath(), "UnrealToolbox-Mac-ManagedRoot");
			Assert.True(ManagedToolStorage.TryNormalizeRoot(root + Path.DirectorySeparatorChar, out string normalizedRoot, out string? error));
			Assert.Null(error);
			Assert.Equal(Path.TrimEndingDirectorySeparator(root), normalizedRoot);
			Assert.Equal(ProjectContextPath.Comparer.Equals(root, root.ToUpperInvariant()), ManagedToolStorage.IsSamePath(root, root.ToUpperInvariant()));
		}

		[Fact]
		public async Task MacBlankManagedRootDisplaysBuiltInRootWithoutPersisting()
		{
			Assert.SkipUnless(OperatingSystem.IsMacOS(), "Uses the macOS application data path.");

			DirectoryInfo directory = CreateMacTestDirectory("UnrealToolbox-Mac-ManagedRoot-");
			try
			{
				JsonConfig<GeneralSettings> config = new JsonConfig<GeneralSettings>(new FileReference(Path.Combine(directory.FullName, "GeneralSettings.json")));
				using ServiceProvider services = new ServiceCollection()
					.AddSingleton<IHordeClientProvider, NullHordeClientProvider>()
					.AddSingleton(config)
					.BuildServiceProvider();
				using GeneralSettingsViewModel viewModel = new GeneralSettingsViewModel(new SettingsContext(null!, services));
				await viewModel.ManagedToolsRootInitializationTask;

				Assert.Equal(Path.TrimEndingDirectorySeparator(ToolCatalog.GetToolsDir().FullName), viewModel.ManagedToolsRoot);
				Assert.Null(config.Current.ManagedToolsRoot);
			}
			finally
			{
				TryDeleteDirectory(directory);
			}
		}

		[Fact]
		public async Task MacArchiveInstallUpdateAndUninstallReusePersistedRoot()
		{
			Assert.SkipUnless(OperatingSystem.IsMacOS(), "Exercises the macOS archive lifecycle.");

			DirectoryInfo directory = CreateMacTestDirectory("UnrealToolbox-Mac-ManagedRoot-");
			try
			{
				FileReference configFile = new FileReference(Path.Combine(directory.FullName, "Tools.json"));
				DirectoryReference toolsDirectory = new DirectoryReference(Path.Combine(directory.FullName, "Tools"));
				string managedRoot = Path.Combine(directory.FullName, "ManagedRoot");
				ToolId toolId = new ToolId("mac-archive-managed-root");
				ToolDeploymentId firstDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000126"));
				ToolDeploymentId secondDeploymentId = new ToolDeploymentId(BinaryId.Parse("000000000000000000000127"));
				MarketplaceToolDeployment first = MakeArchiveDeployment(firstDeploymentId, "1.0");
				MarketplaceToolDeployment second = MakeArchiveDeployment(secondDeploymentId, "2.0");
				IToolboxTelemetry telemetry = new NullToolboxTelemetry("test-session");
				ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown");
				SynchronizationContext? synchronizationContext = SynchronizationContext.Current;
				ToolCatalog catalog;
				try
				{
					SynchronizationContext.SetSynchronizationContext(null);
					catalog = new ToolCatalog(
						Array.Empty<IToolMarketplace>(),
						NullLogger<ToolCatalog>.Instance,
						telemetry,
						builder,
						NullToolLaunchSettingsService.Instance,
						null,
						null,
						configFile,
						toolsDirectory);
				}
				finally
				{
					SynchronizationContext.SetSynchronizationContext(synchronizationContext);
				}
				await using (catalog)
				{
					catalog.AutoUpdate = false;
					ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "horde.example.com");
					catalog.SetMarketplaceTools(new[] { new MarketplaceTool(toolId, "Mac Archive Managed Root", "Mac archive managed-root lifecycle", MsiProductId: null, LatestDeployment: first, Source: source) });
					catalog.UpdateMainThread();
					IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

					await WaitForCurrentAsync(item, firstDeploymentId, () => item.InstallAsync(new ManagedToolInstallRequest(managedRoot)));
					Assert.Equal(ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, firstDeploymentId), item.Current?.Dir);

					catalog.SetMarketplaceTools(new[] { new MarketplaceTool(toolId, "Mac Archive Managed Root", "Mac archive managed-root lifecycle", MsiProductId: null, LatestDeployment: second, Source: source) });
					catalog.UpdateMainThread();
					await WaitForCurrentAsync(item, secondDeploymentId, () =>
					{
						item.Install();
						return Task.CompletedTask;
					});
					Assert.Equal(managedRoot, item.ManagedToolsRoot);
					Assert.Equal(ManagedToolStorage.GetDeploymentDirectory(managedRoot, toolId, secondDeploymentId), item.Current?.Dir);

					await WaitForCurrentAsync(item, null, () =>
					{
						item.Uninstall();
						return Task.CompletedTask;
					});
					Assert.Equal(managedRoot, item.ManagedToolsRoot);
				}
			}
			finally
			{
				TryDeleteDirectory(directory);
			}
		}

		static MarketplaceToolDeployment MakeArchiveDeployment(ToolDeploymentId id, string version)
			=> new MarketplaceToolDeployment(id, version)
			{
				ExtractAsync = (directory, _) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
					return Task.CompletedTask;
				},
			};

		static DirectoryInfo CreateMacTestDirectory(string prefix)
		{
			string path = Path.Combine(
				Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),
				"UnrealToolbox.Tests",
				$"{prefix}{Guid.NewGuid():N}");
			return Directory.CreateDirectory(path);
		}

		static async Task WaitForCurrentAsync(IToolCatalogItem item, ToolDeploymentId? expectedDeploymentId, Func<Task> operation)
		{
			TaskCompletionSource expectedStatePublished = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			void OnItemChanged()
			{
				if (item.Current?.Id == expectedDeploymentId)
				{
					expectedStatePublished.TrySetResult();
				}
			}

			item.OnItemChanged += OnItemChanged;
			try
			{
				await operation();
				OnItemChanged();
				await expectedStatePublished.Task.WaitAsync(TimeSpan.FromSeconds(5));

				// Current is published before the deployment finishes saving its state.
				FieldInfo taskField = item.GetType().GetField("_deploymentTask", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)!;
				ToolCatalog.DeploymentTask deploymentTask = Assert.IsType<ToolCatalog.DeploymentTask>(taskField.GetValue(item));
				await deploymentTask.WaitAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Equal(expectedDeploymentId, item.Current?.Id);
			}
			finally
			{
				item.OnItemChanged -= OnItemChanged;
			}
		}

		static void TryDeleteDirectory(DirectoryInfo directory)
		{
			try
			{
				directory.Delete(recursive: true);
			}
			catch (IOException)
			{
			}
			catch (UnauthorizedAccessException)
			{
			}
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
