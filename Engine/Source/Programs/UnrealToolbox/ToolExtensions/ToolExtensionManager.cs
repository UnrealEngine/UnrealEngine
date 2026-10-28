// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Default Tool Extension manager.
	/// </summary>
	class ToolExtensionManager : IToolExtensionManager
	{
		readonly IReadOnlyList<IToolExtensionProvider> _providers;
		readonly IToolExtensionProcessRunner _processRunner;
		readonly ToolExtensionHostRegistry _hostRegistry;
		readonly ToolboxSentry _sentry;

		public ToolExtensionManager(IEnumerable<IToolExtensionProvider> providers, IToolExtensionProcessRunner processRunner, ToolExtensionHostRegistry hostRegistry, ToolboxSentry? sentry = null)
		{
			_providers = providers.ToArray();
			_processRunner = processRunner;
			_hostRegistry = hostRegistry;
			_sentry = sentry ?? ToolboxSentry.Disabled;
		}

		public static ToolExtensionManager CreateDefault(ILoggerFactory loggerFactory, ToolExtensionsDeploySettings? deploySettings = null, ToolboxSentry? sentry = null)
		{
			ToolExtensionProcessRunner processRunner = new ToolExtensionProcessRunner(loggerFactory.CreateLogger<ToolExtensionProcessRunner>());
			JsonToolExtensionInstallStateStore installStateStore = new JsonToolExtensionInstallStateStore(FileReference.Combine(Program.DataDir, "ToolExtensions.json"));
			deploySettings ??= ReadDeploySettings().ToolExtensions;
			ToolExtensionHostRegistry hostRegistry = ToolExtensionHostRegistry.Create(deploySettings);
			return new ToolExtensionManager(new IToolExtensionProvider[]
			{
				new ConfiguredToolExtensionProvider(processRunner, installStateStore, hostRegistry.Hosts, loggerFactory.CreateLogger<ConfiguredToolExtensionProvider>(), deploySettings),
			}, processRunner, hostRegistry, sentry);
		}

		public bool CanInstall(ToolExtensionInfo extension)
			=> _providers.Any(provider => provider.CanInstall(extension));

		public bool CanUninstall(ToolExtensionInfo extension)
			=> _providers.Any(provider => provider.CanUninstall(extension));

		public bool CanInstallHost(ToolExtensionInfo extension)
			=> TryGetHostSetupUrl(extension, out _);

		public ToolExtensionHostInfo? GetHostInfo(ToolExtensionInfo extension)
			=> _hostRegistry.Find(extension.Host);

		public Task<ToolExtensionState> GetStateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
		{
			IToolExtensionProvider? provider = _providers.FirstOrDefault(x => x.CanInstall(extension));
			if (provider == null)
			{
				return Task.FromResult(ToolExtensionState.ProviderUnavailable("No provider available."));
			}
			return provider.GetStateAsync(extension, cancellationToken);
		}

		public void InvalidateStateCache()
		{
			foreach (IToolExtensionProvider provider in _providers)
			{
				provider.InvalidateStateCache();
			}
		}

		public Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
		{
			return RunActionAsync(extension, "install", token =>
			{
				IToolExtensionProvider? provider = _providers.FirstOrDefault(x => x.CanInstall(extension));
				return provider == null
					? Task.FromResult(new ToolExtensionInstallResult(false, "No provider available.") { ErrorKind = ToolboxTelemetryErrorKind.MissingHost })
					: provider.InstallAsync(extension, token);
			}, cancellationToken);
		}

		public Task<ToolExtensionInstallResult> SignInAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
		{
			IToolExtensionProvider? provider = _providers.FirstOrDefault(x => x.CanInstall(extension));
			return provider == null
				? Task.FromResult(new ToolExtensionInstallResult(false, "No sign-in provider available.") { ErrorKind = ToolboxTelemetryErrorKind.MissingHost })
				: provider.SignInAsync(extension, cancellationToken);
		}

		public Task<ToolExtensionInstallResult> UpdateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
		{
			return RunActionAsync(extension, "update", token =>
			{
				IToolExtensionProvider? provider = _providers.FirstOrDefault(x => x.CanInstall(extension));
				return provider == null
					? Task.FromResult(new ToolExtensionInstallResult(false, "No provider available.") { ErrorKind = ToolboxTelemetryErrorKind.MissingHost })
					: provider.UpdateAsync(extension, token);
			}, cancellationToken);
		}

		public Task<ToolExtensionInstallResult> UninstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
		{
			return RunActionAsync(extension, "uninstall", token =>
			{
				IToolExtensionProvider? provider = _providers.FirstOrDefault(x => x.CanUninstall(extension));
				return provider == null
					? Task.FromResult(new ToolExtensionInstallResult(false, "No uninstall provider available.") { ErrorKind = ToolboxTelemetryErrorKind.MissingHost })
					: provider.UninstallAsync(extension, token);
			}, cancellationToken);
		}

		public Task<ToolExtensionInstallResult> InstallHostAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
		{
			return RunActionAsync(extension, "installHost", token =>
			{
				ToolExtensionHostInfo? hostInfo = GetHostInfo(extension);
				if (!TryGetHostSetupUrl(extension, out string? setupUrl))
				{
					string displayName = hostInfo?.DisplayName ?? FormatHost(extension.Host);
					return Task.FromResult(new ToolExtensionInstallResult(false, $"No setup URL configured for {displayName}.")
					{
						ErrorKind = hostInfo == null ? ToolboxTelemetryErrorKind.MissingHost : ToolboxTelemetryErrorKind.InvalidConfiguration,
					});
				}

				return InstallHostAsync(hostInfo?.DisplayName ?? FormatHost(extension.Host), setupUrl!, token);
			}, cancellationToken);
		}

		async Task<ToolExtensionInstallResult> RunActionAsync(ToolExtensionInfo extension, string action,
			Func<CancellationToken, Task<ToolExtensionInstallResult>> execute, CancellationToken cancellationToken)
		{
			try
			{
				ToolExtensionInstallResult result = await execute(cancellationToken);
				if (!result.Success && result.AuthenticationDisplayName == null)
				{
					ReportFailure(extension, action, result.ErrorKind, result.ExitCode);
				}
				return result;
			}
			catch (OperationCanceledException)
			{
				throw;
			}
			catch (Exception ex)
			{
				ReportFailure(extension, action, ToolCatalog.ClassifyErrorKind(ex), null);
				throw;
			}
		}

		void ReportFailure(ToolExtensionInfo extension, string action, ToolboxTelemetryErrorKind errorKind, int? exitCode)
		{
			if (errorKind == ToolboxTelemetryErrorKind.Cancelled)
			{
				return;
			}

			// Result messages and exceptions can contain child output, URLs, or command arguments.
			IReadOnlyDictionary<string, object?> context = ToolboxTelemetryRedactor.RedactProperties(new Dictionary<string, object?>
			{
				["extensionHost"] = extension.Host,
				["extensionKind"] = extension.Kind,
				["extensionId"] = extension.Id,
				["extensionVersion"] = extension.Version,
				["errorKind"] = errorKind,
				["exitCode"] = exitCode,
			});
			_sentry.CaptureMessage($"Tool Extension {action} failed.", $"toolExtension.{action}", context);
		}

		async Task<ToolExtensionInstallResult> InstallHostAsync(string hostDisplayName, string setupUrl, CancellationToken cancellationToken)
		{
			ToolExtensionProcessResult result = await _processRunner.OpenUrlAsync(setupUrl, cancellationToken);
			return result.Started
				? new ToolExtensionInstallResult(true, $"Opened {hostDisplayName} setup page.") { ExitCode = result.ExitCode }
				: new ToolExtensionInstallResult(false, $"{hostDisplayName} setup page could not be opened.") { ErrorKind = ToolboxTelemetryErrorKind.MissingHost };
		}

		bool TryGetHostSetupUrl(ToolExtensionInfo extension, out string? setupUrl)
		{
			setupUrl = null;
			ToolExtensionHostInfo? hostInfo = GetHostInfo(extension);
			string? candidate = String.Equals(extension.Management, "guide", StringComparison.OrdinalIgnoreCase)
				? extension.SetupUrl
				: hostInfo?.SetupUrl;
			if (String.IsNullOrWhiteSpace(candidate))
			{
				return false;
			}

			if (!Uri.TryCreate(candidate, UriKind.Absolute, out Uri? uri) || (uri.Scheme != Uri.UriSchemeHttp && uri.Scheme != Uri.UriSchemeHttps))
			{
				return false;
			}

			setupUrl = candidate;
			return true;
		}

		static string FormatHost(string host)
		{
			if (String.IsNullOrWhiteSpace(host))
			{
				return "extension host";
			}
			return Char.ToUpperInvariant(host[0]) + host.Substring(1);
		}

		static DeploySettings ReadDeploySettings()
		{
			JsonConfig<DeploySettings> deployConfig = new JsonConfig<DeploySettings>(
				FileReference.Combine(new DirectoryReference(AppContext.BaseDirectory), "Deploy.json"));
			deployConfig.LoadSettings();
			return deployConfig.Current;
		}
	}

	/// <summary>
	/// Tool Extension manager with no mutating behavior.
	/// </summary>
	class NullToolExtensionManager : IToolExtensionManager
	{
		public static NullToolExtensionManager Instance { get; } = new NullToolExtensionManager();

		NullToolExtensionManager()
		{ }

		public bool CanInstall(ToolExtensionInfo extension)
			=> false;

		public bool CanUninstall(ToolExtensionInfo extension)
			=> false;

		public bool CanInstallHost(ToolExtensionInfo extension)
			=> false;

		public ToolExtensionHostInfo? GetHostInfo(ToolExtensionInfo extension)
			=> null;

		public Task<ToolExtensionState> GetStateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			=> Task.FromResult(ToolExtensionState.ProviderUnavailable("No provider available."));

		public void InvalidateStateCache()
		{ }

		public Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			=> Task.FromResult(new ToolExtensionInstallResult(false, "No provider available."));

		public Task<ToolExtensionInstallResult> UpdateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			=> InstallAsync(extension, cancellationToken);

		public Task<ToolExtensionInstallResult> UninstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			=> Task.FromResult(new ToolExtensionInstallResult(false, "No uninstall provider available."));

		public Task<ToolExtensionInstallResult> InstallHostAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			=> Task.FromResult(new ToolExtensionInstallResult(false, "No host setup provider available."));
	}
}
