// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using System.Runtime.Versioning;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;
using Avalonia.Platform;
using Avalonia.Threading;
using Avalonia.Styling;
using EpicGames.Core;
using EpicGames.Horde;
using FluentAvalonia.Styling;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Win32;
using UnrealToolbox.Plugins.Artifacts;
using UnrealToolbox.Plugins.GitHubMarketplace;
using UnrealToolbox.Plugins.HordeAgent;
using UnrealToolbox.Plugins.HordeProxy;
using UnrealToolbox.Plugins.Tools;
using UnrealToolbox.Plugins.UnrealOnboard;

namespace UnrealToolbox
{
	/// <summary>
	/// Main application class
	/// </summary>
	public sealed partial class App : Application, IToolboxPluginHost, IAsyncDisposable
	{
		internal readonly record struct RuntimeFeatures(
			bool SelfUpdateEnabled,
			bool HordeAgentEnabled,
			bool GitHubMarketplaceEnabled,
			bool UnrealGameSyncMarketplaceEnabled);

		readonly ServiceProvider _serviceProvider;
		readonly PreReleaseViewModel _preReleaseViewModel;
		readonly ToolboxSentry.Operation? _startupTrace;
		readonly JsonConfig<GeneralSettings> _generalConfig;
		readonly ILogger _logger;
		readonly ToolboxTelemetryEventBuilder _telemetryEventBuilder;
		readonly ToolboxTelemetrySessionState _telemetrySessionState;
		readonly bool? _previousSessionEndedCleanly;
		readonly DateTimeOffset _startTimeUtc = DateTimeOffset.UtcNow;
		readonly bool _ugsMarketplaceEnabled;

		WindowIcon? _normalIcon;
		WindowIcon? _busyIcon;
		WindowIcon? _pausedIcon;
		WindowIcon? _errorIcon;
		readonly HashSet<string> _promptedUpdateVersions = new HashSet<string>(StringComparer.Ordinal);
		readonly HashSet<string> _promptingUpdateVersions = new HashSet<string>(StringComparer.Ordinal);

		SettingsWindow? _settingsWindow;

		Thread? _settingsThread;
		ManualResetEvent? _settingsThreadStop;
		InstanceSignalReceiver? _instanceSignals;
		IActivatableLifetime? _activatableLifetime;
		bool _launchToolsDeferred;
		bool _urlActivationReceived;
		int _appClosedTelemetryRecorded;
		int _desktopLifetimeCompleted;

		partial void RegisterAdditionalServices(IServiceCollection serviceCollection, DeploySettings deploySettings);
		partial void RegisterMcpServices(IServiceCollection serviceCollection);
		static partial void RegisterMetadataServices(IServiceCollection services, DeploySettings settings, DirectoryReference dataDirectory);
		partial void StartMetadataServices();
		partial void RegisterTrayServices(IServiceCollection services);
		partial void StartTrayServices();
		partial void StartAiSettingsMonitoring();
		partial void CloseTrayPanel();
		partial void TryDeferTrayShutdown(ref bool deferred);
		partial void TryOpenTrayPanel(ref bool handled);
		partial void AddTrayPanelMenuItems(NativeMenu menu);
		partial void ComposeTrayPanelStatus(ref WindowIcon? icon, List<string> messages);

		// A Restricted build can send Tools requests to the optional Tools UI window. Without an implementation the call
		// compiles out and the Settings window handles every request.
		partial void TryOpenRestrictedTools(ToolSourceKind? source, IToolCatalogItem? item, ref bool handled);

		/// <summary>
		/// Constructor
		/// </summary>
		public App()
			: this(ToolboxSentry.LoadDeploymentSettings(), ToolboxSentry.Disabled, null)
		{
		}

