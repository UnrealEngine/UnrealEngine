// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.IO;
using System.Reflection;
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
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class FlightLauncherTests
	{
		[AvaloniaFact]
		public async Task ShowJourneyInToolbox_contains_host_failure_without_subscribing_to_output()
		{
			await using LauncherHarness harness = new LauncherHarness();
			Journey journey = MakeJourney("j-confirmed");
			IDisposable reader = journey.Output.Subscribe(_ => { });
			int idleCalls = 0;
			TaskCompletionSource idle = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			journey.Output.WhenIdle(() =>
			{
				Interlocked.Increment(ref idleCalls);
				idle.TrySetResult();
			});

			Exception? escaped = Record.Exception(() => harness.Launcher.ShowJourneyInToolbox(journey));
			reader.Dispose();
			await idle.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Equal(1, Volatile.Read(ref idleCalls));

			Assert.Null(escaped);
			Assert.Same(harness.Host.Failure, Assert.Single(harness.Logger.Exceptions));
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Confirmed_journey_is_selected_in_the_existing_or_new_Toolbox_page(bool createPageOnNavigation)
		{
			await using LauncherHarness harness = new LauncherHarness();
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
			await using LauncherHarness harness = new LauncherHarness();
			Journey journey = MakeJourney("j-existing");
			JourneyViewModel source = new JourneyViewModel(harness.Coordinator, journey);
			int idleCalls = 0;
			TaskCompletionSource idle = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			journey.Output.WhenIdle(() =>
			{
				Interlocked.Increment(ref idleCalls);
				idle.TrySetResult();
			});

			harness.Launcher.OpenJourneyWindowAsync(source);
			Exception logged = await harness.Logger.Error.Task.WaitAsync(TimeSpan.FromSeconds(5));
			source.Dispose();
			await idle.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Equal(1, Volatile.Read(ref idleCalls));

			Assert.Same(harness.Host.Failure, logged);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Folder_actions_contain_directory_lookup_failures(bool rootFolder)
		{
			await using LauncherHarness harness = new LauncherHarness(failDirectoryLookup: true);
			OnboardFormTestCoordinator coordinator = new OnboardFormTestCoordinator(harness.Inputs);
			Journey journey = MakeJourney("folder-action");
			Assert.True(journey.TryTransition(JourneyState.Running));
			coordinator.Enqueue(journey);
			using UnrealOnboardViewModel owner = new UnrealOnboardViewModel(coordinator, harness.Launcher);
			JourneyViewModel row = Assert.IsType<JourneyViewModel>(Assert.Single(owner.Journeys.Items));
			Assert.True(owner.Journeys.CanOpenJourneysLocation);
			Assert.True(row.CanOpenLog);
			Exception? escaped = Record.Exception(() =>
			{
				if (rootFolder)
				{
					owner.Journeys.OpenJourneysLocation();
				}
				else
				{
					row.OpenLogLocation();
				}
			});
			Assert.Null(escaped);
			Assert.IsType<AppDirectoryException>(await harness.Logger.Error.Task.WaitAsync(TimeSpan.FromSeconds(5)));
		}

		[AvaloniaFact]
		public async Task Opening_a_log_for_a_journey_that_never_ran_does_not_create_an_empty_folder()
		{
			await using LauncherHarness harness = new LauncherHarness();
			DirectoryReference directory = harness.Coordinator.GetJourneyDirectory("never-ran");
			harness.Launcher.OpenJourneyLogLocation("never-ran");
			Assert.False(DirectoryReference.Exists(directory));
			Assert.Empty(harness.Logger.Exceptions);
		}

		[AvaloniaFact]
		public async Task OpenFlightPlanAsync_contains_a_failure_to_show_its_message_window()
		{
			await using LauncherHarness harness = new LauncherHarness();

			harness.Launcher.OpenFlightPlanAsync("missing-pass");
			Exception logged = await harness.Logger.Error.Task.WaitAsync(TimeSpan.FromSeconds(5));

			Assert.Same(harness.Host.Failure, logged);
		}

		[AvaloniaFact]
		public async Task A_depot_path_link_opens_its_pass_without_replacing_a_stored_pass_of_the_same_name()
		{
			const string depotPath = "//depot/usr/onboard/fixture-pass.json";
			const string storedTicket = """{"version":"v0.02","description":"Stored","stream":"//Project/Main"}""";
			const string linkedTicket = """{"version":"v0.02","description":"Linked","stream":"//Project/Linked"}""";
			TaskCompletionSource revisionsChecked = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			await using LauncherHarness harness = new LauncherHarness(() => LegRegistry.Build(new[] { new RetryLeg() }),
				printAsync: (path, _) =>
				{
					// The depot file has one revision, so the print of #2 ends the comparison with the stored pass.
					if (path == depotPath + "#2")
					{
						revisionsChecked.TrySetResult();
					}
					return Task.FromResult<string?>(path == depotPath || path == depotPath + "#1" ? linkedTicket : null);
				});
			harness.Host.CaptureWindows = true;
			TaskCompletionSource<Control> shown = new TaskCompletionSource<Control>(TaskCreationOptions.RunContinuationsAsynchronously);
			harness.Host.BeforeShow = content => shown.TrySetResult(content);
			// The file source wins id collisions, so a link stored under the depot file's name would replace this pass.
			FileReference stored = FileReference.Combine(harness.DataDirectory, "file-passes", "fixture-pass.json");
			DirectoryReference.CreateDirectory(stored.Directory);
			FileReference.WriteAllText(stored, storedTicket);

			harness.Launcher.OpenFlightPlanFromDepotPathAsync(depotPath);
			FlightPlanViewModel plan = Assert.IsType<FlightPlanViewModel>((await shown.Task.WaitAsync(TimeSpan.FromSeconds(5))).DataContext);

			try
			{
				// The cleanup of earlier link copies runs after the window shows, and must keep a pass that is no revision of the file.
				await revisionsChecked.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Equal(depotPath, plan.Package?.Identifier);
				Assert.Equal(linkedTicket, plan.Package?.RawJson);
				Assert.Equal(storedTicket, FileReference.ReadAllText(stored));
				Assert.Equal("Stored", Assert.Single(harness.Coordinator.AddedFilePasses).Label);
			}
			finally
			{
				plan.Cancel();
			}
		}

		[AvaloniaFact]
		public async Task A_depot_path_link_removes_the_copy_an_earlier_link_saved()
		{
			const string depotPath = "//depot/usr/onboard/fixture-pass.json";
			const string savedTicket = """{"version":"v0.02","description":"Saved","stream":"//Project/Main"}""";
			const string linkedTicket = """{"version":"v0.02","description":"Linked","stream":"//Project/Linked"}""";
			// The depot file changed after an earlier link saved its first revision.
			await using LauncherHarness harness = new LauncherHarness(() => LegRegistry.Build(new[] { new RetryLeg() }),
				printAsync: (path, _) => Task.FromResult<string?>(path switch
				{
					depotPath => linkedTicket,
					depotPath + "#1" => savedTicket,
					depotPath + "#2" => linkedTicket,
					_ => null,
				}));
			harness.Host.CaptureWindows = true;
			TaskCompletionSource<Control> shown = new TaskCompletionSource<Control>(TaskCreationOptions.RunContinuationsAsynchronously);
			harness.Host.BeforeShow = content => shown.TrySetResult(content);
			TaskCompletionSource catalogChanged = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			harness.Coordinator.CatalogChanged += () => catalogChanged.TrySetResult();
			FileReference saved = FileReference.Combine(harness.DataDirectory, "file-passes", "fixture-pass.json");
			DirectoryReference.CreateDirectory(saved.Directory);
			FileReference.WriteAllText(saved, savedTicket);

			harness.Launcher.OpenFlightPlanFromDepotPathAsync(depotPath);
			FlightPlanViewModel plan = Assert.IsType<FlightPlanViewModel>((await shown.Task.WaitAsync(TimeSpan.FromSeconds(5))).DataContext);

			try
			{
				// The saved copy no longer updates from the depot, so the catalog must stop listing it.
				await catalogChanged.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Equal(linkedTicket, plan.Package?.RawJson);
				Assert.False(FileReference.Exists(saved));
				Assert.Empty(harness.Coordinator.AddedFilePasses);
			}
			finally
			{
				plan.Cancel();
			}
		}

		[AvaloniaTheory]
		[InlineData("""{"version":"v0.02","description":"Linked","stream":"//Project/Linked"}""", "Linked")]
		[InlineData("""{"version":"v0.02","stream":"//Project/Linked"}""", "fixture-pass.json")]
		public async Task A_depot_path_link_heads_its_flight_plan_with_the_pass_label_or_else_the_depot_file_name(string ticket, string heading)
		{
			const string depotPath = "//depot/usr/onboard/fixture-pass.json";
			await using LauncherHarness harness = new LauncherHarness(() => LegRegistry.Build(new[] { new RetryLeg() }),
				printAsync: (path, _) => Task.FromResult<string?>(path == depotPath ? ticket : null));
			harness.Host.CaptureWindows = true;
			TaskCompletionSource<Control> shown = new TaskCompletionSource<Control>(TaskCreationOptions.RunContinuationsAsynchronously);
			harness.Host.BeforeShow = content => shown.TrySetResult(content);

			harness.Launcher.OpenFlightPlanFromDepotPathAsync(depotPath);
			FlightPlanViewModel plan = Assert.IsType<FlightPlanViewModel>((await shown.Task.WaitAsync(TimeSpan.FromSeconds(5))).DataContext);

			try
			{
				// The window sizes to its content, so a heading of the full depot path would widen it.
				Assert.Equal(heading, plan.Identifier);
			}
			finally
			{
				plan.Cancel();
			}
		}

		[AvaloniaFact]
		public async Task A_host_failure_after_input_collection_cancellation_is_logged()
		{
			using CancellationTokenSource caller = new CancellationTokenSource();
			await using LauncherHarness harness = new LauncherHarness(workspaces: new FakeWorkspaces());
			harness.Host.BeforeShow = _ => caller.Cancel();

			Task<OnboardFormResult?> collecting = harness.Launcher.ShowFlightPlanAsync(new OnboardInputDraft(MakeJourney("cancelled-open").Pass), ct: caller.Token);
			OperationCanceledException exception = await Assert.ThrowsAnyAsync<OperationCanceledException>(() => collecting.WaitAsync(TimeSpan.FromSeconds(5)));

			Assert.Equal(caller.Token, exception.CancellationToken);
			Assert.True(collecting.IsCanceled);
			Assert.Same(harness.Host.Failure, await harness.Logger.Error.Task.WaitAsync(TimeSpan.FromSeconds(5)));
			Assert.Empty(harness.Coordinator.Active);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Input_collection_shows_the_window_before_slow_discovery_and_can_close_immediately(bool cancelCaller)
		{
			FakeWorkspaces workspaces = new FakeWorkspaces { Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously) };
			await using LauncherHarness harness = new LauncherHarness(workspaces: workspaces);
			harness.Host.CaptureWindows = true;
			OnboardInputDraft draft = new OnboardInputDraft(MakeJourney("inputs").Pass)
			{
				Values = new Dictionary<string, string?> { [OnboardInputNames.Port] = "ssl:fixture:1666", [OnboardInputNames.User] = "fixture-user" },
			};
			using CancellationTokenSource caller = new CancellationTokenSource();
			Task<OnboardFormResult?> collecting = harness.Launcher.ShowFlightPlanAsync(draft, acceptOnConfirm: false, caller.Token);
			CancellationToken discovery = await workspaces.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Single(harness.Host.Windows);
			FlightPlanViewModel form = Assert.IsType<FlightPlanViewModel>(Assert.Single(harness.Host.Contents).DataContext);
			Assert.True(form.IsCheckingInputs);
			Assert.False(collecting.IsCompleted);
			if (cancelCaller)
			{
				caller.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => collecting.WaitAsync(TimeSpan.FromSeconds(5)));
			}
			else
			{
				form.Cancel();
				Assert.Null(await collecting.WaitAsync(TimeSpan.FromSeconds(5)));
			}
			Assert.True(discovery.IsCancellationRequested);
			Assert.Empty(harness.Coordinator.Active);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Caller_cancellation_after_acceptance_returns_the_accepted_journey_id(bool closeDuringAcceptance)
		{
			using CancellationTokenSource caller = new CancellationTokenSource();
			Journey? accepted = null;
			Task cancellation = Task.CompletedTask;
			await using LauncherHarness harness = new LauncherHarness(workspaces: new FakeWorkspaces());
			harness.Host.CaptureWindows = true;
			OnboardInputDraft draft = new OnboardInputDraft(MakeJourney("inputs").Pass)
			{
				Values = new Dictionary<string, string?>
				{
					[OnboardInputNames.Port] = "ssl:fixture:1666",
					[OnboardInputNames.User] = "fixture-user",
					[OnboardInputNames.Client] = "fixture-client",
					[OnboardInputNames.Root] = Path.Combine(Path.GetTempPath(), "accepted-workspace"),
				},
			};
			FieldInfo? coordinatorField = typeof(FlightPlanViewModel).GetField("_coordinator", BindingFlags.Instance | BindingFlags.NonPublic);
			Assert.NotNull(coordinatorField);
			OnboardFormTestCoordinator coordinator = new OnboardFormTestCoordinator(harness.Inputs);
			TaskCompletionSource injecting = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			object? openingDataContext = null;
			harness.Host.BeforeShow = content =>
			{
				openingDataContext = content.DataContext;
				try
				{
					coordinatorField.SetValue(openingDataContext, coordinator);
					injecting.TrySetResult();
				}
				catch (Exception exception)
				{
					injecting.TrySetException(exception);
				}
			};
			Task<OnboardFormResult?> collecting = harness.Launcher.ShowFlightPlanAsync(draft, ct: caller.Token);
			await injecting.Task.WaitAsync(TimeSpan.FromSeconds(5));
			FlightPlanViewModel form = Assert.IsType<FlightPlanViewModel>(openingDataContext);
			Assert.Same(form, Assert.Single(harness.Host.Contents).DataContext);
			CapturedWindow window = Assert.Single(harness.Host.Windows);
			coordinator.Accepted = journey =>
			{
				accepted = journey;
				cancellation = caller.CancelAsync();
				if (closeDuringAcceptance)
				{
					window.Close();
				}
			};
			TaskCompletionSource ready = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			form.PropertyChanged += (_, _) =>
			{
				if (form.CanLaunch)
				{
					ready.TrySetResult();
				}
			};
			if (form.CanLaunch)
			{
				ready.TrySetResult();
			}
			await ready.Task.WaitAsync(TimeSpan.FromSeconds(5));
			await form.CheckInputsAsync();
			Assert.True(form.CanConfirm);
			await form.ConfirmAsync();
			await cancellation.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.NotNull(accepted);

			OnboardFormResult result = Assert.IsType<OnboardFormResult>(await collecting.WaitAsync(TimeSpan.FromSeconds(5)));
			Assert.True(caller.IsCancellationRequested);
			Assert.Equal(accepted.Id, result.JourneyId);
		}

		[AvaloniaTheory]
		[InlineData("Failed")]
		[InlineData("Cancelled")]
		public async Task Retry_opens_one_review_window_and_can_be_reopened_after_dismissal(string outcomeName)
		{
			JourneyState outcome = Enum.Parse<JourneyState>(outcomeName);
			await using LauncherHarness harness = new LauncherHarness(() => LegRegistry.Build(new[] { new RetryLeg() }));
			harness.Host.CaptureWindows = true;
			Journey journey = MakeJourney("original");
			Assert.True(journey.TryTransition(JourneyState.Running));
			Assert.True(journey.TryTransition(outcome));
			using JourneyViewModel detail = new JourneyViewModel(harness.Coordinator, journey, retry: harness.Launcher.RetryJourneyAsync);
			using JourneyViewModel clone = detail.CloneForWindow();
			Assert.True(detail.CanRetry);
			detail.Retry();
			clone.Retry();
			Assert.Single(harness.Host.Windows);
			FlightPlanViewModel plan = Assert.IsType<FlightPlanViewModel>(harness.Host.Contents[0].DataContext);
			Assert.Same(journey.Pass, plan.Package);
			Assert.Empty(harness.Coordinator.Active);
			plan.Cancel();
			detail.Retry();
			Assert.Equal(2, harness.Host.Windows.Count);
			harness.Host.Windows[1].Close();
			Assert.Equal(outcome, journey.State);
		}

		[AvaloniaFact]
		public async Task Retry_discovers_inputs_after_opening_and_keeps_the_recorded_workspace()
		{
			FakeWorkspaces workspaces = new FakeWorkspaces { Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously) };
			await using LauncherHarness harness = new LauncherHarness(workspaces: workspaces);
			harness.Host.CaptureWindows = true;
			Journey journey = MakeJourney("retry-discovery");
			journey.ExecutionContext.Set(DeployLeg.PortKey, "ssl:recorded:1666");
			journey.ExecutionContext.Set(DeployLeg.UserKey, "recorded-user");
			journey.ExecutionContext.Set(DeployLeg.ClientKey, "recorded-client");
			string recordedRoot = Path.Combine(Path.GetTempPath(), "recorded-workspace");
			journey.ExecutionContext.Set(DeployLeg.RootKey, recordedRoot);
			Assert.True(journey.TryTransition(JourneyState.Running));
			Assert.True(journey.TryTransition(JourneyState.Failed));

			harness.Launcher.RetryJourneyAsync(journey);
			FlightPlanViewModel form = Assert.IsType<FlightPlanViewModel>(Assert.Single(harness.Host.Contents).DataContext);
			CancellationToken discovery = default;
			try
			{
				discovery = await workspaces.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.True(form.IsCheckingInputs);
				DeployLegViewModel deploy = Assert.IsType<DeployLegViewModel>(Assert.Single(form.Legs).Instance);
				Assert.Equal("ssl:recorded:1666", deploy.Port);
				Assert.Equal("recorded-user", deploy.User);
				Assert.Equal("recorded-client", deploy.Client);
				Assert.Equal(recordedRoot, deploy.Root);
			}
			finally
			{
				form.Cancel();
			}
			Assert.True(discovery.IsCancellationRequested);
			Assert.Empty(harness.Coordinator.Active);
		}

		[AvaloniaFact]
		public async Task Retry_missing_leg_shows_a_message_without_creating_a_journey()
		{
			await using LauncherHarness harness = new LauncherHarness();
			harness.Host.CaptureWindows = true;
			Journey journey = MakeJourney("missing-leg");
			Assert.True(journey.TryTransition(JourneyState.Running));
			Assert.True(journey.TryTransition(JourneyState.Failed));
			harness.Launcher.RetryJourneyAsync(journey);
			MessageViewModel message = Assert.IsType<MessageViewModel>(Assert.Single(harness.Host.Contents).DataContext);
			Assert.Equal("Retry unavailable", message.Heading);
			Assert.Contains("deploy", message.Body);
			Assert.Empty(harness.Coordinator.Active);
		}

		[AvaloniaFact]
		public async Task Retry_unsupported_leg_explains_the_failure_and_allows_another_attempt()
		{
			await using LauncherHarness harness = new LauncherHarness(() => LegRegistry.Build(new[] { new RetryLeg { SupportsRetry = false } }));
			harness.Host.CaptureWindows = true;
			Journey journey = MakeJourney("unsupported-retry");
			Assert.True(journey.TryTransition(JourneyState.Running));
			Assert.True(journey.TryTransition(JourneyState.Failed));

			for (int attempt = 0; attempt < 2; attempt++)
			{
				harness.Launcher.RetryJourneyAsync(journey);
				Assert.Equal(attempt + 1, harness.Host.Contents.Count);
				MessageViewModel message = Assert.IsType<MessageViewModel>(harness.Host.Contents[attempt].DataContext);
				Assert.Equal("Retry unavailable", message.Heading);
				Assert.Equal("The 'deploy' step does not support restoring saved inputs. Start a new journey from the catalog.", message.Body);
			}
			Assert.Empty(harness.Coordinator.Active);
			Assert.Equal(JourneyState.Failed, journey.State);
		}

		[AvaloniaFact]
		public async Task Retry_unexpected_restore_failure_keeps_internal_details_out_of_the_message()
		{
			InvalidOperationException failure = new InvalidOperationException("Unexpected internal restore detail.");
			await using LauncherHarness harness = new LauncherHarness(() => LegRegistry.Build(new[] { new RetryLeg { RestoreFailure = failure } }));
			harness.Host.CaptureWindows = true;
			Journey journey = MakeJourney("failed-restore");
			Assert.True(journey.TryTransition(JourneyState.Running));
			Assert.True(journey.TryTransition(JourneyState.Failed));

			harness.Launcher.RetryJourneyAsync(journey);

			MessageViewModel message = Assert.IsType<MessageViewModel>(Assert.Single(harness.Host.Contents).DataContext);
			Assert.Equal("Retry unavailable", message.Heading);
			Assert.Contains("See the log for details.", message.Body);
			Assert.DoesNotContain(failure.Message, message.Body);
			Assert.Empty(harness.Coordinator.Active);
		}

		[AvaloniaTheory]
		[InlineData("Queued")]
		[InlineData("Running")]
		[InlineData("Completed")]
		public async Task Retry_is_not_available_for_unfinished_or_successful_journeys(string stateName)
		{
			JourneyState state = Enum.Parse<JourneyState>(stateName);
			await using LauncherHarness harness = new LauncherHarness();
			Journey journey = MakeJourney("not-retryable");
			if (state != JourneyState.Queued)
			{
				Assert.True(journey.TryTransition(JourneyState.Running));
			}
			if (state == JourneyState.Completed)
			{
				Assert.True(journey.TryTransition(state));
			}
			using JourneyViewModel detail = new JourneyViewModel(harness.Coordinator, journey, retry: harness.Launcher.RetryJourneyAsync);
			Assert.False(detail.CanRetry);
			detail.Retry();
			harness.Launcher.RetryJourneyAsync(journey);
			Assert.Equal(0, harness.Host.WindowAttempts);
		}

		[LegType("deploy")]
		sealed class RetryLeg : ILegEditor, ILeg
		{
			public bool IsValid => true;
			public bool SupportsRetry { get; init; } = true;
			public Exception? RestoreFailure { get; init; }
			public event System.ComponentModel.PropertyChangedEventHandler? PropertyChanged { add { } remove { } }
			public bool TryRestoreInputs(IReadOnlyFlightPlanContext context)
			{
				if (RestoreFailure != null)
				{
					throw RestoreFailure;
				}
				return SupportsRetry;
			}
			public void SeedContext(IFlightPlanContext context) { }
			public Task<LegResult> ExecuteAsync(System.Text.Json.Nodes.JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
				=> throw new NotSupportedException();
		}

		sealed class CapturedWindow : IToolboxWindow
		{
			public event Action? Closed;
			public void Activate() { }
			public void Close() => Closed?.Invoke();
		}
		static Journey MakeJourney(string id)
			=> new Journey(
				id,
				"Deploy " + id,
				new BoardingPass("pkg-1", "{\"version\":\"v0.02\",\"stream\":\"//Project/Main\"}", "//Project/Main"),
				new FlightPlanContext(),
				Array.Empty<ResolvedLeg>());

		sealed class LauncherHarness : IAsyncDisposable
		{
			readonly FileReference _settingsFile;
			readonly TempAppDirectories _dirs;

			public UnrealOnboardCoordinator Coordinator { get; }
			public OnboardInputPreparation Inputs { get; }
			public ThrowingHost Host { get; } = new ThrowingHost();
			public CapturingErrorLogger<FlightLauncher> Logger { get; } = new CapturingErrorLogger<FlightLauncher>();
			public FlightLauncher Launcher { get; }
			public DirectoryReference DataDirectory => _dirs.GetDataDirectory();

			public LauncherHarness(Func<LegRegistry>? registry = null, bool failDirectoryLookup = false, FakeWorkspaces? workspaces = null,
				Func<string, CancellationToken, Task<string?>>? printAsync = null)
			{
				_settingsFile = new FileReference(Path.Combine(Path.GetTempPath(), $"uc-flight-launcher-{Guid.NewGuid():N}.json"));
				JsonConfig<UnrealOnboardSettings> settings = new JsonConfig<UnrealOnboardSettings>(_settingsFile);
				BoardingPassParser parser = new BoardingPassParser();
				P4BoardingPassSource p4Source = new P4BoardingPassSource(
					settings,
					new ManifestLoader(NullLogger<ManifestLoader>.Instance),
					new[] { parser },
					NullLogger<P4BoardingPassSource>.Instance,
					printAsync);

				_dirs = new TempAppDirectories { FailLookup = failDirectoryLookup };
				FileBoardingPassSource fileSource = new FileBoardingPassSource(new[] { parser }, _dirs, NullLogger<FileBoardingPassSource>.Instance);
				bool useDeploy = workspaces != null;
				FakeToolService tools = new FakeToolService();
				workspaces ??= new FakeWorkspaces();
				Func<LegRegistry> registryFactory = registry ?? (useDeploy
					? () => LegRegistry.Build(new[] { new DeployLeg(workspaces, tools, new ProcessRunner(), new UnattendedDeployResources()) })
					: () => LegRegistry.Build(Array.Empty<ILeg>()));
				OnboardInputPreparation inputs = new OnboardInputPreparation(registryFactory, workspaces, settings,
					new EmptyEnvironment(), tools, NullLogger<OnboardInputPreparation>.Instance, () => Array.Empty<OnboardDrive>());
				Inputs = inputs;
				Coordinator = new UnrealOnboardCoordinator(
					new ITravelPackageSource[] { fileSource, p4Source },
					new IPackageParser[] { parser },
					journey => new JourneyExecution(journey, _dirs, NullLogger<JourneyExecution>.Instance),
					_dirs,
					new JourneyHistoryStore(_dirs, NullLogger<JourneyHistoryStore>.Instance),
					settings,
					tools,
					NullLogger<UnrealOnboardCoordinator>.Instance, workspaces, inputs);
				Launcher = new FlightLauncher(Coordinator, p4Source, registryFactory, Host, Logger,
					() => new DeployLegViewModel(workspaces, settings, new EmptyEnvironment(), NullLogger<DeployLegViewModel>.Instance));
			}

			public async ValueTask DisposeAsync()
			{
				try
				{
					await Coordinator.StopAsync();
				}
				finally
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
		}

		sealed class EmptyEnvironment : EpicGames.Perforce.IPerforceEnvironment
		{
			public string? GetValue(string name) => null;
			public IReadOnlyDictionary<string, string> GetAllVariables() => ReadOnlyDictionary<string, string>.Empty;
		}

		sealed class FakeWorkspaces : IP4WorkspaceProvider
		{
			public TaskCompletionSource? Gate { get; init; }
			public TaskCompletionSource<CancellationToken> Started { get; } = new TaskCompletionSource<CancellationToken>(TaskCreationOptions.RunContinuationsAsynchronously);
			public async Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct)
			{
				Started.TrySetResult(ct);
				if (Gate != null)
				{
					await Gate.Task.WaitAsync(ct);
				}
				return new P4WorkspaceList(Array.Empty<P4Workspace>(), port, user);
			}
			public Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceValidation(null));
		}

		sealed class CapturingErrorLogger<T> : ILogger<T>
		{
			public List<Exception> Exceptions { get; } = new List<Exception>();
			public TaskCompletionSource<Exception> Error { get; } = new TaskCompletionSource<Exception>(TaskCreationOptions.RunContinuationsAsynchronously);

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (logLevel >= LogLevel.Warning && exception != null)
				{
					Exceptions.Add(exception);
					Error.TrySetResult(exception);
				}
			}
		}

		sealed class ThrowingHost : IToolboxPluginHost
		{
			public bool CaptureWindows { get; set; }
			public Action<Control>? BeforeShow { get; set; }
			public List<Control> Contents { get; } = new List<Control>();
			public List<CapturedWindow> Windows { get; } = new List<CapturedWindow>();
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
				BeforeShow?.Invoke(content);
				if (CaptureWindows)
				{
					Contents.Add(content);
					CapturedWindow window = new CapturedWindow();
					Windows.Add(window);
					return window;
				}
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

			public bool FailLookup { get; init; }
			public DirectoryReference GetDataDirectory() => FailLookup ? throw new AppDirectoryException("Fixture directory lookup failed") : _root;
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
