// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.DependencyInjection;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the plugin's DI composition for leg types (D-LC-9): <see cref="DeployLeg"/> registered as the one
	/// <see cref="ILeg"/> the plugin ships, transient so a flight-plan session owns its own form instance, and
	/// activatable — every service its constructor asks for is registered, including the ambient Perforce environment
	/// it seeds the connection from.
	/// </summary>
	public class UnrealOnboardRegistrationTests
	{
		/// <summary>
		/// Host services the plugin consumes but does not register — stubbed so the plugin's own registrations can be
		/// resolved in isolation. A call into any of them is a test failure by itself: activation must not do work.
		/// </summary>
		sealed class UnusedHordeClientProvider : IHordeClientProvider
		{
#pragma warning disable CS0067 // The stub never changes state.
			public event Action? OnStateChanged;
			public event Action? OnAccessTokenStateChanged;
#pragma warning restore CS0067

			public void Reset() => throw new NotSupportedException();

			public IHordeClientRef? GetClientRef() => throw new NotSupportedException();
		}

		sealed class UnusedAppDirectories<T> : IAppDirectories<T>
		{
			public DirectoryReference GetDataDirectory() => throw new NotSupportedException();

			public DirectoryReference GetCacheDirectory() => throw new NotSupportedException();
		}

		sealed class UnusedProcessRunner : IProcessRunner
		{
			public void Start(ILaunchBlock launch) => throw new NotSupportedException();

			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch) => throw new NotSupportedException();
		}

		static IServiceCollection Plugin() => new ServiceCollection().AddUnrealOnboardPlugin();

		// The plugin's registrations plus the host services it consumes, which the app supplies in its own composition
		// root — enough to activate anything the plugin owns.
		static ServiceProvider Host()
			=> Plugin()
				.AddLogging()
				.AddSingleton<IHordeClientProvider, UnusedHordeClientProvider>()
				.AddSingleton<IAppDirectories<UnrealOnboardPlugin>, UnusedAppDirectories<UnrealOnboardPlugin>>()
				.AddSingleton<IProcessRunner, UnusedProcessRunner>()
				.AddSingleton(new JsonConfig<UnrealOnboardSettings>(new FileReference(
					Path.Combine(Path.GetTempPath(), $"uc-registration-{Guid.NewGuid():N}.json"))))
				.AddSingleton(new JsonConfig<PerforceConnectionSettings>(new FileReference(
					Path.Combine(Path.GetTempPath(), $"uc-registration-connections-{Guid.NewGuid():N}.json"))))
				.BuildServiceProvider();

		[Fact]
		public void The_deploy_leg_is_the_one_registered_leg_type()
		{
			ServiceDescriptor descriptor = Assert.Single(Plugin(), service => service.ServiceType == typeof(ILeg));

			Assert.Equal(typeof(DeployLeg), descriptor.ImplementationType);
		}

		[Fact]
		public void Leg_types_are_registered_transient()
		{
			ServiceDescriptor descriptor = Assert.Single(Plugin(), service => service.ServiceType == typeof(ILeg));

			Assert.Equal(ServiceLifetime.Transient, descriptor.Lifetime);
		}

		[Fact]
		public void Each_flight_plan_session_resolves_its_own_leg_instance()
		{
			using ServiceProvider services = Host();

			ILeg first = Assert.Single(services.GetServices<ILeg>());
			ILeg second = Assert.Single(services.GetServices<ILeg>());

			// A shared instance would carry one session's edited Port/User/Client/Root into the next.
			Assert.NotSame(first, second);
		}

		[Fact]
		public void The_deploy_leg_activates_from_the_registered_services()
		{
			using ServiceProvider services = Host();

			DeployLeg leg = Assert.IsType<DeployLeg>(Assert.Single(services.GetServices<ILeg>()));

			Assert.Equal("Deploy", leg.Title);
		}

		[Fact]
		public void The_ambient_perforce_environment_is_registered_as_the_injected_interface()
		{
			ServiceDescriptor descriptor = Assert.Single(Plugin(), service => service.ServiceType == typeof(IPerforceEnvironment));

			// The instance registers under IPerforceEnvironment — the type DeployLeg's constructor asks for — not under
			// its concrete runtime type.
			Assert.Equal(ServiceLifetime.Singleton, descriptor.Lifetime);

			using ServiceProvider services = Host();

			Assert.Same(PerforceEnvironment.Default, services.GetRequiredService<IPerforceEnvironment>());
		}

		[Fact]
		public void A_packages_declared_leg_resolves_to_the_registered_leg_type()
		{
			using ServiceProvider services = Host();
			LegRegistry registry = services.GetRequiredService<Func<LegRegistry>>()();

			BoardingPass pass = new BoardingPass("pkg-1", "{\"stream\":\"//Fortnite/Main\"}", "//Fortnite/Main");

			ResolvedLeg resolved = Assert.Single(registry.Resolve(pass.Legs));

			Assert.Equal("deploy", resolved.Declaration.Type);
			Assert.IsType<DeployLeg>(resolved.Instance);
		}

		[Fact]
		public void Each_flight_plan_launch_builds_a_registry_of_its_own_leg_instances()
		{
			using ServiceProvider services = Host();
			Func<LegRegistry> factory = services.GetRequiredService<Func<LegRegistry>>();
			DeclaredLeg[] declared = new[] { new DeclaredLeg("deploy", "deploy", Array.Empty<string>(), null) };

			ILeg first = Assert.Single(factory().Resolve(declared)).Instance;
			ILeg second = Assert.Single(factory().Resolve(declared)).Instance;

			// The factory re-resolves the transient leg types per call; a registry captured once would carry one
			// session's edited Port/User/Client/Root into the next.
			Assert.NotSame(first, second);
		}

		[Fact]
		public void Each_journey_run_builds_its_own_execution_bound_to_that_journey()
		{
			using ServiceProvider services = Host();
			Func<Journey, JourneyExecution> factory = services.GetRequiredService<Func<Journey, JourneyExecution>>();
			Journey first = MakeJourney("j-1");
			Journey second = MakeJourney("j-2");

			// One execution per run, holding the one journey it runs and attached to it as it is built — a shared instance
			// would need every piece of a run keyed by journey id.
			Assert.Same(factory(first), first.Execution);
			Assert.Same(factory(second), second.Execution);
			Assert.NotSame(first.Execution, second.Execution);
		}

		static Journey MakeJourney(string id)
			=> new Journey(
				id,
				"Deploy Fortnite Main",
				new BoardingPass("pkg-1", "{\"stream\":\"//Fortnite/Main\"}", "//Fortnite/Main"),
				new FlightPlanContext(),
				Array.Empty<ResolvedLeg>());

		[Fact]
		public void The_deploy_legs_dependencies_are_all_resolvable()
		{
			using ServiceProvider services = Host();

			// Names the gap directly if a constructor parameter has no registration, rather than reporting it as an
			// opaque activation failure.
			IEnumerable<Type> dependencies = typeof(DeployLeg).GetConstructors().Single().GetParameters().Select(parameter => parameter.ParameterType);
			foreach (Type dependency in dependencies)
			{
				Assert.NotNull(services.GetService(dependency));
			}
		}
	}
}