		internal App(JsonConfig<DeploySettings> deployConfig, ToolboxSentry diagnostics, ToolboxSentry.Operation? startupTrace)
		{
			_startupTrace = startupTrace;
			RuntimeFeatures runtimeFeatures = GetRuntimeFeatures(deployConfig.Current, OperatingSystem.IsWindows(), OperatingSystem.IsLinux());

			_generalConfig = new JsonConfig<GeneralSettings>(
				FileReference.Combine(Program.DataDir, "GeneralSettings.json"));
			_generalConfig.LoadSettings();

			JsonConfig<ToolsSettings> toolsConfig = new JsonConfig<ToolsSettings>(
				FileReference.Combine(Program.DataDir, "ToolsSettings.json"));
			toolsConfig.LoadSettings();

			ServiceCollection serviceCollection = new ServiceCollection();
			// An existing instance remains process-owned when the application provider is disposed.
			serviceCollection.AddSingleton(diagnostics);
			serviceCollection.AddLogging(builder => builder.AddProvider(new ToolboxLoggerProvider(Log.Logger, diagnostics)));
			serviceCollection.AddSingleton(deployConfig.Current.SelfUpdate);
			serviceCollection.AddSingleton(sp => new PreReleaseViewModel(deployConfig.Current.SelfUpdate, deployConfig.Current.Telemetry,
				FileReference.Combine(Program.DataDir, "PreRelease.json"), sp.GetRequiredService<ILogger<PreReleaseViewModel>>(), deployConfig.Current.PreRelease));
			serviceCollection.AddSingleton<IToolboxTelemetry>(sp => ToolboxTelemetryFactory.Create(deployConfig.Current.Telemetry, sp.GetRequiredService<ILoggerFactory>()));
			serviceCollection.AddSingleton(sp => new ToolboxTelemetryEventBuilder(sp.GetRequiredService<IToolboxTelemetry>().SessionId, GetAppVersion(), deployConfig.Current.Telemetry.BuildChannel));
			serviceCollection.AddSingleton<ToolboxDiagnosticsInfoProvider>();
			if (diagnostics.CanReportBugs)
			{
				serviceCollection.AddSingleton<IBugReportSender>(diagnostics);
				serviceCollection.AddSingleton<BugReportPresenter>();
			}
			serviceCollection.AddSingleton<IHordeClientProvider, HordeClientProvider>();
			serviceCollection.AddSingleton(deployConfig.Current.ToolExtensions);
			serviceCollection.AddSingleton(sp => ToolExtensionHostRegistry.Create(sp.GetRequiredService<ToolExtensionsDeploySettings>()));
			serviceCollection.AddSingleton<IReadOnlyList<ToolExtensionHostInfo>>(sp => sp.GetRequiredService<ToolExtensionHostRegistry>().Hosts);
			serviceCollection.AddSingleton<IToolExtensionProcessRunner, ToolExtensionProcessRunner>();
			serviceCollection.AddSingleton<IToolExtensionInstallStateStore>(_ => new JsonToolExtensionInstallStateStore(FileReference.Combine(Program.DataDir, "ToolExtensions.json")));
			serviceCollection.AddSingleton<ConfiguredToolExtensionProvider>();
			serviceCollection.AddSingleton<IToolExtensionProvider>(sp => sp.GetRequiredService<ConfiguredToolExtensionProvider>());
			serviceCollection.AddSingleton<IToolExtensionManager, ToolExtensionManager>();
			serviceCollection.AddSingleton(sp => new ToolExtensionCatalog(
				sp.GetRequiredService<ToolExtensionsDeploySettings>(),
				sp.GetRequiredService<ToolExtensionHostRegistry>(),
				sp.GetRequiredService<ILoggerFactory>(),
				sp.GetRequiredService<IToolboxTelemetry>(),
				sp.GetRequiredService<ToolboxTelemetryEventBuilder>()));
			serviceCollection.AddSingleton<IToolExtensionCatalog>(sp => sp.GetRequiredService<ToolExtensionCatalog>());
			serviceCollection.AddSingleton<IProcessRunner, ProcessRunner>();
			serviceCollection.AddSingleton<ToolProcessSnapshot>();
			serviceCollection.AddSingleton(typeof(IAppDirectories<>), typeof(AppDirectories<>));
			RegisterToolboxToolMarketplace(serviceCollection, deployConfig.Current);
			if (deployConfig.Current.HordeMarketplace.Enabled)
			{
				serviceCollection.AddSingleton<IToolMarketplace, HordeToolMarketplace>();
			}

			serviceCollection.AddSingleton<IToolLaunchSettingsService, ToolLaunchSettingsService>();
			serviceCollection.AddSingleton<ToolActivityStore>();
			serviceCollection.AddSingleton<ToolInstallationSizeReader>();
			JsonConfig<PerforceConnectionSettings> perforceConnections = new JsonConfig<PerforceConnectionSettings>(FileReference.Combine(Program.DataDir, "PerforceConnections.json"));
			perforceConnections.LoadSettings();
			serviceCollection.AddSingleton(perforceConnections);
			serviceCollection.AddSingleton<IPerforceProjectContextSource, PerforceProjectContextSource>();
			serviceCollection.AddSingleton<IProjectContextProvider, PerforceProjectContextProvider>();
			serviceCollection.AddSingleton<IProjectContextService, ProjectContextService>();
			serviceCollection.AddSingleton<IWorkspaceProfileGenerator, WorkspaceProfileGenerator>();

			serviceCollection.AddSingleton(deployConfig.Current.ToolUpdates ?? new ToolUpdatesDeploySettings { AutoUpdateEnabled = false });
			serviceCollection.AddSingleton<ToolCatalog>();
			serviceCollection.AddSingleton<IToolCatalog, ToolCatalog>(sp => sp.GetRequiredService<ToolCatalog>());
			RegisterMetadataServices(serviceCollection, deployConfig.Current, Program.DataDir);
			if (OperatingSystem.IsWindows())
			{
				serviceCollection.AddSingleton<ToolUpdateServer>();
			}
			serviceCollection.AddSingleton<IToolboxPluginHost>(this);
			if (runtimeFeatures.SelfUpdateEnabled)
			{
				serviceCollection.AddSingleton<SelfUpdateService>();
				serviceCollection.AddSingleton(new SelfUpdateViewModel(RequestUpdateRestart));
			}
			serviceCollection.AddSingleton<ToolboxNotificationManager>();
			serviceCollection.AddSingleton(new JsonConfig<ToolNoticeSettings>(FileReference.Combine(Program.DataDir, "ToolNotices.json")));
			serviceCollection.AddSingleton<ToolNoticeService>();

			// Configure plugins
			RegisterMcpServices(serviceCollection);
			serviceCollection.AddSingleton<IToolboxPlugin, ArtifactsPlugin>();
			if (runtimeFeatures.HordeAgentEnabled)
			{
				serviceCollection.AddSingleton<IToolboxPlugin, HordeAgentPlugin>();
			}

			if (deployConfig.Current.HordeProxy.Enabled)
			{
				serviceCollection.AddSingleton<IToolboxPlugin, HordeProxyPlugin>();
			}

			serviceCollection.AddSingleton<ToolsPlugin>();
			serviceCollection.AddSingleton<IToolboxPlugin>(sp => sp.GetRequiredService<ToolsPlugin>());

			// UnrealOnboard uses an extension method rather than a direct AddSingleton call because it
			// registers inner domain components (sources, executors, runner) alongside the plugin itself.
			// Registering those here would expose plugin-specific types in this file. The extension method
			// pattern is the intended approach for any plugin with inner DI components; the direct
			// AddSingleton form used above is the existing convention for simpler plugins.
			serviceCollection.AddUnrealOnboardPlugin();

			if (runtimeFeatures.GitHubMarketplaceEnabled)
			{
				serviceCollection.AddSingleton(deployConfig.Current.GitHubMarketplace);
				serviceCollection.AddSingleton<GitHubTokenStore>();
				serviceCollection.AddSingleton<GitHubTokenResolver>();
				serviceCollection.AddSingleton<GitHubToolMarketplace>();
				serviceCollection.AddSingleton<IToolMarketplace>(sp => sp.GetRequiredService<GitHubToolMarketplace>());
				serviceCollection.AddSingleton<IToolboxPlugin, GitHubMarketplacePlugin>();
			}

			_ugsMarketplaceEnabled = runtimeFeatures.UnrealGameSyncMarketplaceEnabled;
			if (_ugsMarketplaceEnabled)
			{
				serviceCollection.AddSingleton(deployConfig.Current.UnrealGameSyncMarketplace);
				serviceCollection.AddSingleton<UnrealGameSyncInterop>();
				serviceCollection.AddSingleton<UnrealGameSyncMarketplace>();
				serviceCollection.AddSingleton<IToolMarketplace>(sp => sp.GetRequiredService<UnrealGameSyncMarketplace>());
				serviceCollection.AddSingleton(sp =>
				{
					UnrealGameSyncMarketplace marketplace = sp.GetRequiredService<UnrealGameSyncMarketplace>();
					return new ToolMigrationCoordinator(sp.GetRequiredService<IToolCatalog>(),
						() => marketplace.LastAuthoritativeToolboxMappings, () => marketplace.LastAuthoritativeInstalledToolIds,
						FileReference.Combine(Program.DataDir, "ToolMigrationState.json"),
						sp.GetRequiredService<ILogger<ToolMigrationCoordinator>>());
				});
			}

			RegisterAdditionalServices(serviceCollection, deployConfig.Current);
			RegisterTrayServices(serviceCollection);

			serviceCollection.AddSingleton(_generalConfig);
			serviceCollection.AddSingleton(toolsConfig);

			_serviceProvider = serviceCollection.BuildServiceProvider();
			_logger = _serviceProvider.GetRequiredService<ILogger<App>>();
			ApplyDefaultHordeServer(deployConfig.Current.Horde, _logger);
			_preReleaseViewModel = _serviceProvider.GetRequiredService<PreReleaseViewModel>();
			ToolboxStartupDiagnostics.LogStartup(_logger, deployConfig.Current, runtimeFeatures);
			IToolboxTelemetry telemetry = _serviceProvider.GetRequiredService<IToolboxTelemetry>();
			_telemetryEventBuilder = _serviceProvider.GetRequiredService<ToolboxTelemetryEventBuilder>();
			_telemetrySessionState = new ToolboxTelemetrySessionState(Program.DataDir.FullName, _logger);
			_previousSessionEndedCleanly = _telemetrySessionState.Start(telemetry);

			_logger.LogInformation("Telemetry session id: {TelemetrySessionId}", telemetry.SessionId);
			RecordAppProcessStarted();
		}

