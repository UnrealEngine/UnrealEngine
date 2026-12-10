// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

[AppStorageId("UnrealOnboard")]
sealed partial class UnrealOnboardPlugin : ToolboxPluginBase
{
	static readonly FAIconSource s_icon = CreateIcon();

	/// <summary>The scheme the plugin claims, both for OS registration and for matching an incoming url.</summary>
	public const string UrlScheme = "unreal-onboard";

	readonly UnrealOnboardCoordinator _coordinator;
	readonly FlightLauncher _launcher;
	readonly P4BoardingPassSource _p4Source;
	readonly ILogger<UnrealOnboardPlugin> _logger;

	public UnrealOnboardPlugin(UnrealOnboardCoordinator coordinator, FlightLauncher launcher, P4BoardingPassSource p4Source, ILogger<UnrealOnboardPlugin> logger)
	{
		_coordinator = coordinator;
		_launcher = launcher;
		_p4Source = p4Source;
		_logger = logger;
	}

	public override string Name => "Unreal Onboard";

	public override FAIconSource Icon => s_icon;

	/// <summary>The plugin's own top-level deep-link scheme; the host registers it and routes its links here (D-A-29).</summary>
	public override IReadOnlyList<string> UrlProtocols
		=> new[] { UrlScheme };

	public override async ValueTask DisposeAsync()
	{
		try
		{
			await _coordinator.StopAsync().ConfigureAwait(false);
		}
		finally
		{
			await base.DisposeAsync().ConfigureAwait(false);
		}
	}

	public override bool HasSettingsPage() => true;

	public override Control CreateSettingsPage(SettingsContext ctx)
		=> new UnrealOnboardSettingsPage(ctx, _coordinator, _launcher, _p4Source);

	static FAIconSource CreateIcon()
	{
		FAIconSource icon = new FASymbolIconSource { Symbol = FASymbol.Document };
		ConfigureIcon(ref icon);
		return icon;
	}

	static partial void ConfigureIcon(ref FAIconSource icon);

	/// <summary>
	/// Handles a link in the plugin's deep-link grammar (<see cref="UnrealOnboardDeepLink"/>). The plugin is a thin
	/// shell: it translates the parsed link into one call on the collaborator that owns the work — the launcher resolves
	/// a package and opens its pre-filled flight-plan window (or surfaces a warning window when it cannot, D-A-14,
	/// D-A-18); the Perforce source owns the configured catalog sources. Returning false leaves the url for the next
	/// plugin (first-match routing).
	/// </summary>
	public override bool HandleUrl(Uri url)
	{
		switch (UnrealOnboardDeepLink.TryParse(url))
		{
			case LaunchCatalogPackageLink link:
				_logger.LogInformation("Launching the travel package '{Identifier}' from the catalog via a deep link.", link.Identifier);
				_launcher.OpenFlightPlanAsync(link.Identifier);
				return true;

			case LaunchP4PackageLink link:
				_logger.LogInformation("Launching the travel package at '{DepotPath}' straight from Perforce via a deep link.", link.DepotPath);
				_launcher.OpenFlightPlanFromDepotPathAsync(link.DepotPath);
				return true;

			case AddP4CatalogSourceLink link:
				AddP4CatalogSource(link.DepotPath);
				return true;

			default:
				return false;
		}
	}

	// Persists the manifest depot path and reloads the catalog so the newly-configured source's packages appear,
	// mirroring the settings section's add. An already-configured path persists nothing, so nothing is reloaded.
	void AddP4CatalogSource(string depotPath)
	{
		if (!_p4Source.AddManifestPath(depotPath))
		{
			_logger.LogInformation("The Perforce catalog source '{DepotPath}' from a deep link is already configured.", depotPath);
			return;
		}

		_logger.LogInformation("Added the Perforce catalog source '{DepotPath}' from a deep link.", depotPath);
		_coordinator.RefreshCatalog();
	}
}
