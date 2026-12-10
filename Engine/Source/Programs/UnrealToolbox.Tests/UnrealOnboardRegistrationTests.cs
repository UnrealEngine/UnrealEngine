// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using Avalonia.Controls;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.DependencyInjection;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class UnrealOnboardRegistrationTests
	{
		static IServiceCollection Plugin() => new ServiceCollection().AddUnrealOnboardPlugin();

		[Fact]
		public void The_deploy_leg_is_the_one_registered_leg_type()
		{
			IServiceCollection services = Plugin();
			ServiceDescriptor descriptor = Assert.Single(services, service => service.ServiceType == typeof(ILeg));
			Assert.NotNull(descriptor.ImplementationFactory);
			Assert.Equal(typeof(DeployLeg), Assert.Single(services, service => service.ServiceType == typeof(DeployLeg)).ImplementationType);
		}

		[Fact]
		public void Leg_types_are_registered_transient()
		{
			ServiceDescriptor descriptor = Assert.Single(Plugin(), service => service.ServiceType == typeof(ILeg));
			Assert.Equal(ServiceLifetime.Transient, descriptor.Lifetime);
		}

		[Fact]
		public async Task Each_preparation_resolves_its_own_executor_instance()
		{
			await using RuntimeFixture fixture = new RuntimeFixture();
			ILeg first = Assert.Single(fixture.Services.GetServices<ILeg>());
			ILeg second = Assert.Single(fixture.Services.GetServices<ILeg>());
			Assert.IsType<DeployLeg>(first);
			Assert.NotSame(first, second);
		}

		[Fact]
		public async Task The_ambient_perforce_environment_is_registered_as_the_injected_interface()
		{
			ServiceDescriptor descriptor = Assert.Single(Plugin(), service => service.ServiceType == typeof(IPerforceEnvironment));
			Assert.Equal(ServiceLifetime.Singleton, descriptor.Lifetime);
			await using RuntimeFixture fixture = new RuntimeFixture();
			Assert.Same(PerforceEnvironment.Default, fixture.Services.GetRequiredService<IPerforceEnvironment>());
		}

		[Fact]
		public async Task A_packages_declared_leg_resolves_to_the_registered_executor()
		{
			await using RuntimeFixture fixture = new RuntimeFixture();
			LegRegistry registry = fixture.Services.GetRequiredService<Func<LegRegistry>>()();
			BoardingPass pass = new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main");
			ResolvedLeg resolved = Assert.Single(registry.Resolve(pass.Legs));
			Assert.Equal("deploy", resolved.Declaration.Type);
			Assert.IsType<DeployLeg>(resolved.Instance);
		}

		[Fact]
		public async Task Each_preparation_builds_a_registry_of_its_own_executor_instances()
		{
			await using RuntimeFixture fixture = new RuntimeFixture();
			Func<LegRegistry> factory = fixture.Services.GetRequiredService<Func<LegRegistry>>();
			DeclaredLeg[] declared = new[] { new DeclaredLeg("deploy", "deploy", Array.Empty<string>(), null) };
			ILeg first = Assert.Single(factory().Resolve(declared)).Instance;
			ILeg second = Assert.Single(factory().Resolve(declared)).Instance;
			Assert.NotSame(first, second);
		}

		[Fact]
		public async Task Each_journey_run_builds_its_own_execution_bound_to_that_journey()
		{
			await using RuntimeFixture fixture = new RuntimeFixture();
			Func<Journey, JourneyExecution> factory = fixture.Services.GetRequiredService<Func<Journey, JourneyExecution>>();
			Journey first = MakeJourney("j-1");
			Journey second = MakeJourney("j-2");
			Assert.Same(factory(first), first.Execution);
			Assert.Same(factory(second), second.Execution);
			Assert.NotSame(first.Execution, second.Execution);
		}

		[Fact]
		public async Task The_runtime_resolves_without_presentation_and_preserves_the_explicit_storage_root()
		{
			await using RuntimeFixture fixture = new RuntimeFixture();
			UnrealOnboardCoordinator coordinator = fixture.Services.GetRequiredService<UnrealOnboardCoordinator>();
			Assert.Same(coordinator, fixture.Services.GetRequiredService<IUnrealOnboardCoordinator>());
			Assert.NotNull(fixture.Services.GetRequiredService<OnboardInputPreparation>());
			Assert.NotNull(fixture.Services.GetRequiredService<UnattendedDeployResources>());
			Assert.Null(fixture.Services.GetService<IToolboxPluginHost>());
			Assert.Null(fixture.Services.GetService<IToolboxPlugin>());
			Assert.Null(fixture.Services.GetService<FlightLauncher>());
			Assert.Null(fixture.Services.GetService<DeployLegViewModel>());
			Assert.Null(fixture.Services.GetService<App>());

			IAppDirectories<UnrealOnboardPlugin> directories = fixture.Services.GetRequiredService<IAppDirectories<UnrealOnboardPlugin>>();
			Assert.Equal(DirectoryReference.Combine(fixture.Root, "UnrealOnboard"), directories.GetDataDirectory());
			Assert.Equal(DirectoryReference.Combine(fixture.Root, "Cache", "UnrealOnboard"), directories.GetCacheDirectory());
			Assert.Equal(DirectoryReference.Combine(fixture.Root, "UnrealOnboard", "journeys"), coordinator.GetJourneysRootDirectory());
			coordinator.DeployToolId = "fixture-deploy";
			Assert.True(File.Exists(Path.Combine(fixture.Root.FullName, "UnrealOnboard.json")));
		}

		[Fact]
		public async Task Presentation_registration_adds_the_editor_and_launcher_against_the_runtime()
		{
			IServiceCollection services = Plugin();
			Assert.Single(services, descriptor => descriptor.ServiceType == typeof(DeployLegViewModel));
			Assert.Single(services, descriptor => descriptor.ServiceType == typeof(Func<DeployLegViewModel>));
			Assert.Single(services, descriptor => descriptor.ServiceType == typeof(FlightLauncher));
			Assert.Single(services, descriptor => descriptor.ServiceType == typeof(UnrealOnboardCoordinator));
			await using RuntimeFixture fixture = new RuntimeFixture(presentation: true);
			Func<DeployLegViewModel> factory = fixture.Services.GetRequiredService<Func<DeployLegViewModel>>();
			DeployLegViewModel first = factory();
			Assert.IsType<DeployLegViewModel>(first);
			Assert.NotSame(first, factory());
			Assert.Equal("Deploy", first.Title);
			Assert.NotNull(fixture.Services.GetRequiredService<FlightLauncher>());
		}

		[Fact]
		public async Task The_deploy_executors_dependencies_are_all_resolvable()
		{
			await using RuntimeFixture fixture = new RuntimeFixture();
			foreach (Type dependency in typeof(DeployLeg).GetConstructors().Single().GetParameters().Select(parameter => parameter.ParameterType))
			{
				Assert.NotNull(fixture.Services.GetService(dependency));
			}
		}

		static Journey MakeJourney(string id)
			=> new Journey(id, "Deploy Project Main", new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main"),
				new FlightPlanContext(), Array.Empty<ResolvedLeg>());

		sealed class RuntimeFixture : IAsyncDisposable
		{
			public DirectoryReference Root { get; } = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-registration-{Guid.NewGuid():N}"));
			public ServiceProvider Services { get; }

			public RuntimeFixture(bool presentation = false)
			{
				DirectoryReference.CreateDirectory(Root);
				IServiceCollection services = new ServiceCollection().AddLogging()
					.AddSingleton<IHordeClientProvider, UnusedHordeClientProvider>()
					.AddSingleton<IProcessRunner, UnusedProcessRunner>()
					.AddSingleton(new JsonConfig<PerforceConnectionSettings>(FileReference.Combine(Root, "connections.json")))
					.AddUnrealOnboardRuntime(Root);
				if (presentation)
				{
					services.AddSingleton<IToolboxPluginHost, UnusedPluginHost>().AddUnrealOnboardPresentation();
				}
				Services = services.BuildServiceProvider(new ServiceProviderOptions { ValidateScopes = true });
			}

			public async ValueTask DisposeAsync()
			{
				try
				{
					await Services.DisposeAsync();
				}
				finally
				{
					try
					{
						Directory.Delete(Root.FullName, recursive: true);
					}
					catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
					{
					}
				}
			}
		}

		sealed class UnusedHordeClientProvider : IHordeClientProvider
		{
			public event Action? OnStateChanged { add { } remove { } }
			public event Action? OnAccessTokenStateChanged { add { } remove { } }
			public void Reset() => throw new NotSupportedException();
			public IHordeClientRef? GetClientRef() => throw new NotSupportedException();
		}

		sealed class UnusedPluginHost : IToolboxPluginHost
		{
			public void UpdateStatus() => throw new NotSupportedException();
			public void OpenToolboxPage(ToolboxPage page) => throw new NotSupportedException();
			public void OpenToolsForUgs() => throw new NotSupportedException();
			public void OpenPluginSettings(Type pluginType) => throw new NotSupportedException();
			public IToolboxWindow ShowWindow(Control content, string title) => throw new NotSupportedException();
			public void RevealInFileBrowser(string path) => throw new NotSupportedException();
			public void ExitApplication() => throw new NotSupportedException();
		}

		sealed class UnusedProcessRunner : IProcessRunner
		{
			public void Start(ILaunchBlock launch) => throw new NotSupportedException();
			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch) => throw new NotSupportedException();
		}
	}
}