		// The Windows installer records the Horde server it was given. Other installs take the deployment profile's server, unless
		// the environment, ~/.horde.json or the Settings page already chose one. This runs before any Horde client is created.
		static void ApplyDefaultHordeServer(HordeDeploySettings settings, ILogger logger)
			=> ApplyDefaultHordeServer(settings.DefaultServerUrl, HordeServerSetting.IsSet, HordeOptions.SetDefaultServerUrl, logger);

		internal static Uri? ApplyDefaultHordeServer(string defaultServerUrl, Func<bool> isServerSet, Action<Uri> setDefaultServerUrl, ILogger logger)
		{
			// Only read the user's configuration when there is a server to record.
			if (!Uri.TryCreate(defaultServerUrl, UriKind.Absolute, out Uri? serverUrl)
				|| (serverUrl.Scheme != Uri.UriSchemeHttps && serverUrl.Scheme != Uri.UriSchemeHttp))
			{
				return null;
			}

			try
			{
				// A setting HordeOptions cannot use, such as an invalid URL, is the user's to fix, so it is left as it is.
				if (isServerSet())
				{
					return null;
				}
				setDefaultServerUrl(serverUrl);
			}
			// Failing to read or write the setting must not stop startup.
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or System.Security.SecurityException or JsonException)
			{
				logger.LogWarning(ex, "Unable to record the deployment's Horde server");
				return null;
			}

			logger.LogInformation("Using the deployment's Horde server {ServerUrl}", serverUrl);
			return serverUrl;
		}

		internal static void RegisterToolboxToolMarketplace(IServiceCollection services, DeploySettings settings)
		{
			if (settings.ToolOwnedTools.HasValue && settings.ToolOwnedTools.Value.ValueKind != JsonValueKind.Null)
			{
				services.AddSingleton<IToolMarketplace>(provider => new ToolboxToolMarketplace(settings, provider.GetRequiredService<ILogger<ToolboxToolMarketplace>>()));
			}
		}

		internal static RuntimeFeatures GetRuntimeFeatures(DeploySettings settings, bool isWindows, bool isLinux = false)
		{
			return new RuntimeFeatures(
				settings.SelfUpdate.Enabled && settings.SelfUpdate.IsSupported(isWindows, isLinux),
				settings.HordeAgent.Enabled && isWindows,
				settings.GitHubMarketplace.Enabled && isWindows,
				settings.UnrealGameSyncMarketplace.Enabled && isWindows);
		}

		internal static string GetAppVersion()
			=> GetAppVersion(AppContext.BaseDirectory, Program.Update?.CurrentVersionString);

		internal static string GetAppVersion(string appDirectory, string? currentUpdateVersion)
			=> currentUpdateVersion
				?? SelfUpdateState.ReadVersion(new DirectoryReference(appDirectory))
				?? "unknown";

		internal static void ApplyTheme(AppTheme theme)
		{
			Application? app = Current;
			if (app == null)
			{
				return;
			}

			FluentAvaloniaTheme? faTheme = app.Styles.OfType<FluentAvaloniaTheme>().FirstOrDefault();
			if (faTheme == null)
			{
				return;
			}

			faTheme.PreferUserAccentColor = true;
			if (theme == AppTheme.System)
			{
				faTheme.PreferSystemTheme = true;
				app.RequestedThemeVariant = ThemeVariant.Default;
			}
			else
			{
				faTheme.PreferSystemTheme = false;
				app.RequestedThemeVariant = theme == AppTheme.Dark ? ThemeVariant.Dark : ThemeVariant.Light;
			}
		}

		/// <inheritdoc/>
		public async ValueTask DisposeAsync()
		{
			await RecordAppClosedAsync();
			if (Volatile.Read(ref _desktopLifetimeCompleted) != 0)
			{
				_telemetrySessionState.Complete();
			}

			if (_settingsThreadStop != null)
			{
				_settingsThreadStop.Set();
				_settingsThread?.Join();
				_settingsThreadStop.Dispose();
				_settingsThreadStop = null;
			}
			if (_activatableLifetime != null)
			{
				_activatableLifetime.Activated -= OnActivated;
				_activatableLifetime = null;
			}
			_instanceSignals?.Dispose();
			_instanceSignals = null;
			await _serviceProvider.DisposeAsync();
		}

		internal void MarkDesktopLifetimeCompleted()
		{
			Volatile.Write(ref _desktopLifetimeCompleted, 1);
		}

		/// <inheritdoc/>
		public override void Initialize()
		{
			AvaloniaXamlLoader.Load(this);

			ApplyTheme(_generalConfig.Current.Theme);

			_normalIcon = (WindowIcon)Resources["StatusNormal"]!;
			_busyIcon = (WindowIcon)Resources["StatusBusy"]!;
			_pausedIcon = (WindowIcon)Resources["StatusPaused"]!;
			_errorIcon = (WindowIcon)Resources["StatusError"]!;
			TrayIcon.GetIcons(this)![0].ToolTipText = _preReleaseViewModel.WindowTitle;

			// Receive signals before starting services, so ones sent while they start wait for the event loop. On Linux and macOS a
			// signal sent before the socket exists is lost, unlike a named event on Windows.
			_instanceSignals = CreateInstanceSignalReceiver();
			if (OperatingSystem.IsMacOS())
			{
				_activatableLifetime = TryGetFeature(typeof(IActivatableLifetime)) as IActivatableLifetime;
				if (_activatableLifetime != null)
				{
					_activatableLifetime.Activated += OnActivated;
				}
				else
				{
					_logger.LogWarning("macOS app activation is unavailable, so links will not open in Unreal Toolbox.");
				}
				// Queued for the running loop, after Avalonia has set up NSApp, and before the catalog, so a recovery launch does it too.
				Dispatcher.UIThread.Post(DisableRelaunchOnLogin);
				if (_launchToolsDeferred)
				{
					// The idle job runs once the loop has started, so the grace period does not start while services start.
					Dispatcher.UIThread.Post(() => DispatcherTimer.RunOnce(OpenDeferredLaunchTools, s_macLaunchToolsDelay), DispatcherPriority.ApplicationIdle);
				}
			}

			try
			{
				StartCatalogServices();
			}
			catch (ZeroFilledCatalogException exception)
			{
				_catalogRecoveryFile = exception.File;
				TrayIcon.GetIcons(this)![0].IsVisible = false;
				_logger.LogWarning("The saved tool catalog contains only zero bytes. Waiting for recovery confirmation");
			}

			_settingsThreadStop = new ManualResetEvent(false);
			_settingsThread = new Thread(WaitForEvents);
			_settingsThread.Start();

			_logger.LogInformation("Unreal Toolbox initialized");
		}

