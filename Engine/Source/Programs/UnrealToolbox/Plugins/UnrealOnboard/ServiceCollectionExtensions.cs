// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

static class ServiceCollectionExtensions
{
	public static IServiceCollection AddUnrealOnboardPlugin(this IServiceCollection services)
	{
		services.AddSingleton<IToolboxPlugin, UnrealOnboardPlugin>();

		// The plugin's own store (config + favorites + Discover collapse), in its UnrealOnboard.json under the
		// app data dir, per the JsonConfig convention used by other plugins.
		services.AddSingleton(sp =>
		{
			JsonConfig<UnrealOnboardSettings> config = new JsonConfig<UnrealOnboardSettings>(
				FileReference.Combine(Program.DataDir, "UnrealOnboard.json"));
			config.LoadSettings();
			return config;
		});

		// Package parsers — one per schema, selected by first-match; transport sources delegate to them.
		services.AddSingleton<IPackageParser, V002BoardingPassParser>();

		// Parses a Perforce catalog manifest into its index model, with per-entry/per-manifest fault isolation.
		services.AddSingleton<ManifestLoader>();

		// Catalog sources — aggregated by the coordinator (REQ-F-2, D-A-2): File drops and the P4 manifest (D-PF-1).
		// P4 is registered concretely and forwarded to the interface so the settings section and the coordinator share
		// one instance (its caches + per-path status are the same object). File stays first (first-source-wins, D-A-5).
		services.AddSingleton<ITravelPackageSource, FileBoardingPassSource>();
		services.AddSingleton<P4BoardingPassSource>();
		services.AddSingleton<ITravelPackageSource>(sp => sp.GetRequiredService<P4BoardingPassSource>());

		// The single EpicGames.Horde boundary (D-LC-7 / D-STM-3): resolve/fetch/extract/cache sub-tools.
		services.AddSingleton<IHordeToolService, HordeToolService>();

		// An execution per journey run, not per app: the instance holds the one journey it runs and attaches itself to it,
		// so nothing is keyed by journey id. The factory builds one on demand, as the per-launch Func<LegRegistry> below does.
		services.AddSingleton<Func<Journey, JourneyExecution>>(sp => journey => new JourneyExecution(
			journey,
			sp.GetRequiredService<IAppDirectories<UnrealOnboardPlugin>>(),
			sp.GetRequiredService<ILogger<JourneyExecution>>()));

		// Scans the on-disk journeys/ folder into lightweight summaries (D-A-24); the coordinator owns the merged
		// live + on-disk history built from it.
		services.AddSingleton<JourneyHistoryStore>();

		// The ambient Perforce environment (P4PORT/P4USER/P4CLIENT) a leg seeds its connection fields from: a
		// process-wide static read, registered so the leg takes it by injection.
		services.AddSingleton(PerforceEnvironment.Default);

		services.AddSingleton<IP4WorkspaceProvider, P4WorkspaceProvider>();

		// Leg types — one per [LegType] key a travel package's declared legs can name (D-LC-9). Transient over
		// singleton: a leg instance is a flight-plan session's own form section, so one session's edits never leak
		// into the next.
		services.AddTransient<ILeg, DeployLeg>();

		// A registry per flight-plan launch, not per app: the factory re-resolves the transient leg types on every
		// call, so each session's registry holds that session's own instances. Injecting IEnumerable<ILeg> instead
		// would resolve them once, when the (singleton) FlightLauncher is constructed.
		services.AddSingleton<Func<LegRegistry>>(sp => () => LegRegistry.Build(sp.GetServices<ILeg>()));

		services.AddSingleton<UnrealOnboardCoordinator>();

		// Opens the flight-plan / journey windows via the host's branded-window capability (host-shown, plugin
		// provides the view) — used by the deep link and the catalog "Onboard" action.
		services.AddSingleton<FlightLauncher>();
		return services;
	}
}
