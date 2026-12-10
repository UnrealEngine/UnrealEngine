// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.DependencyInjection.Extensions;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

static class ServiceCollectionExtensions
{
	/// <summary>Desktop compatibility registration. Program owns the configured root for the application.</summary>
	public static IServiceCollection AddUnrealOnboardPlugin(this IServiceCollection services)
		=> AddRuntime(services, () => Program.DataDir).AddUnrealOnboardPresentation();

	/// <summary>
	/// Registers Onboard execution without presentation. The caller supplies logging, IHordeClientProvider,
	/// IProcessRunner and JsonConfig of PerforceConnectionSettings. IPerforceEnvironment defaults to the ambient
	/// environment and can be supplied by the caller. All Onboard settings, cache and history use dataRoot.
	/// Dispose the service provider asynchronously so accepted and underlying provider work drains first.
	/// </summary>
	public static IServiceCollection AddUnrealOnboardRuntime(this IServiceCollection services, DirectoryReference dataRoot)
	{
		ArgumentNullException.ThrowIfNull(dataRoot);
		return AddRuntime(services, () => dataRoot);
	}

	static IServiceCollection AddRuntime(IServiceCollection services, Func<DirectoryReference> dataRoot)
	{
		services.AddSingleton<IAppDirectories<UnrealOnboardPlugin>>(_ => new AppDirectories<UnrealOnboardPlugin>(dataRoot()));
		services.AddSingleton(_ =>
		{
			JsonConfig<UnrealOnboardSettings> config = new JsonConfig<UnrealOnboardSettings>(
				FileReference.Combine(dataRoot(), "UnrealOnboard.json"));
			config.LoadSettings();
			return config;
		});

		services.AddSingleton<IPackageParser, BoardingPassParser>();
		services.AddSingleton<ManifestLoader>();

		// File stays first. Forward the concrete P4 source so settings and runtime share its status and caches.
		services.AddSingleton<ITravelPackageSource, FileBoardingPassSource>();
		services.AddSingleton<P4BoardingPassSource>();
		services.AddSingleton<ITravelPackageSource>(provider => provider.GetRequiredService<P4BoardingPassSource>());
		services.AddSingleton<IHordeToolService, HordeToolService>();
		services.TryAddSingleton<IPerforceEnvironment>(PerforceEnvironment.Default);
		services.AddSingleton<IP4WorkspaceProvider, P4WorkspaceProvider>();

		// Executing a leg does not retain an editor. Each registry and its executors belong to one preparation.
		services.AddSingleton<UnattendedDeployResources>();
		services.AddTransient<DeployLeg>();
		services.AddTransient<ILeg>(provider => provider.GetRequiredService<DeployLeg>());
		services.AddSingleton<Func<LegRegistry>>(provider => () => LegRegistry.Build(provider.GetServices<ILeg>()));
		services.AddSingleton<OnboardInputPreparation>();

		services.AddSingleton<Func<Journey, JourneyExecution>>(provider => journey => new JourneyExecution(
			journey,
			provider.GetRequiredService<IAppDirectories<UnrealOnboardPlugin>>(),
			provider.GetRequiredService<ILogger<JourneyExecution>>()));
		services.AddSingleton<JourneyHistoryStore>();
		services.AddSingleton<UnrealOnboardCoordinator>();
		services.AddSingleton<IUnrealOnboardCoordinator>(provider => provider.GetRequiredService<UnrealOnboardCoordinator>());
		return services;
	}

	/// <summary>Registers the desktop plugin, editors and window launcher against the same runtime.</summary>
	public static IServiceCollection AddUnrealOnboardPresentation(this IServiceCollection services)
	{
		services.AddTransient<DeployLegViewModel>();
		services.AddSingleton<Func<DeployLegViewModel>>(provider => () => provider.GetRequiredService<DeployLegViewModel>());
		services.AddSingleton<FlightLauncher>();
		services.AddSingleton<IToolboxPlugin, UnrealOnboardPlugin>();
		return services;
	}
}