		void StartCatalogServices()
		{
			// Load persisted state before starting plugins or background cleanup.
			ToolCatalog toolCatalog = _serviceProvider.GetRequiredService<ToolCatalog>();
			StartTrayServices();
			ToolExtensionCatalog toolExtensionCatalog = _serviceProvider.GetRequiredService<ToolExtensionCatalog>();
			toolExtensionCatalog.Start();
			StartMetadataServices();

			RefreshPlugins(refreshToolExtensions: false);
			UpdateMenu();
			UpdateStatusMainThread();

			toolCatalog.OnItemsChanged += UpdateMenu;
			toolCatalog.StartupTraceParent = _startupTrace;
			toolCatalog.Start();
			ObserveStartupCompletion(toolCatalog);
			_serviceProvider.GetService<ToolUpdateServer>()?.Start();

			ToolboxNotificationManager notificationManager = _serviceProvider.GetRequiredService<ToolboxNotificationManager>();
			notificationManager.OnToolNoticeActivated += OnToolNoticeActivated;
			notificationManager.Start();
			StartAiSettingsMonitoring();
			_serviceProvider.GetRequiredService<ToolNoticeService>().Start();

			SelfUpdateService? selfUpdateService = _serviceProvider.GetService<SelfUpdateService>();
			if (selfUpdateService != null)
			{
				selfUpdateService.OnUpdateReady += UpdateReady;
				selfUpdateService.Start();
			}

			RegisterProtocolHandlers();
			RegisterToolUpdateCli();
		}

		void RegisterToolUpdateCli()
		{
			if (!OperatingSystem.IsWindows())
			{
				return;
			}
			string cliPath = Path.Combine(AppContext.BaseDirectory, "cli", "UnrealToolbox.Cli.exe");
			if (!File.Exists(cliPath))
			{
				_logger.LogWarning("Tool update CLI is missing from the Toolbox deployment");
				return;
			}
			try
			{
				using RegistryKey key = Registry.CurrentUser.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\App Paths\UnrealToolbox.Cli.exe");
				key.SetValue(null, cliPath, RegistryValueKind.String);
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or System.Security.SecurityException)
			{
				_logger.LogWarning(exception, "Unable to register the tool update CLI for this user");
			}
		}

		void RecordAppProcessStarted()
		{
			Dictionary<string, object?> properties = new Dictionary<string, object?>
			{
				["os"] = GetOsName(),
				["platformRid"] = PlatformRidHelper.HostPlatformRids.FirstOrDefault(x => x != "any") ?? "any",
			};
			if (_previousSessionEndedCleanly.HasValue)
			{
				properties["previousSessionEndedCleanly"] = _previousSessionEndedCleanly.Value;
			}
			if (_previousSessionEndedCleanly == false && _telemetrySessionState.PreviousTelemetrySessionId != null)
			{
				properties["previousTelemetrySessionId"] = _telemetrySessionState.PreviousTelemetrySessionId;
			}

			IToolboxTelemetry telemetry = _serviceProvider.GetRequiredService<IToolboxTelemetry>();
			telemetry.Record(_telemetryEventBuilder.Create(ToolboxTelemetryEventNames.AppProcessStarted, properties));
		}

		static string GetOsName()
		{
			if (OperatingSystem.IsWindows())
			{
				return "windows";
			}
			if (OperatingSystem.IsMacOS())
			{
				return "macos";
			}
			if (OperatingSystem.IsLinux())
			{
				return "linux";
			}

			return "unknown";
		}

		void ObserveStartupCompletion(ToolCatalog toolCatalog)
		{
			_ = toolCatalog.InitialRefreshTask.ContinueWith(task =>
			{
				ToolCatalogRefreshSummary summary;
				if (task.IsCompletedSuccessfully)
				{
					summary = task.Result;
				}
				else if (task.IsCanceled)
				{
					summary = ToolCatalogRefreshSummary.Skipped;
				}
				else
				{
					summary = ToolCatalogRefreshSummary.Failed(ToolboxTelemetryErrorKind.Unknown);
				}

				_startupTrace?.SetOutcome(summary.StartupCatalogState.ToString(),
					summary.StartupCatalogState == ToolboxTelemetryStartupCatalogState.Success ? Sentry.SpanStatus.Ok : Sentry.SpanStatus.Unavailable);
				_startupTrace?.Dispose();
				RecordAppStartupCompleted(summary);
			}, TaskScheduler.Default);
		}

		void RecordAppStartupCompleted(ToolCatalogRefreshSummary catalogSummary)
		{
			if (Volatile.Read(ref _appClosedTelemetryRecorded) != 0)
			{
				return;
			}

			Dictionary<string, object?> properties = new Dictionary<string, object?>
			{
				["durationMs"] = Math.Max(0, (long)(DateTimeOffset.UtcNow - _startTimeUtc).TotalMilliseconds),
				["startupCatalogState"] = catalogSummary.StartupCatalogState,
				["startupFailureKind"] = catalogSummary.ErrorKind,
				["enabledPlugins"] = _serviceProvider.GetServices<IToolboxPlugin>().Select(plugin => plugin.GetType().Name).ToArray(),
				["enabledSources"] = _serviceProvider.GetServices<IToolMarketplace>().Select(marketplace => marketplace.GetType().Name).ToArray(),
			};

			IToolboxTelemetry telemetry = _serviceProvider.GetRequiredService<IToolboxTelemetry>();
			telemetry.Record(_telemetryEventBuilder.Create(ToolboxTelemetryEventNames.AppStartupCompleted, properties));
			if (catalogSummary.StartupCatalogState != ToolboxTelemetryStartupCatalogState.Success)
			{
				_ = telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
			}
		}

		async Task RecordAppClosedAsync()
		{
			if (Interlocked.Exchange(ref _appClosedTelemetryRecorded, 1) != 0)
			{
				return;
			}

			Dictionary<string, object?> properties = new Dictionary<string, object?>
			{
				["uptimeSeconds"] = Math.Max(0, (long)(DateTimeOffset.UtcNow - _startTimeUtc).TotalSeconds),
				["shutdownReason"] = Volatile.Read(ref _desktopLifetimeCompleted) != 0 ? "normal" : "abnormal",
				["pendingUpdateOnClose"] = Program.Update?.IsUpdatePending() ?? false,
			};

			IToolboxTelemetry telemetry = _serviceProvider.GetRequiredService<IToolboxTelemetry>();
			telemetry.Record(_telemetryEventBuilder.Create(ToolboxTelemetryEventNames.AppClosed, properties));
			await telemetry.FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
		}

