// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class FlightLauncherTests
	{
		[AvaloniaFact]
		public void ShowJourneyInToolbox_contains_host_failure_without_subscribing_to_output()
		{
			using LauncherHarness harness = new LauncherHarness();
			Journey journey = MakeJourney("j-confirmed");
			IDisposable reader = journey.Output.Subscribe(_ => { });
			int idle = 0;
			journey.Output.WhenIdle(() => idle++);

			Exception? escaped = Record.Exception(() => harness.Launcher.ShowJourneyInToolbox(journey));
			reader.Dispose();

			Assert.Null(escaped);
			Assert.Same(harness.Host.Failure, Assert.Single(harness.Logger.Exceptions));
			Assert.Equal(1, idle);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Confirmed_journey_is_selected_in_the_existing_or_new_Toolbox_page(bool createPageOnNavigation)
		{
			using LauncherHarness harness = new LauncherHarness();
			Journey previous = MakeJourney("previous");
			Journey confirmed = MakeJourney("confirmed");
			harness.Coordinator.Enqueue(previous);
			harness.Coordinator.Enqueue(confirmed);
			UnrealOnboardViewModel? page = null;
			void CreatePage()
			{
				page = new UnrealOnboardViewModel(harness.Coordinator, harness.Launcher);
				page.Journeys.MinShimmerMs = 0;
				page.Journeys.SelectedJourney = page.Journeys.Find(previous.Id);
			}
			if (!createPageOnNavigation)
			{
				CreatePage();
			}
			harness.Host.Navigate = () =>
			{
				if (page == null)
				{
					CreatePage();
				}
			};
			try
			{
				harness.Launcher.ShowJourneyInToolbox(confirmed);
				Assert.NotNull(page);
				Assert.Equal(typeof(UnrealOnboardPlugin), harness.Host.OpenedPlugin);
				Assert.Equal(1, page.SurfaceIndex);
				Assert.False(page.Journeys.IsHistoryVisible);
				Assert.Equal(confirmed.Id, page.Journeys.SelectedJourney?.Id);
				TaskCompletionSource ready = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				void CheckDetail()
				{
					if (page.Journeys.SelectedJourney is JourneyViewModel detail && detail.Id == confirmed.Id)
					{
						ready.TrySetResult();
					}
				}
				page.Journeys.PropertyChanged += (_, _) => CheckDetail();
				CheckDetail();
				await ready.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.True(page.Journeys.CanOpenSelectedInWindow);
				Assert.Equal(0, harness.Host.WindowAttempts);
				Assert.Empty(harness.Logger.Exceptions);
				page.Dispose();
				page.SurfaceIndex = 0;
				harness.Launcher.ShowJourneyInToolbox(previous);
				Assert.Equal(0, page.SurfaceIndex);
			}
			finally
			{
				page?.Dispose();
			}
		}

		[AvaloniaFact]
		public async Task OpenJourneyWindowAsync_contains_host_failure_and_releases_the_unowned_clone()
		{
			using LauncherHarness harness = new LauncherHarness();
			Journey journey = MakeJourney("j-existing");
			JourneyViewModel source = new JourneyViewModel(harness.Coordinator, journey);
			int idle = 0;
			journey.Output.WhenIdle(() => idle++);

			harness.Launcher.OpenJourneyWindowAsync(source);
			Exception logged = await harness.Logger.Error.Task.WaitAsync(TimeSpan.FromSeconds(5));
			source.Dispose();

			Assert.Same(harness.Host.Failure, logged);
			Assert.Equal(1, idle);
		}

		[AvaloniaFact]
		public async Task OpenFlightPlanAsync_contains_a_failure_to_show_its_message_window()
		{
			using LauncherHarness harness = new LauncherHarness();

			harness.Launcher.OpenFlightPlanAsync("missing-pass");
			Exception logged = await harness.Logger.Error.Task.WaitAsync(TimeSpan.FromSeconds(5));

			Assert.Same(harness.Host.Failure, logged);
		}

		static Journey MakeJourney(string id)
			=> new Journey(
				id,
				"Deploy " + id,
				new BoardingPass("pkg-1", "{\"version\":\"v0.02\",\"stream\":\"//Fortnite/Main\"}", "//Fortnite/Main"),
				new FlightPlanContext(),
				Array.Empty<ResolvedLeg>());

		sealed class LauncherHarness : IDisposable
		{
			readonly FileReference _settingsFile;
			readonly TempAppDirectories _dirs;

			public UnrealOnboardCoordinator Coordinator { get; }
			public ThrowingHost Host { get; } = new ThrowingHost();
			public CapturingErrorLogger<FlightLauncher> Logger { get; } = new CapturingErrorLogger<FlightLauncher>();
			public FlightLauncher Launcher { get; }

			public LauncherHarness()
			{
				_settingsFile = new FileReference(Path.Combine(Path.GetTempPath(), $"uc-flight-launcher-{Guid.NewGuid():N}.json"));
				JsonConfig<UnrealOnboardSettings> settings = new JsonConfig<UnrealOnboardSettings>(_settingsFile);
				BoardingPassParser parser = new BoardingPassParser();
				P4BoardingPassSource p4Source = new P4BoardingPassSource(
					settings,
					new ManifestLoader(NullLogger<ManifestLoader>.Instance),
					new[] { parser },
					NullLogger<P4BoardingPassSource>.Instance);

				_dirs = new TempAppDirectories();
				Coordinator = new UnrealOnboardCoordinator(
					new ITravelPackageSource[] { p4Source },
					new IPackageParser[] { parser },
					journey => new JourneyExecution(journey, _dirs, NullLogger<JourneyExecution>.Instance),
					_dirs,
					new JourneyHistoryStore(_dirs, NullLogger<JourneyHistoryStore>.Instance),
					settings,
					new FakeToolService(),
					Host,
					NullLogger<UnrealOnboardCoordinator>.Instance);
				Launcher = new FlightLauncher(Coordinator, p4Source, () => LegRegistry.Build(Array.Empty<ILeg>()), Host, Logger);
			}

			public void Dispose()
			{
				_dirs.Dispose();
				try
				{
					File.Delete(_settingsFile.FullName);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
				}
			}
		}

		sealed class CapturingErrorLogger<T> : ILogger<T>
		{
			public List<Exception> Exceptions { get; } = new List<Exception>();
			public TaskCompletionSource<Exception> Error { get; } = new TaskCompletionSource<Exception>(TaskCreationOptions.RunContinuationsAsynchronously);

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (logLevel >= LogLevel.Error && exception != null)
				{
					Exceptions.Add(exception);
					Error.TrySetResult(exception);
				}
			}
		}

		sealed class ThrowingHost : IToolboxPluginHost
		{
			public InvalidOperationException Failure { get; } = new InvalidOperationException("window host failed");

			public void UpdateStatus() { }
			public void OpenToolboxPage(ToolboxPage page) { }
			public void OpenToolsForUgs() { }
			public Action? Navigate { get; set; }
			public Type? OpenedPlugin { get; private set; }
			public int WindowAttempts { get; private set; }
			public void OpenPluginSettings(Type pluginType)
			{
				OpenedPlugin = pluginType;
				if (Navigate == null)
				{
					throw Failure;
				}
				Navigate();
			}
			public IToolboxWindow ShowWindow(Control content, string title)
			{
				WindowAttempts++;
				throw Failure;
			}
			public void RevealInFileBrowser(string path) { }
			public void ExitApplication() { }
		}

		sealed class FakeToolService : IHordeToolService
		{
			public Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
				=> throw new NotSupportedException();
			public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct)
				=> Task.FromResult<IReadOnlyList<CachedTool>>(Array.Empty<CachedTool>());
			public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => Task.CompletedTask;
		}

		sealed class TempAppDirectories : IAppDirectories<UnrealOnboardPlugin>, IDisposable
		{
			readonly DirectoryReference _root;

			public TempAppDirectories()
			{
				_root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-flight-launcher-{Guid.NewGuid():N}"));
				DirectoryReference.CreateDirectory(_root);
			}

			public DirectoryReference GetDataDirectory() => _root;
			public DirectoryReference GetCacheDirectory() => _root;

			public void Dispose()
			{
				try
				{
					Directory.Delete(_root.FullName, recursive: true);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
				}
			}
		}
	}
}