		void RegisterProtocolHandlers()
		{
			List<string> protocols = new List<string>();
			foreach (IToolboxPlugin plugin in _serviceProvider.GetServices<IToolboxPlugin>())
			{
				protocols.AddRange(plugin.UrlProtocols);
			}

			if (OperatingSystem.IsWindows())
			{
				RegisterProtocolHandlers(protocols, RegisterProtocol, _logger);
			}
			else if (OperatingSystem.IsLinux())
			{
				string assemblyFile = Assembly.GetExecutingAssembly().Location;
				string? dotNetRoot = Environment.GetEnvironmentVariable("DOTNET_ROOT");
				IReadOnlyList<string> launchCommand = XdgUrlSchemes.GetLaunchCommand(assemblyFile, Environment.ProcessPath, dotNetRoot, Program.DataDirOverride?.FullName);
				string appEntryAssemblyFile = GetAppEntryAssemblyFile(assemblyFile, Program.Update?.InstalledApp);
				IReadOnlyList<string> appEntryCommand = appEntryAssemblyFile == assemblyFile ? launchCommand : XdgUrlSchemes.GetLaunchCommandFor(appEntryAssemblyFile, assemblyFile, Environment.ProcessPath, dotNetRoot);
				// Registration waits for xdg-mime processes, so keep it off the startup path.
				_ = Task.Run(() =>
				{
					RegisterProtocolHandlers(protocols, protocol => XdgUrlSchemes.Register(protocol, launchCommand, _logger), _logger);
					// A copy with its own data directory is a test or side-by-side install, so it leaves the menu and login entries to the main one.
					if (Program.DataDirOverride == null)
					{
						XdgAppEntries.Register(appEntryCommand, Program.DataDir, () => AssetLoader.Open(new Uri("avares://UnrealToolbox/Resources/Toolbox.png")), _logger);
					}
				});
			}
			else if (OperatingSystem.IsMacOS())
			{
				// macOS registers the schemes from the app bundle's Info.plist when the bundle is installed. The login item is written here;
				// Register skips copies with their own data directory and logs why it skips any copy.
				_ = Task.Run(() =>
				{
					try
					{
						MacLoginItem.Register(Program.DataDir, _logger);
					}
					catch (Exception ex)
					{
						// Nothing observes this task, so log what Register does not handle itself.
						_logger.LogWarning(ex, "Unable to add Unreal Toolbox to login items");
					}
				});
			}
		}

		// After a self-update this process runs from the update folder. The menu and login entries start the installed copy instead, as the
		// Windows installer's shortcuts do, so it promotes the next update, and a copy replaced by hand is still the one that starts.
		internal static string GetAppEntryAssemblyFile(string assemblyFile, string? installedAssemblyFile)
			=> installedAssemblyFile != null && File.Exists(installedAssemblyFile) ? installedAssemblyFile : assemblyFile;

		[SupportedOSPlatform("windows")]
		static void RegisterProtocol(string protocol)
		{
			string exeFile = Path.ChangeExtension(Assembly.GetExecutingAssembly().Location, ".exe");
			using (RegistryKey baseKey = Registry.CurrentUser.CreateSubKey($"SOFTWARE\\Classes\\{protocol}"))
			{
				baseKey.SetValue(null, $"URL:{protocol} protocol");
				baseKey.SetValue("URL Protocol", "");

				using (RegistryKey iconKey = baseKey.CreateSubKey("DefaultIcon"))
				{
					iconKey.SetValue(null, $"\"{exeFile}\",0");
				}

				using (RegistryKey commandKey = baseKey.CreateSubKey("shell\\open\\command"))
				{
					commandKey.SetValue(null, GetProtocolCommand(exeFile));
				}
			}
		}

		// The URL comes last, after the end-of-options marker, so a URL that escapes its quotes cannot add options.
		internal static string GetProtocolCommand(string exeFile) => $"\"{exeFile}\" -quiet {Program.EndOfOptions} \"%1\"";

		internal static void RegisterProtocolHandlers(IEnumerable<string> protocols, Action<string> registerProtocol, ILogger logger)
		{
			HashSet<string> registered = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (string protocol in protocols)
			{
				// UrlProtocols is plugin-supplied and crosses into a registry write, so a malformed
				// scheme is skipped rather than interpolated into the subkey path. First plugin to
				// declare a scheme wins, matching the first-match URL routing.
				if (!IsValidUrlScheme(protocol))
				{
					logger.LogWarning("Skipping invalid URL protocol scheme '{Protocol}' declared by a plugin.", protocol);
					continue;
				}
				if (!registered.Add(protocol))
				{
					continue;
				}

				try
				{
					registerProtocol(protocol);
				}
				catch (Exception ex) when (ex is ArgumentException or IOException or UnauthorizedAccessException or System.Security.SecurityException)
				{
					logger.LogWarning(ex, "Unable to register URL protocol scheme '{Protocol}'.", protocol);
				}
			}
		}

		// A valid custom URL scheme: a letter followed by letters, digits, '+', '-', or '.' (RFC 3986 scheme
		// syntax). Excludes empty/whitespace and path separators that would escape the intended subkey.
		internal static bool IsValidUrlScheme(string scheme) => Uri.CheckSchemeName(scheme);

		InstanceSignalReceiver CreateInstanceSignalReceiver()
		{
			List<string> names = new List<string> { Program.CloseEventName, Program.RefreshEventName, Program.SettingsEventName, Program.CommandEventName, Program.ToolsEventName };
			if (_ugsMarketplaceEnabled)
			{
				names.Add(Program.ToolsUgsEventName);
			}

			InstanceSignalReceiver signals = new InstanceSignalReceiver(names, OperatingSystem.IsWindows(), Program.SignalSocketFile, _logger);
			if (!OperatingSystem.IsWindows())
			{
				// Named events stay set until this instance opens them, including the ones this process set while it started, such as
				// opening Tools. Local events start clear, so replay those, and run any commands queued before this instance was listening.
				(IReadOnlyList<string> replay, bool toolsDeferred) = SplitStartupSignals(InstanceSignal.TakeUndelivered().Append(Program.CommandEventName).ToList(), OperatingSystem.IsMacOS());
				signals.Set(replay);
				_launchToolsDeferred = toolsDeferred;
			}
			return signals;
		}

		static readonly TimeSpan s_macLaunchToolsDelay = TimeSpan.FromSeconds(1);

		/// <summary>
		/// Splits the signals replayed at startup into the ones to set now and whether opening Tools waits. macOS starts the app with no
		/// arguments for a link, so a link launch looks like a normal one; Tools waits briefly in case the link's Apple Event follows.
		/// </summary>
		internal static (IReadOnlyList<string> Replay, bool ToolsDeferred) SplitStartupSignals(IReadOnlyList<string> undelivered, bool isMacOS)
		{
			if (!isMacOS || !undelivered.Contains(Program.ToolsEventName, StringComparer.Ordinal))
			{
				return (undelivered, false);
			}
			return (undelivered.Where(x => !String.Equals(x, Program.ToolsEventName, StringComparison.Ordinal)).ToList(), true);
		}

		internal static bool ShouldOpenDeferredTools(bool urlActivationReceived) => !urlActivationReceived;

		void OpenDeferredLaunchTools()
		{
			if (ShouldOpenDeferredTools(_urlActivationReceived))
			{
				_logger.LogInformation("Opening Tools after launch");
				_instanceSignals?[Program.ToolsEventName].Set();
			}
			else
			{
				_logger.LogInformation("Not opening Tools: launched for a link");
			}
		}

		// A copy in an app bundle outside a disk image and App Translocation is not relaunched by "Reopen windows when logging back in",
		// which would start it without -quiet and open Tools. Its login item, or the user choosing to start it, starts it instead.
		internal static bool ShouldDisableRelaunchOnLogin(string? processPath) => MacLoginItem.GetLocationSkipReason(processPath) == null;

		void DisableRelaunchOnLogin()
		{
			try
			{
				if (ShouldDisableRelaunchOnLogin(Environment.ProcessPath) && MacApplication.DisableRelaunchOnLogin(_logger))
				{
					_logger.LogInformation("Disabled relaunch on login");
				}
			}
			catch (Exception ex)
			{
				// This runs on the UI thread, where an exception would end the app.
				_logger.LogWarning(ex, "Unable to disable relaunch on login");
			}
		}

		// macOS sends links for the schemes in Build/Mac/Info.plist.template to the running app as Apple Events
		// rather than starting another process with the URL as an argument. Opening the app again while it runs is a Reopen.
		void OnActivated(object? sender, ActivatedEventArgs e)
		{
			if (e.Kind == ActivationKind.Reopen)
			{
				_logger.LogInformation("macOS asked Unreal Toolbox to reopen");
			}
			else if (e.Kind == ActivationKind.OpenUri && e is ProtocolActivatedEventArgs uriActivation)
			{
				_urlActivationReceived = true;
				_logger.LogInformation("Received a {Scheme} link from macOS", uriActivation.Uri.Scheme);
			}

			string? signal = GetActivationSignal(e);
			if (signal != null)
			{
				_instanceSignals?[signal].Set();
			}

			Command? command = GetActivationCommand(e);
			if (command != null)
			{
				// This runs on the UI thread, where an exception would end the app.
				try
				{
					CommandHelper.Enqueue(command);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					_logger.LogError(ex, "Unable to queue link {Url}", command.Argument);
					return;
				}
				_instanceSignals?[Program.CommandEventName].Set();
			}
		}

		internal static Command? GetActivationCommand(ActivatedEventArgs e)
		{
			if (e.Kind == ActivationKind.OpenUri && e is ProtocolActivatedEventArgs protocolActivation)
			{
				return new Command { Type = CommandType.OpenUrl, Argument = protocolActivation.Uri.OriginalString };
			}
			return null;
		}

		// Opening the app again from Finder, Launchpad or Spotlight while it runs opens Tools, as a second launch does on Windows and Linux.
		internal static string? GetActivationSignal(ActivatedEventArgs e)
			=> e.Kind == ActivationKind.Reopen ? Program.ToolsEventName : null;

		private void WaitForEvents()
		{
			InstanceSignalReceiver signals = _instanceSignals!;
			EventWaitHandle closeEvent = signals[Program.CloseEventName];
			EventWaitHandle refreshEvent = signals[Program.RefreshEventName];
			EventWaitHandle settingsEvent = signals[Program.SettingsEventName];
			EventWaitHandle commandEvent = signals[Program.CommandEventName];
			EventWaitHandle toolsEvent = signals[Program.ToolsEventName];
			EventWaitHandle? toolsUgsEvent = _ugsMarketplaceEnabled ? signals[Program.ToolsUgsEventName] : null;

			List<WaitHandle> waitHandles = new List<WaitHandle>();
			waitHandles.Add(closeEvent);
			waitHandles.Add(refreshEvent);
			waitHandles.Add(settingsEvent);
			waitHandles.Add(commandEvent);

			int toolsEventIndex = waitHandles.Count;
			waitHandles.Add(toolsEvent);

			int toolsUgsEventIndex = -1;
			if (toolsUgsEvent != null)
			{
				toolsUgsEventIndex = waitHandles.Count;
				waitHandles.Add(toolsUgsEvent);
			}

			int stopIndex = waitHandles.Count;
			waitHandles.Add(_settingsThreadStop!);

			WaitHandle[] handleArray = waitHandles.ToArray();
			for (; ; )
			{
				int index = WaitHandle.WaitAny(handleArray);
				if (index == stopIndex)
				{
					break;
				}
				Dispatcher.UIThread.Post(() =>
				{
					if (_catalogRecoveryFile != null)
					{
						_catalogRecoveryWindow?.HandleEvent(closeRequested: index == 0, eventToReplay: (EventWaitHandle)handleArray[index]);
						return;
					}
					if (index == 0)
					{
						CloseMainThread();
					}
					else if (index == 1)
					{
						RefreshPlugins();
					}
					else if (index == 2)
					{
						OpenSettings();
					}
					else if (index == 3)
					{
						ExecuteCommands();
					}
					else if (index == toolsEventIndex)
					{
						OpenToolboxPage(ToolboxPage.Tools);
					}
					else if (index == toolsUgsEventIndex)
					{
						OpenToolsForUgs();
					}
				});
			}
		}

		void CloseMainThread()
		{
			bool deferred = false;
			TryDeferTrayShutdown(ref deferred);
			if (deferred)
			{
				return;
			}
			CloseTrayPanel();
			((IClassicDesktopStyleApplicationLifetime)ApplicationLifetime!).Shutdown();
		}

		void ExecuteCommands()
		{
			List<Command> commands = CommandHelper.DequeueAll();
			foreach (Command command in commands)
			{
				try
				{
					ExecuteCommand(command);
				}
				catch (Exception ex)
				{
					_logger.LogError(ex, "Error executing command: {Message}", ex.Message);
				}
			}
		}

		void ExecuteCommand(Command command)
		{
			if (command.Type == CommandType.OpenUrl)
			{
				Uri url = new Uri(command.Argument!);
				foreach (IToolboxPlugin plugin in _serviceProvider.GetServices<IToolboxPlugin>())
				{
					if (plugin.HandleUrl(url))
					{
						break;
					}
				}
			}
		}

		private void UpdateReady()
		{
			Dispatcher.UIThread.Post(() => UpdateReadyMainThread());
		}

		void UpdateReadyMainThread()
		{
			UpdateMenu();
			SelfUpdateState? selfUpdate = Program.Update;
			string? updateDeploymentId = selfUpdate?.UpdateVersion;
			if (!TryBeginUpdatePrompt(updateDeploymentId, _promptedUpdateVersions, _promptingUpdateVersions))
			{
				return;
			}

			string updateVersion = GetAppVersion(selfUpdate!.UpdateDir.FullName, null);
			ToolboxNotificationManager notificationManager = _serviceProvider.GetRequiredService<ToolboxNotificationManager>();
			_ = ShowUpdatePromptAsync(updateDeploymentId!, updateVersion, notificationManager);
		}

		async Task ShowUpdatePromptAsync(string updateDeploymentId, string updateVersion, ToolboxNotificationManager notificationManager)
		{
			bool notificationShown = false;
			try
			{
				notificationShown = await notificationManager.ShowUpdateReadyNotificationAsync(updateVersion, RequestUpdateRestart);
			}
			catch (OperationCanceledException)
			{
				_logger.LogDebug("Self-update notification was canceled during shutdown");
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to show self-update notification for {UpdateVersion}", updateVersion);
			}
			finally
			{
				CompleteUpdatePrompt(updateDeploymentId, notificationShown, _promptedUpdateVersions, _promptingUpdateVersions);
			}
		}

		internal static bool TryBeginUpdatePrompt(string? updateVersion, ISet<string> promptedUpdateVersions, ISet<string> promptingUpdateVersions)
		{
			return !String.IsNullOrEmpty(updateVersion)
				&& !promptedUpdateVersions.Contains(updateVersion)
				&& promptingUpdateVersions.Add(updateVersion);
		}

		internal static void CompleteUpdatePrompt(string updateVersion, bool notificationShown, ISet<string> promptedUpdateVersions, ISet<string> promptingUpdateVersions)
		{
			promptingUpdateVersions.Remove(updateVersion);
			if (notificationShown)
			{
				promptedUpdateVersions.Add(updateVersion);
			}
		}

		void RequestUpdateRestart()
		{
			if (!Dispatcher.UIThread.CheckAccess())
			{
				Dispatcher.UIThread.Post(RequestUpdateRestart);
				return;
			}
			SelfUpdateService? selfUpdateService = _serviceProvider.GetService<SelfUpdateService>();
			if (selfUpdateService == null)
			{
				return;
			}

			_ = RequestUpdateRestartAsync(selfUpdateService);
		}

		async Task RequestUpdateRestartAsync(SelfUpdateService selfUpdateService)
		{
			try
			{
				if (!await selfUpdateService.PrepareRestartAsync(CancellationToken.None) || !Program.RequestUpdateRestart())
				{
					return;
				}

				_logger.LogInformation("Restarting to install update {UpdateVersion}", Program.Update?.UpdateVersion);
				CloseMainThread();
			}
			catch (OperationCanceledException)
			{
				_logger.LogDebug("Self-update restart was canceled during shutdown");
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Unable to restart Unreal Toolbox for a pending update");
			}
		}

		internal static NativeMenu GetOrCreateTrayMenu(TrayIcon trayIcon)
		{
			NativeMenu? contextMenu = trayIcon.Menu;
			if (contextMenu == null)
			{
				contextMenu = new NativeMenu();
				trayIcon.Menu = contextMenu;
			}
			return contextMenu;
		}

		private void UpdateMenu()
		{
			SelfUpdateViewModel? selfUpdateViewModel = _serviceProvider.GetService<SelfUpdateViewModel>();
			if (selfUpdateViewModel != null)
			{
				selfUpdateViewModel.IsUpdateAvailable = Program.Update?.IsUpdatePending() == true;
			}

			NativeMenuItem settingsMenuItem = new NativeMenuItem("Settings...");
			settingsMenuItem.Click += TrayIcon_Settings;

			NativeMenuItem exitMenuItem = new NativeMenuItem("Exit");
			exitMenuItem.Click += TrayIcon_Exit;

			TrayIcon trayIcon = TrayIcon.GetIcons(this)![0];
			NativeMenu contextMenu = GetOrCreateTrayMenu(trayIcon);
			contextMenu.Items.Clear();
			AddTrayPanelMenuItems(contextMenu);

			foreach (IToolboxPlugin plugin in _serviceProvider.GetServices<IToolboxPlugin>())
			{
				plugin.PopulateContextMenu(contextMenu);
			}

			if (contextMenu.Items.Count > 0)
			{
				contextMenu.Items.Add(new NativeMenuItemSeparator());
			}

			contextMenu.Items.Add(settingsMenuItem);
			AddUpdateMenuItem(contextMenu, Program.Update?.UpdateVersion, (_, _) => RequestUpdateRestart());
			contextMenu.Items.Add(exitMenuItem);
		}

		internal static void AddUpdateMenuItem(NativeMenu menu, string? updateVersion, EventHandler restartRequested)
		{
			if (String.IsNullOrEmpty(updateVersion))
			{
				return;
			}

			NativeMenuItem updateMenuItem = new NativeMenuItem("Update and Restart");
			updateMenuItem.Click += restartRequested;
			menu.Items.Add(updateMenuItem);
		}

		private void RefreshPlugins(bool refreshToolExtensions = true)
		{
			if (refreshToolExtensions)
			{
				_serviceProvider.GetRequiredService<ToolExtensionCatalog>().RequestUpdate();
			}

			bool update = false;
			foreach (IToolboxPlugin plugin in _serviceProvider.GetServices<IToolboxPlugin>())
			{
				update |= plugin.Refresh();
			}
			if (update)
			{
				UpdateMenu();
				_settingsWindow?.Refresh();
			}
		}

		private void TrayIcon_Click(object? sender, EventArgs e)
		{
			RefreshPlugins();
			bool handled = false;
			TryOpenTrayPanel(ref handled);
			if (!handled)
			{
				OpenToolboxPage(ToolboxPage.Tools);
			}
		}

		private void TrayIcon_Settings(object? sender, EventArgs e)
		{
			OpenToolboxPage(ToolboxPage.GeneralSettings);
		}

		private void OpenSettings()
		{
			OpenToolboxPage(ToolboxPage.GeneralSettings);
		}

		/// <inheritdoc/>
		public void OpenToolboxPage(ToolboxPage page)
		{
			if (Dispatcher.UIThread.CheckAccess())
			{
				OpenToolboxPageMainThread(page);
			}
			else
			{
				Dispatcher.UIThread.Post(() => OpenToolboxPageMainThread(page));
			}
		}

		/// <inheritdoc/>
		public void OpenToolsForUgs()
		{
			if (Dispatcher.UIThread.CheckAccess())
			{
				OpenToolsForUgsMainThread();
			}
			else
			{
				Dispatcher.UIThread.Post(OpenToolsForUgsMainThread);
			}
		}

		/// <inheritdoc/>
		public void OpenTool(IToolCatalogItem item)
		{
			if (Dispatcher.UIThread.CheckAccess())
			{
				OpenToolMainThread(item);
			}
			else
			{
				Dispatcher.UIThread.Post(() => OpenToolMainThread(item));
			}
		}

		/// <inheritdoc/>
		public async Task<bool> CloseToolAsync(IToolCatalogItem item, CancellationToken cancellationToken = default)
			=> await Dispatcher.UIThread.InvokeAsync(async () =>
			{
				cancellationToken.ThrowIfCancellationRequested();
				OpenToolMainThread(item);
				Window? owner = (ApplicationLifetime as IClassicDesktopStyleApplicationLifetime)?.Windows.FirstOrDefault(window => window.IsActive);
				if (owner == null)
				{
					_logger.LogWarning("Application close has no active Toolbox window for {ToolId}", item.Id);
					return false;
				}
				return await ToolsView.CloseToolAsync(owner, item, _logger, cancellationToken);
			});

		void OpenToolboxPageMainThread(ToolboxPage page)
		{
			if (page == ToolboxPage.Tools)
			{
				bool handled = false;
				TryOpenRestrictedTools(null, null, ref handled);
				if (handled)
				{
					return;
				}
			}

			if (_settingsWindow == null)
			{
				_settingsWindow = new SettingsWindow(_serviceProvider);
				_settingsWindow.Closed += SettingsWindow_Closed;
			}

			Program.BringWindowToFront(_settingsWindow);
			_settingsWindow.ShowPage(page);

			if (page == ToolboxPage.Tools)
			{
				_settingsWindow.FocusToolsSearch();
			}
		}

		void OpenToolsForUgsMainThread()
		{
			bool handled = false;
			TryOpenRestrictedTools(ToolSourceKind.UnrealGameSync, null, ref handled);
			if (handled)
			{
				return;
			}

			if (_settingsWindow == null)
			{
				_settingsWindow = new SettingsWindow(_serviceProvider);
				_settingsWindow.Closed += SettingsWindow_Closed;
			}

			_settingsWindow.ShowToolsForUgs();
			Program.BringWindowToFront(_settingsWindow);
			_settingsWindow.FocusToolsSearch();
		}

		void OpenToolMainThread(IToolCatalogItem item)
		{
			bool handled = false;
			TryOpenRestrictedTools(null, item, ref handled);
			if (handled)
			{
				return;
			}

			if (_settingsWindow == null)
			{
				_settingsWindow = new SettingsWindow(_serviceProvider);
				_settingsWindow.Closed += SettingsWindow_Closed;
			}

			_settingsWindow.ShowTool(item);
			Program.BringWindowToFront(_settingsWindow);
			_settingsWindow.FocusToolsSearch();
		}

		/// <inheritdoc/>
		public void OpenPluginSettings(Type pluginType)
		{
			if (Dispatcher.UIThread.CheckAccess())
			{
				OpenPluginSettingsMainThread(pluginType);
			}
			else
			{
				Dispatcher.UIThread.Post(() => OpenPluginSettingsMainThread(pluginType));
			}
		}

		void OpenPluginSettingsMainThread(Type pluginType)
		{
			if (_settingsWindow == null)
			{
				_settingsWindow = new SettingsWindow(_serviceProvider);
				_settingsWindow.Closed += SettingsWindow_Closed;
			}

			_settingsWindow.ShowPluginPage(pluginType);
			Program.BringWindowToFront(_settingsWindow);
		}

		/// <inheritdoc/>
		public IToolboxWindow ShowWindow(Control content, string title)
		{
			return Dispatcher.UIThread.CheckAccess()
				? ShowWindowMainThread(content, title)
				: Dispatcher.UIThread.Invoke(() => ShowWindowMainThread(content, title));
		}

		// One place owns Toolbox window chrome, so a plugin never news up a bare, unbranded Window.
		IToolboxWindow ShowWindowMainThread(Control content, string title)
		{
			Window window = new Window
			{
				Title = _preReleaseViewModel.GetWindowTitle(title),
				Icon = _normalIcon,
				// Minimum chrome padding so plugin content never sits flush against the window edges; content may add more.
				Padding = new Thickness(16),
				Content = content,
				SizeToContent = SizeToContent.WidthAndHeight,
				WindowStartupLocation = _settingsWindow != null ? WindowStartupLocation.CenterOwner : WindowStartupLocation.CenterScreen,
			};

			// Parent to the settings window when one is open (so it centers on it); otherwise a standalone top-level
			// (e.g. a deep link arriving with no window open).
			if (_settingsWindow != null)
			{
				window.Show(_settingsWindow);
			}
			else
			{
				window.Show();
			}

			Program.BringWindowToFront(window);
			return new ToolboxWindow(window);
		}

		internal sealed class ToolboxWindow : IToolboxWindow
		{
			readonly Window _window;
			public event Action? Closed;
			public ToolboxWindow(Window window)
			{
				_window = window;
				_window.Closed += (_, _) => Closed?.Invoke();
			}
			public void Activate() => RunOnUiThread(_window.Activate);
			public void Close() => RunOnUiThread(_window.Close);

			static void RunOnUiThread(Action action)
			{
				if (Dispatcher.UIThread.CheckAccess())
				{
					action();
				}
				else
				{
					Dispatcher.UIThread.Post(action);
				}
			}
		}

		private void SettingsWindow_Closed(object? sender, EventArgs e)
		{
			_settingsWindow = null;
		}

		/// <inheritdoc/>
		/// <exception cref="ArgumentException">The path is null or empty.</exception>
		/// <exception cref="FileNotFoundException">The path does not exist on disk.</exception>
		/// <exception cref="PlatformNotSupportedException">The current OS has no known file-browser dispatch.</exception>
		/// <exception cref="ProcessStartException">The OS file-browser process could not be started.</exception>
		public void RevealInFileBrowser(string path)
		{
			if (String.IsNullOrEmpty(path))
			{
				throw new ArgumentException("Path must not be null or empty.", nameof(path));
			}
			if (!File.Exists(path) && !Directory.Exists(path))
			{
				throw new FileNotFoundException($"Cannot reveal a path that does not exist: {path}", path);
			}

			bool isWindows = OperatingSystem.IsWindows();
			bool isMacOS = OperatingSystem.IsMacOS();
			if (!isWindows && !isMacOS && !OperatingSystem.IsLinux())
			{
				throw new PlatformNotSupportedException("Revealing a path in the file browser is not supported on this OS.");
			}

			_serviceProvider.GetRequiredService<IProcessRunner>().Start(CreateRevealLaunch(path, isWindows, isMacOS));
		}

		internal static DetachedLaunch CreateRevealLaunch(string path, bool isWindows, bool isMacOS)
		{
			string fileBrowser = isWindows ? "explorer.exe" : isMacOS ? "open" : "xdg-open";
			// A trailing separator survives .NET's argv-escaping as a doubled backslash, which explorer.exe's own
			// command-line parser (not CommandLineToArgvW) mishandles by silently falling back to a default folder.
			string target = Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));
			if (!File.Exists(target))
			{
				return new DetachedLaunch(fileBrowser, new[] { target });
			}
			if (isWindows)
			{
				// Keep the switch separate so .NET quotes only the path for Explorer's command-line parser.
				return new DetachedLaunch(fileBrowser, new[] { "/select,", target });
			}
			if (isMacOS)
			{
				return new DetachedLaunch(fileBrowser, new[] { "-R", target });
			}
			return new DetachedLaunch(fileBrowser, new[] { Path.GetDirectoryName(target)! });
		}

		private void TrayIcon_Exit(object? sender, EventArgs e)
		{
			ExitApplication();
		}

		/// <inheritdoc/>
		public void UpdateStatus()
		{
			Dispatcher.UIThread.Post(() => UpdateStatusMainThread());
		}

		/// <inheritdoc/>
		public void ExitApplication()
		{
			if (Dispatcher.UIThread.CheckAccess())
			{
				CloseMainThread();
			}
			else
			{
				Dispatcher.UIThread.Post(CloseMainThread);
			}
		}

		private void UpdateStatusMainThread()
		{
			TrayAppPluginState state = TrayAppPluginState.Undefined;
			List<string> messages = new List<string>();

			foreach (IToolboxPlugin plugin in _serviceProvider.GetServices<IToolboxPlugin>())
			{
				ToolboxPluginStatus status = plugin.GetStatus();

				if (status.State >= state)
				{
					if (status.State > state)
					{
						messages.Clear();
						state = status.State;
					}
					if (status.Message != null)
					{
						messages.Add(status.Message);
					}
				}
			}

			TrayIcon trayIcon = TrayIcon.GetIcons(this)![0];
			WindowIcon? icon = state switch
			{
				TrayAppPluginState.Busy => _busyIcon,
				TrayAppPluginState.Paused => _pausedIcon,
				TrayAppPluginState.Error => _errorIcon,
				_ => _normalIcon
			};
			ComposeTrayPanelStatus(ref icon, messages);
			trayIcon.Icon = icon;
			trayIcon.ToolTipText = messages.Count == 0
				? _preReleaseViewModel.WindowTitle
				: $"{_preReleaseViewModel.WindowTitle}\n{String.Join("\n", messages)}";
		}
	}
}
