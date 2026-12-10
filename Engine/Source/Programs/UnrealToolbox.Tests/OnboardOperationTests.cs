// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class OnboardOperationTests
	{
		[Fact]
		public async Task Production_runtime_resolves_without_App_or_presentation_and_uses_the_explicit_root()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();

			Assert.DoesNotContain(runtime.Registrations, descriptor =>
				descriptor.ServiceType == typeof(FlightLauncher)
				|| descriptor.ServiceType == typeof(IToolboxPluginHost)
				|| descriptor.ServiceType == typeof(IToolboxPlugin));
			Assert.IsType<UnrealOnboardCoordinator>(runtime.Coordinator);
			Assert.IsType<HordeToolService>(runtime.Services.GetRequiredService<IHordeToolService>());
			Assert.IsType<DeployLeg>(Assert.Single(runtime.Services.GetServices<ILeg>()));
			Assert.IsType<JourneyHistoryStore>(runtime.Services.GetRequiredService<JourneyHistoryStore>());
			Assert.Equal(DirectoryReference.Combine(runtime.Root, "UnrealOnboard"), runtime.Directories.GetDataDirectory());
			Assert.Equal(DirectoryReference.Combine(runtime.Root, "Cache", "UnrealOnboard"), runtime.Directories.GetCacheDirectory());
			Assert.Equal(RuntimeFixture.ToolId, runtime.Coordinator.DeployToolId);
			Assert.Equal(RuntimeFixture.DeploymentId, runtime.Coordinator.DeployToolPinnedDeploymentId);
			Assert.Equal(0, runtime.Horde.Requests);
		}


		[Fact]
		public async Task Discovery_exposes_defaults_and_accepts_answers_without_starting_a_journey()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			OnboardInputDraft request = await runtime.DraftAsync();
			request = request with { Parameters = new Dictionary<string, BoardingPassParameterValue?>() };
			OnboardInputDescription description = await runtime.Coordinator.DescribeInputsAsync(request, CancellationToken.None);

			Assert.Equal("ssl:fixture:1666", description.Draft.Values[OnboardInputNames.Port]);
			Assert.Equal("fixture-user", description.Draft.Values[OnboardInputNames.User]);
			Assert.Equal(OnboardInputSource.Environment, Assert.Single(description.Fields, field => field.Name == OnboardInputNames.Port).Source);
			OnboardInputField flavor = Assert.Single(description.Fields, field => field.Name == "--flavor");
			Assert.Equal(BoardingPassParameterType.ComboBox, flavor.Type);
			Assert.Equal(new ParameterText("dev"), flavor.Default);
			Assert.Equal(flavor.Default, flavor.EffectiveValue);
			Assert.Contains(flavor.Options, option => option.Disabled);
			Assert.Equal(OnboardInputSource.Settings, Assert.Single(description.Fields, field => field.Name == OnboardInputNames.ToolId).Source);
			Assert.True(Assert.Single(description.Fields, field => field.Name == OnboardInputNames.Stream).Derived);

			OnboardPreparationResult incomplete = await runtime.Coordinator.PrepareAsync(description.Draft, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.InputRequired, incomplete.Status);
			Assert.Null(incomplete.Prepared);
			Assert.Contains(incomplete.Requirements, requirement => requirement.Fields.Contains("--email"));
			Dictionary<string, BoardingPassParameterValue?> answers = new Dictionary<string, BoardingPassParameterValue?>(description.Draft.Parameters)
			{
				["--email"] = new ParameterText("operator@example.test"),
			};
			OnboardPreparationResult ready = await runtime.Coordinator.PrepareAsync(description.Draft with { Parameters = answers }, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.Ready, ready.Status);
			Assert.NotNull(ready.Prepared);
			Assert.Empty(runtime.Coordinator.Active);
			Assert.Empty(runtime.Runner.Runs);
			Assert.Equal(0, runtime.Horde.Requests);
		}

		[Theory]
		[InlineData("--flavor", "retired")]
		[InlineData("--unknown", "value")]
		[InlineData("--email", "invalid")]
		public async Task Unattended_invalid_parameters_return_fields_before_any_acceptance(string name, string value)
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			OnboardInputDraft request = await runtime.DraftAsync();
			Dictionary<string, BoardingPassParameterValue?> parameters = new Dictionary<string, BoardingPassParameterValue?>(request.Parameters)
			{
				[name] = new ParameterText(value),
			};
			OnboardPreparationResult result = await runtime.Coordinator.PrepareAsync(request with { Parameters = parameters }, CancellationToken.None);

			Assert.Equal(OnboardPreparationStatus.ValidationFailed, result.Status);
			Assert.Contains(result.Requirements, requirement => requirement.Fields.Contains(name));
			Assert.Null(result.Prepared);
			Assert.Empty(runtime.Coordinator.Active);
			Assert.Empty(runtime.Runner.Runs);
		}

		[Fact]
		public async Task A_queued_unattended_operation_owns_its_inputs_and_preserves_the_original_ticket()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			runtime.Runner.AutoComplete = false;
			Journey blocker = runtime.Coordinator.Accept(await runtime.PrepareAsync(await runtime.DraftAsync()), CancellationToken.None);
			ProcessHandle blockerHandle = await runtime.Runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));

			OnboardInputDraft request = await runtime.DraftAsync();
			Dictionary<string, string?> values = new Dictionary<string, string?>(request.Values);
			Dictionary<string, BoardingPassParameterValue?> parameters = new Dictionary<string, BoardingPassParameterValue?>(request.Parameters)
			{
				["--name"] = new ParameterText("frozen value with spaces"),
			};
			PreparedOnboardOperation prepared = await runtime.PrepareAsync(request with { Values = values, Parameters = parameters });
			values[OnboardInputNames.Root] = Path.Combine(runtime.Root.FullName, "changed-root");
			parameters["--name"] = new ParameterText("later edit");
			prepared.Inputs.Snapshot()[DeployLeg.WorkspaceReviewKey]["client"] = "snapshot-edit";
			runtime.Coordinator.DeployToolId = "changed-after-preparation";
			runtime.Coordinator.DeployToolPinnedDeploymentId = "changed-pin";
			File.WriteAllText(runtime.TicketPath, """{"version":"v0.02","stream":"//Changed/Stream"}""");

			Journey journey = runtime.Coordinator.Accept(prepared, CancellationToken.None);
			Assert.False(journey.Context is IFlightPlanContext);
			Assert.Throws<InvalidOperationException>(() => journey.ExecutionContext.Set(DeployLeg.RootKey, "changed"));
			journey.Context.Snapshot()[DeployLeg.WorkspaceReviewKey]["client"] = "observer-edit";
			using (IDisposable observation = journey.Output.Subscribe(_ => { }))
			{
				Assert.Equal(JourneyState.Queued, journey.State);
			}
			runtime.Runner.AutoComplete = true;
			blockerHandle.Exit.TrySetResult(0);
			await runtime.Coordinator.WaitForCompletionAsync(blocker.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			JourneyResult result = await runtime.Coordinator.WaitForCompletionAsync(journey.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));

			Assert.Equal(journey.Id, result.JourneyId);
			Assert.Equal(JourneyState.Completed, result.State);
			Assert.Equal(JourneyPersistenceStatus.Succeeded, result.Persistence);
			Assert.Empty(result.Requirements);
			Assert.Empty(result.PersistenceFailures);
			Assert.Equal(2, runtime.Runner.Runs.Count);
			(ContainedLaunch launch, ProcessHandle handle) = runtime.Runner.Runs[1];
			Assert.True(handle.Disposed);
			Assert.True(launch.CloseStandardInput);
			Assert.Contains(RuntimeFixture.ToolId, launch.Executable, StringComparison.Ordinal);
			Assert.Contains(RuntimeFixture.DeploymentId, launch.Executable, StringComparison.Ordinal);
			Assert.Contains("--root=" + runtime.WorkspaceRoot, launch.Arguments);
			Assert.Contains("--name=frozen value with spaces", launch.Arguments);
			Assert.DoesNotContain("--name=later edit", launch.Arguments);
			Assert.Equal(RuntimeFixture.ToolId, journey.Context.Get<string>(DeployLeg.ToolIdKey));
			Assert.Equal("fixture-client", journey.Context.Get<OnboardWorkspaceReview>(DeployLeg.WorkspaceReviewKey)?.Client);
			DirectoryReference directory = runtime.Coordinator.GetJourneyDirectory(journey.Id);
			Assert.Equal(RuntimeFixture.Ticket, File.ReadAllText(JourneyPaths.Ticket(directory).FullName));
			Assert.Equal(RuntimeFixture.Ticket, File.ReadAllText(JourneyPaths.TravelPackage(directory).FullName));
			Assert.Contains("fixture deployment output", File.ReadAllText(JourneyPaths.OutputLog(directory).FullName), StringComparison.Ordinal);
			JourneyRecord record = JsonSerializer.Deserialize<JourneyRecord>(File.ReadAllText(JourneyPaths.Record(directory).FullName), UnrealOnboardJson.Options)!;
			Assert.Equal(journey.Id, record.Id);
			Assert.Equal(JourneyState.Completed, record.Status);
		}

		[Fact]
		public async Task Accepted_workspace_review_and_parameters_round_trip_through_history()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			OnboardInputDraft request = (await runtime.Coordinator.DescribeInputsAsync(await runtime.DraftAsync(), CancellationToken.None)).Draft;
			P4Workspace workspace = new P4Workspace(request.Values[OnboardInputNames.Client]!, runtime.WorkspaceRoot,
				"//Fixture/Previous", request.Values[OnboardInputNames.Port], request.Values[OnboardInputNames.User]);
			runtime.Workspaces.Validate = _ => new P4WorkspaceValidation(null, workspace, StreamComparison: StringComparison.OrdinalIgnoreCase);
			OnboardPreparationResult review = await runtime.Coordinator.PrepareAsync(request, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.ReviewRequired, review.Status);
			PreparedOnboardOperation prepared = await runtime.PrepareAsync(review.Description.Draft with { WorkspaceReview = review.WorkspaceReview });
			runtime.Runner.ExitCode = 1;
			Journey journey = runtime.Coordinator.Accept(prepared, CancellationToken.None);
			JourneyResult result = await runtime.Coordinator.WaitForCompletionAsync(journey.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(JourneyPersistenceStatus.Succeeded, result.Persistence);
			await runtime.Coordinator.StopAsync().WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Empty(runtime.Coordinator.Active);
			Journey restored = Assert.IsType<Journey>(runtime.Coordinator.LoadPastJourney(journey.Id));
			Assert.NotSame(journey, restored);

			OnboardWorkspaceReview restoredReview = Assert.IsType<OnboardWorkspaceReview>(restored.Context.Get<OnboardWorkspaceReview>(DeployLeg.WorkspaceReviewKey));
			Assert.Equal(prepared.Inputs.Get<OnboardWorkspaceReview>(DeployLeg.WorkspaceReviewKey), restoredReview);
			Assert.Equal(workspace, restoredReview.Check.Workspace);
			Assert.Equal(StringComparison.OrdinalIgnoreCase, restoredReview.Check.StreamComparison);
			Assert.True(restored.Context.Get<bool>(DeployLeg.UnattendedKey));
			Assert.Equal(RuntimeFixture.DeploymentId, restored.Context.Get<string>(DeployLeg.ToolPinKey));
			OnboardInputDraft retry = runtime.Coordinator.CreateRetryDraft(restored);
			Assert.True(retry.Unattended);
			Assert.Equal(RuntimeFixture.DeploymentId, retry.Values[OnboardInputNames.ToolPin]);
			Assert.Equal(new ParameterText("operator@example.test"), retry.Parameters["--email"]);
		}

		[Fact]
		public async Task Existing_workspace_review_is_specific_and_a_later_change_blocks_process_launch()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			P4Workspace workspace = new P4Workspace("fixture-client", runtime.WorkspaceRoot, "//Fixture/Old", "ssl:fixture:1666", "fixture-user");
			runtime.Workspaces.Validate = _ => new P4WorkspaceValidation(null, workspace);
			OnboardInputDraft draft = await runtime.DraftAsync();
			OnboardPreparationResult review = await runtime.Coordinator.PrepareAsync(draft, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.ReviewRequired, review.Status);
			Assert.NotNull(review.WorkspaceReview);
			Assert.Equal(1, runtime.Workspaces.Checks);
			Assert.Empty(runtime.Runner.Runs);

			PreparedOnboardOperation prepared = await runtime.PrepareAsync(draft with { WorkspaceReview = review.WorkspaceReview });
			Assert.Equal(2, runtime.Workspaces.Checks);
			runtime.Workspaces.Validate = _ => new P4WorkspaceValidation(null, workspace with { Stream = "//Fixture/ChangedAgain" });
			Journey journey = runtime.Coordinator.Accept(prepared, CancellationToken.None);
			JourneyResult result = await runtime.Coordinator.WaitForCompletionAsync(journey.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(JourneyState.Failed, result.State);
			Assert.Contains(result.Requirements, requirement => requirement.Kind == OnboardRequirementKind.Review);
			Assert.Equal(3, runtime.Workspaces.Checks);
			Assert.Empty(runtime.Runner.Runs);
		}

		[Fact]
		public async Task Reviewed_workspace_reuse_and_stream_change_remain_available_unattended()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			P4Workspace workspace = new P4Workspace("fixture-client", runtime.WorkspaceRoot, "//Fixture/Old", "ssl:fixture:1666", "fixture-user");
			runtime.Workspaces.Validate = _ => new P4WorkspaceValidation(null, workspace);
			OnboardInputDraft draft = await runtime.DraftAsync();
			OnboardPreparationResult review = await runtime.Coordinator.PrepareAsync(draft, CancellationToken.None);
			PreparedOnboardOperation prepared = await runtime.PrepareAsync(draft with { WorkspaceReview = review.WorkspaceReview });
			Journey journey = runtime.Coordinator.Accept(prepared, CancellationToken.None);
			JourneyResult result = await runtime.Coordinator.WaitForCompletionAsync(journey.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(JourneyState.Completed, result.State);
			Assert.Single(runtime.Runner.Runs);
		}

		[Fact]
		public async Task Accepted_journey_observer_failures_are_logged_without_interrupting_execution()
		{
			ObserverLogger logger = new ObserverLogger();
			await using RuntimeFixture runtime = new RuntimeFixture(logger);
			runtime.Runner.AutoComplete = false;
			Journey journey = runtime.Coordinator.Accept(await runtime.PrepareAsync(await runtime.DraftAsync()), CancellationToken.None);
			ProcessHandle handle = await runtime.Runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			InvalidOperationException outputFailure = new InvalidOperationException("output observer fixture");
			InvalidOperationException stateFailure = new InvalidOperationException("state observer fixture");
			using IDisposable outputObserver = journey.Output.Subscribe(_ => throw outputFailure);
			journey.StateChanged += _ => throw stateFailure;

			handle.Exit.TrySetResult(0);
			JourneyResult result = await runtime.Coordinator.WaitForCompletionAsync(journey.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));

			Assert.Equal(JourneyState.Completed, result.State);
			Assert.Equal(JourneyPersistenceStatus.Succeeded, result.Persistence);
			Assert.True(handle.Disposed);
			Assert.Same(outputFailure, await logger.OutputWarning.Task.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Same(stateFailure, await logger.StateWarning.Task.WaitAsync(TimeSpan.FromSeconds(10)));
		}

		[Fact]
		public async Task Historical_journey_output_observer_failures_use_the_coordinator_logger()
		{
			ObserverLogger logger = new ObserverLogger();
			await using RuntimeFixture runtime = new RuntimeFixture(logger);
			Journey journey = runtime.Coordinator.Accept(await runtime.PrepareAsync(await runtime.DraftAsync()), CancellationToken.None);
			JourneyResult result = await runtime.Coordinator.WaitForCompletionAsync(journey.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			await runtime.Coordinator.StopAsync().WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(JourneyPersistenceStatus.Succeeded, result.Persistence);
			Assert.Empty(runtime.Coordinator.Active);
			Journey historical = Assert.IsType<Journey>(runtime.Coordinator.LoadPastJourney(journey.Id));
			Assert.NotSame(journey, historical);
			InvalidOperationException failure = new InvalidOperationException("historical output observer fixture");

			using IDisposable observer = historical.Output.Subscribe(_ => throw failure);

			Assert.Same(failure, await logger.OutputWarning.Task.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Equal(JourneyState.Completed, historical.State);
			Assert.Contains(historical.Output.Snapshot, line => line.Text == "fixture deployment output");
		}

		[Fact]
		public async Task Acceptance_checks_cancellation_runtime_ownership_and_single_consumption()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			await using RuntimeFixture other = new RuntimeFixture();
			PreparedOnboardOperation prepared = await runtime.PrepareAsync(await runtime.DraftAsync());
			Assert.Throws<InvalidOperationException>(() => other.Coordinator.Accept(prepared, CancellationToken.None));
			Assert.Throws<OperationCanceledException>(() => runtime.Coordinator.Accept(prepared, new CancellationToken(canceled: true)));
			Assert.Empty(runtime.Coordinator.Active);
			Assert.Empty(runtime.Runner.Runs);

			Journey journey = runtime.Coordinator.Accept(prepared, CancellationToken.None);
			Assert.Throws<InvalidOperationException>(() => runtime.Coordinator.Accept(prepared, CancellationToken.None));
			JourneyResult result = await runtime.Coordinator.WaitForCompletionAsync(journey.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(JourneyState.Completed, result.State);
			Assert.Single(runtime.Runner.Runs);
			Assert.Empty(other.Runner.Runs);
		}

		[Fact]
		public async Task Cancelling_an_observer_wait_does_not_cancel_execution_but_explicit_cancellation_waits_for_cleanup()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			runtime.Runner.AutoComplete = false;
			runtime.Runner.HoldCleanup = true;
			Journey journey = runtime.Coordinator.Accept(await runtime.PrepareAsync(await runtime.DraftAsync()), CancellationToken.None);
			ProcessHandle handle = await runtime.Runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			using CancellationTokenSource observer = new CancellationTokenSource();
			Task<JourneyResult> observerWait = runtime.Coordinator.WaitForCompletionAsync(journey.Id, observer.Token);
			observer.Cancel();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => observerWait);
			Assert.Equal(JourneyState.Running, journey.State);
			Assert.False(handle.CleanupStarted.Task.IsCompleted);

			Task<JourneyResult> completion = runtime.Coordinator.WaitForCompletionAsync(journey.Id, CancellationToken.None);
			Task<JourneyResult> cancellation = runtime.Coordinator.CancelAsync(journey.Id, CancellationToken.None);
			await handle.CleanupStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.False(completion.IsCompleted);
			Assert.False(cancellation.IsCompleted);
			handle.AllowCleanup.TrySetResult();
			JourneyResult result = await cancellation.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(JourneyState.Cancelled, result.State);
			Assert.True(handle.Disposed);
			Assert.Equal(result, await completion.WaitAsync(TimeSpan.FromSeconds(10)));
		}

		[Fact]
		public async Task Stop_cancels_queued_work_and_waits_for_running_cleanup_without_starting_the_next_process()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			runtime.Runner.AutoComplete = false;
			runtime.Runner.HoldCleanup = true;
			Journey running = runtime.Coordinator.Accept(await runtime.PrepareAsync(await runtime.DraftAsync()), CancellationToken.None);
			ProcessHandle handle = await runtime.Runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Journey queued = runtime.Coordinator.Accept(await runtime.PrepareAsync(await runtime.DraftAsync()), CancellationToken.None);
			PreparedOnboardOperation later = await runtime.PrepareAsync(await runtime.DraftAsync());
			Task stop = runtime.Coordinator.StopAsync();
			await handle.CleanupStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.False(stop.IsCompleted);
			Assert.Throws<InvalidOperationException>(() => runtime.Coordinator.Accept(later, CancellationToken.None));
			handle.AllowCleanup.TrySetResult();
			await stop.WaitAsync(TimeSpan.FromSeconds(10));
			await runtime.Coordinator.StopAsync().WaitAsync(TimeSpan.FromSeconds(10));

			JourneyResult runningResult = await runtime.Coordinator.WaitForCompletionAsync(running.Id, CancellationToken.None);
			JourneyResult queuedResult = await runtime.Coordinator.WaitForCompletionAsync(queued.Id, CancellationToken.None);
			Assert.Equal(JourneyState.Cancelled, runningResult.State);
			Assert.Equal(JourneyState.Cancelled, queuedResult.State);
			Assert.Equal(JourneyPersistenceStatus.NotAttempted, queuedResult.Persistence);
			Assert.False(Directory.Exists(runtime.Coordinator.GetJourneyDirectory(queued.Id).FullName));
			Assert.Single(runtime.Runner.Runs);
			Assert.True(handle.Disposed);
		}

		[Fact]
		public async Task Concurrent_acceptance_and_stop_settle_every_accepted_journey_without_registering_rejected_requests()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			runtime.Runner.AutoComplete = false;
			runtime.Runner.HoldCleanup = true;
			TimeSpan timeout = TimeSpan.FromSeconds(10);
			TaskCompletionSource start = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource ready = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task<Journey?>[] acceptanceTasks = Array.Empty<Task<Journey?>>();
			Task? stopping = null;
			Exception? testFailure = null;
			try
			{
				OnboardInputDraft draft = await runtime.DraftAsync();
				PreparedOnboardOperation blockerInput = await runtime.PrepareAsync(draft);
				PreparedOnboardOperation[] candidates = new PreparedOnboardOperation[4];
				for (int index = 0; index < candidates.Length; index++)
				{
					candidates[index] = await runtime.PrepareAsync(draft);
				}
				PreparedOnboardOperation late = await runtime.PrepareAsync(draft);
				Journey blocker = runtime.Coordinator.Accept(blockerInput, CancellationToken.None);
				ProcessHandle blockerHandle = await runtime.Runner.Started.Task.WaitAsync(timeout);
				int remaining = candidates.Length + 1;
				async Task RendezvousAsync()
				{
					if (Interlocked.Decrement(ref remaining) == 0)
					{
						ready.TrySetResult();
					}
					await start.Task.WaitAsync(timeout);
				}

				acceptanceTasks = candidates.Select(candidate => Task.Run<Journey?>(async () =>
				{
					await RendezvousAsync();
					try
					{
						return runtime.Coordinator.Accept(candidate, CancellationToken.None);
					}
					catch (InvalidOperationException ex) when (ex.GetType() == typeof(InvalidOperationException))
					{
						return null;
					}
				})).ToArray();
				stopping = Task.Run(async () =>
				{
					await RendezvousAsync();
					await runtime.Coordinator.StopAsync();
				});
				await ready.Task.WaitAsync(timeout);
				start.TrySetResult();

				Journey?[] outcomes = await Task.WhenAll(acceptanceTasks).WaitAsync(timeout);
				Journey[] accepted = outcomes.OfType<Journey>().ToArray();
				await blockerHandle.CleanupStarted.Task.WaitAsync(timeout);
				Assert.False(stopping.IsCompleted);
				Assert.Throws<InvalidOperationException>(() => runtime.Coordinator.Accept(late, CancellationToken.None));
				string[] ownedIds = accepted.Select(journey => journey.Id).Append(blocker.Id).Order().ToArray();
				Assert.Equal(ownedIds, runtime.Coordinator.Active.Select(journey => journey.Id).Order().ToArray());
				Assert.Same(blockerHandle, Assert.Single(runtime.Runner.Runs).Handle);
				foreach (Journey journey in accepted)
				{
					JourneyResult result = await runtime.Coordinator.WaitForCompletionAsync(journey.Id, CancellationToken.None).WaitAsync(timeout);
					Assert.Equal(JourneyState.Cancelled, result.State);
					Assert.NotNull(result.EndedAt);
					Assert.Equal(JourneyPersistenceStatus.NotAttempted, result.Persistence);
					Assert.False(Directory.Exists(runtime.Coordinator.GetJourneyDirectory(journey.Id).FullName));
				}

				blockerHandle.AllowCleanup.TrySetResult();
				await stopping.WaitAsync(timeout);
				JourneyResult blockerResult = await runtime.Coordinator.WaitForCompletionAsync(blocker.Id, CancellationToken.None).WaitAsync(timeout);
				Assert.Equal(JourneyState.Cancelled, blockerResult.State);
				Assert.True(blockerHandle.Disposed);
				Assert.Same(blockerHandle, Assert.Single(runtime.Runner.Runs).Handle);
				Assert.All(runtime.Coordinator.Active, journey => Assert.Contains(journey.Id, ownedIds));
			}
			catch (Exception exception)
			{
				testFailure = exception;
				throw;
			}
			finally
			{
				runtime.Runner.AutoComplete = true;
				runtime.Runner.HoldCleanup = false;
				start.TrySetResult();
				runtime.Runner.ReleaseAll();
				IEnumerable<Task> workers = acceptanceTasks;
				if (stopping != null)
				{
					workers = workers.Append(stopping);
				}
				try
				{
					await Task.WhenAll(workers).WaitAsync(timeout);
				}
				catch (Exception cleanupFailure) when (testFailure != null)
				{
					throw new AggregateException("The test and its worker cleanup both failed.", testFailure, cleanupFailure);
				}
			}
		}

		[Fact]
		public async Task Precancelled_owned_work_returns_a_cancelled_task_without_starting()
		{
			await using OnboardWorkLifetime work = new OnboardWorkLifetime(NullLogger<OnboardWorkLifetime>.Instance);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();
			bool started = false;

			Task<bool> task = work.RunRetainedAsync(_ =>
			{
				started = true;
				return Task.FromResult(true);
			}, cancellation.Token);

			Assert.True(task.IsCanceled);
			OperationCanceledException failure = await Assert.ThrowsAnyAsync<OperationCanceledException>(() => task);
			Assert.Equal(cancellation.Token, failure.CancellationToken);
			Assert.False(started);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Coordinator_task_apis_return_cancellation_and_shutdown_failures_in_the_task(bool stopped)
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			if (stopped)
			{
				await runtime.Coordinator.StopAsync().WaitAsync(TimeSpan.FromSeconds(10));
			}
			else
			{
				cancellation.Cancel();
			}

			Task history = runtime.Coordinator.RefreshHistoryAsync(cancellation.Token);
			Task<TravelPackage> resolve = runtime.Coordinator.ResolveAsync("missing", cancellation.Token);

			if (stopped)
			{
				await Assert.ThrowsAsync<ObjectDisposedException>(() => history);
				await Assert.ThrowsAsync<ObjectDisposedException>(() => resolve);
			}
			else
			{
				Assert.True(history.IsCanceled);
				Assert.True(resolve.IsCanceled);
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => history);
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => resolve);
			}
		}

		[Fact]
		public async Task Runtime_shutdown_during_confirmation_reports_acceptance_failure()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			OnboardInputDraft draft = (await runtime.Coordinator.DescribeInputsAsync(await runtime.DraftAsync(), CancellationToken.None)).Draft;
			DeployLegViewModel editor = new DeployLegViewModel(runtime.Workspaces,
				new JsonConfig<UnrealOnboardSettings>(FileReference.Combine(runtime.Root, "UnrealOnboard.json")),
				new FixedPerforceEnvironment(), NullLogger<DeployLegViewModel>.Instance);
			using FlightPlanViewModel form = new FlightPlanViewModel(runtime.Coordinator, draft.Package.Identifier, draft.Package,
				new[] { new FlightPlanLeg(Assert.Single(draft.Package.Legs), editor) }, prefill: draft);
			await form.CheckInputsAsync();
			Assert.True(form.CanLaunch);
			Task? stopping = null;
			editor.PropertyChanged += (_, args) =>
			{
				if (form.IsValidating && args.PropertyName == nameof(DeployLegViewModel.ValidationMessage))
				{
					stopping = runtime.Coordinator.StopAsync();
				}
			};

			await form.ConfirmAsync();
			Assert.NotNull(stopping);
			await stopping.WaitAsync(TimeSpan.FromSeconds(10));

			Assert.Contains("Couldn't start the journey", form.InputValidationMessage);
			Assert.DoesNotContain("workspace settings", form.InputValidationMessage);
			Assert.False(form.CanLaunch);
			Assert.Empty(runtime.Coordinator.Active);
			Assert.Empty(runtime.Runner.Runs);
			Assert.False(form.Result.IsCompleted);
		}

		[Fact]
		public async Task Disposing_runtime_services_waits_for_accepted_process_cleanup()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			runtime.Runner.AutoComplete = false;
			runtime.Runner.HoldCleanup = true;
			Journey journey = runtime.Coordinator.Accept(await runtime.PrepareAsync(await runtime.DraftAsync()), CancellationToken.None);
			ProcessHandle handle = await runtime.Runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Task<JourneyResult> completion = runtime.Coordinator.WaitForCompletionAsync(journey.Id, CancellationToken.None);

			Task dispose = runtime.Services.DisposeAsync().AsTask();
			await handle.CleanupStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.False(dispose.IsCompleted);
			Assert.False(completion.IsCompleted);
			handle.AllowCleanup.TrySetResult();
			await dispose.WaitAsync(TimeSpan.FromSeconds(10));

			Assert.True(handle.Disposed);
			Assert.Equal(JourneyState.Cancelled, (await completion).State);
		}

		[Fact]
		public async Task Retry_uses_the_saved_package_and_confirmed_inputs_after_the_catalog_file_changes()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			runtime.Runner.ExitCode = 23;
			runtime.Runner.AutoComplete = false;
			OnboardInputDraft draft = await runtime.DraftAsync();
			Dictionary<string, BoardingPassParameterValue?> parameters = new Dictionary<string, BoardingPassParameterValue?>(draft.Parameters)
			{
				["--name"] = null,
			};
			Journey original = runtime.Coordinator.Accept(await runtime.PrepareAsync(draft with { Parameters = parameters }), CancellationToken.None);
			ProcessHandle firstRun = await runtime.Runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			original.ExecutionContext.Set("execution.result", "previous-runtime-output");
			firstRun.Exit.TrySetResult(23);
			JourneyResult failed = await runtime.Coordinator.WaitForCompletionAsync(original.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(JourneyState.Failed, failed.State);
			File.WriteAllText(runtime.TicketPath, """{"version":"v0.02","stream":"//Changed/Stream"}""");
			runtime.Coordinator.RemoveFile(draft.Package.Identifier);

			Journey saved = Assert.IsType<Journey>(runtime.Coordinator.LoadPastJourney(original.Id));
			Assert.Equal("previous-runtime-output", saved.Context.Get<string>("execution.result"));
			OnboardInputDraft retry = runtime.Coordinator.CreateRetryDraft(saved);
			Assert.Equal(RuntimeFixture.Ticket, retry.Package.RawJson);
			Assert.True(retry.Parameters.ContainsKey("--name"));
			Assert.Null(retry.Parameters["--name"]);
			PreparedOnboardOperation prepared = await runtime.PrepareAsync(retry);
			Assert.DoesNotContain("execution.result", prepared.Inputs.Snapshot().Keys);
			Assert.Equal(RuntimeFixture.ToolId, prepared.Inputs.Get<string>(DeployLeg.ToolIdKey));
			runtime.Runner.ExitCode = 0;
			runtime.Runner.AutoComplete = true;
			Journey rerun = runtime.Coordinator.Accept(prepared, CancellationToken.None);
			Assert.NotEqual(original.Id, rerun.Id);
			JourneyResult result = await runtime.Coordinator.WaitForCompletionAsync(rerun.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(JourneyState.Completed, result.State);
			Assert.DoesNotContain(runtime.Runner.Runs[1].Launch.Arguments, argument => argument.StartsWith("--name=", StringComparison.Ordinal));
		}

		[Fact]
		public async Task Terminal_journey_remains_available_when_the_final_record_cannot_be_written()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows mandatory file locking.");
			await using RuntimeFixture runtime = new RuntimeFixture();
			runtime.Runner.AutoComplete = false;
			Journey journey = runtime.Coordinator.Accept(await runtime.PrepareAsync(await runtime.DraftAsync()), CancellationToken.None);
			ProcessHandle handle = await runtime.Runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			FileReference record = JourneyPaths.Record(runtime.Coordinator.GetJourneyDirectory(journey.Id));
			using FileStream readOnly = new FileStream(record.FullName, FileMode.Open, FileAccess.Read, FileShare.Read);
			Assert.Contains(runtime.Coordinator.History, summary => summary.Id == journey.Id);

			handle.Exit.TrySetResult(0);
			JourneyResult result = await runtime.Coordinator.WaitForCompletionAsync(journey.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(JourneyState.Completed, Assert.Single(runtime.Coordinator.History, summary => summary.Id == journey.Id).Status);
			await runtime.Coordinator.RefreshHistoryAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(JourneyState.Completed, Assert.Single(runtime.Coordinator.History, summary => summary.Id == journey.Id).Status);
			await runtime.Coordinator.StopAsync().WaitAsync(TimeSpan.FromSeconds(10));

			Assert.Equal(JourneyState.Completed, result.State);
			Assert.Equal(JourneyPersistenceStatus.Failed, result.Persistence);
			Assert.Contains(result.PersistenceFailures, failure => failure.FileName == "journey.json");
			Assert.Contains(journey, runtime.Coordinator.Active);
			Assert.Same(journey, runtime.Coordinator.LoadPastJourney(journey.Id));
			JourneyRecord saved = JsonSerializer.Deserialize<JourneyRecord>(File.ReadAllText(record.FullName), UnrealOnboardJson.Options)!;
			Assert.Equal(JourneyState.Running, saved.Status);
		}

		[Fact]
		public async Task Midrun_low_space_reports_a_requirement_only_after_contained_process_cleanup()
		{
			await using RuntimeFixture runtime = new RuntimeFixture();
			runtime.Runner.AutoComplete = false;
			runtime.Runner.HoldCleanup = true;
			TaskCompletionSource tick = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			runtime.WaitForResourcePoll = ct => tick.Task.WaitAsync(ct);
			Journey journey = runtime.Coordinator.Accept(await runtime.PrepareAsync(await runtime.DraftAsync()), CancellationToken.None);
			ProcessHandle handle = await runtime.Runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Task<JourneyResult> completion = runtime.Coordinator.WaitForCompletionAsync(journey.Id, CancellationToken.None);
			runtime.AvailableFreeSpace = _ => (32L << 30) - 1;
			tick.TrySetResult();
			await handle.CleanupStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.False(completion.IsCompleted);
			handle.AllowCleanup.TrySetResult();
			JourneyResult result = await completion.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(JourneyState.Failed, result.State);
			Assert.True(handle.Disposed);
			Assert.Contains(result.Requirements, requirement => requirement.Kind == OnboardRequirementKind.Resource);
		}

		sealed class RuntimeFixture : IAsyncDisposable
		{
			public const string ToolId = "fixture-deploy";
			public const string DeploymentId = "fixture-deployment";
			public const string Ticket = """
				{
				  "version": "v0.02",
				  "description": "Fixture deployment",
				  "stream": "//Fixture/Main",
				  "parameters": {
				    "--flavor": { "type": "combobox", "label": "Flavor", "default": "dev", "options": [ { "value": "dev", "label": "Development" }, { "value": "retired", "label": "Retired", "disabled": true } ] },
				    "--name": { "type": "string", "label": "Name", "default": "initial" },
				    "--email": { "type": "email", "label": "Email", "required": true }
				  }
				}
				""";
			public DirectoryReference Root { get; } = new DirectoryReference(Path.Combine(Path.GetTempPath(), "onboard-operation-" + Guid.NewGuid().ToString("N")));
			public ServiceCollection Registrations { get; } = new ServiceCollection();
			public ServiceProvider Services { get; }
			public UnrealOnboardCoordinator Coordinator { get; }
			public IAppDirectories<UnrealOnboardPlugin> Directories { get; }
			public RecordingHordeProvider Horde { get; } = new RecordingHordeProvider();
			public WorkspaceProvider Workspaces { get; } = new WorkspaceProvider();
			public RecordingProcessRunner Runner { get; } = new RecordingProcessRunner();
			public string WorkspaceRoot => Path.Combine(Root.FullName, "workspace");
			public Func<string, long> AvailableFreeSpace { get; set; } = _ => 64L << 30;
			public Func<CancellationToken, Task> WaitForResourcePoll { get; set; } = ct => Task.Delay(TimeSpan.FromSeconds(1), ct);
			public string TicketPath => Path.Combine(Root.FullName, "source-ticket.json");

			public RuntimeFixture(ILogger<UnrealOnboardCoordinator>? logger = null)
			{
				DirectoryReference.CreateDirectory(Root);
				File.WriteAllText(Path.Combine(Root.FullName, "UnrealOnboard.json"),
					"""{ "deployToolId": "fixture-deploy", "deployToolPinnedDeploymentId": "fixture-deployment" }""");
				Registrations.AddLogging();
				if (logger != null)
				{
					Registrations.AddSingleton(logger);
				}
				Registrations.AddSingleton<IHordeClientProvider>(Horde);
				Registrations.AddSingleton<IProcessRunner>(Runner);
				Registrations.AddSingleton(new JsonConfig<PerforceConnectionSettings>(
					FileReference.Combine(Root, "PerforceConnections.json")));
				Registrations.AddUnrealOnboardRuntime(Root);
				Registrations.AddSingleton<IPerforceEnvironment>(new FixedPerforceEnvironment());
				Registrations.AddSingleton<IP4WorkspaceProvider>(Workspaces);
				Registrations.AddSingleton(new UnattendedDeployResources(path => AvailableFreeSpace(path), ct => WaitForResourcePoll(ct)));
				Services = Registrations.BuildServiceProvider(new ServiceProviderOptions { ValidateOnBuild = true, ValidateScopes = true });
				Coordinator = Services.GetRequiredService<UnrealOnboardCoordinator>();
				Directories = Services.GetRequiredService<IAppDirectories<UnrealOnboardPlugin>>();
				DirectoryReference cachedTool = DirectoryReference.Combine(Directories.GetCacheDirectory(), ToolId, DeploymentId);
				DirectoryReference.CreateDirectory(cachedTool);
				File.WriteAllText(Path.Combine(cachedTool.FullName, ".horde-version"), "fixture");
				File.WriteAllText(Path.Combine(cachedTool.FullName, "deploy.exe"), "The process boundary is replaced in this test.");
			}

			public string AddTicket(string contents)
			{
				File.WriteAllText(TicketPath, contents);
				return Assert.IsType<CatalogEntry>(Coordinator.IngestFile(TicketPath)).Identifier;
			}

			public async Task<OnboardInputDraft> DraftAsync()
			{
				string identifier = AddTicket(Ticket);
				TravelPackage package = await Coordinator.ResolveAsync(identifier, CancellationToken.None);
				return new OnboardInputDraft(package)
				{
					Values = new Dictionary<string, string?>
					{
						[OnboardInputNames.Client] = "fixture-client",
						[OnboardInputNames.Root] = WorkspaceRoot,
					},
					Parameters = new Dictionary<string, BoardingPassParameterValue?> { ["--email"] = new ParameterText("operator@example.test") },
					Unattended = true,
				};
			}

			public async Task<PreparedOnboardOperation> PrepareAsync(OnboardInputDraft draft)
			{
				OnboardPreparationResult result = await Coordinator.PrepareAsync(draft, CancellationToken.None);
				Assert.Equal(OnboardPreparationStatus.Ready, result.Status);
				return Assert.IsType<PreparedOnboardOperation>(result.Prepared);
			}

			public async ValueTask DisposeAsync()
			{
				Runner.ReleaseAll();
				await Services.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(15));
				try
				{
					Directory.Delete(Root.FullName, recursive: true);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
				}
			}
		}

		sealed class ObserverLogger : ILogger<UnrealOnboardCoordinator>
		{
			public TaskCompletionSource<Exception> OutputWarning { get; } = new TaskCompletionSource<Exception>(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource<Exception> StateWarning { get; } = new TaskCompletionSource<Exception>(TaskCreationOptions.RunContinuationsAsynchronously);
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (logLevel == LogLevel.Warning && exception != null)
				{
					string message = formatter(state, exception);
					if (message == "An Onboard output observer failed.")
					{
						OutputWarning.TrySetResult(exception);
					}
					if (message == "An Onboard journey observer failed.")
					{
						StateWarning.TrySetResult(exception);
					}
				}
			}
		}

		sealed class FixedPerforceEnvironment : IPerforceEnvironment
		{
			public string? GetValue(string name) => name switch
			{
				"P4PORT" => "ssl:fixture:1666",
				"P4USER" => "fixture-user",
				"P4CLIENT" => "fixture-client",
				_ => null,
			};
			public IReadOnlyDictionary<string, string> GetAllVariables() => ReadOnlyDictionary<string, string>.Empty;
		}

		sealed class RecordingHordeProvider : IHordeClientProvider
		{
			int _requests;
			public int Requests => Volatile.Read(ref _requests);
			public event Action? OnStateChanged { add { } remove { } }
			public event Action? OnAccessTokenStateChanged { add { } remove { } }
			public void Reset() { }
			public IHordeClientRef? GetClientRef()
			{
				Interlocked.Increment(ref _requests);
				return null;
			}
		}

		sealed class WorkspaceProvider : IP4WorkspaceProvider
		{
			int _checks;
			public int Checks => Volatile.Read(ref _checks);
			public Func<int, P4WorkspaceValidation> Validate { get; set; } = _ => new P4WorkspaceValidation(null);
			public Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct)
			{
				ct.ThrowIfCancellationRequested();
				return Task.FromResult(new P4WorkspaceList(Array.Empty<P4Workspace>(), port, user));
			}

			public Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
			{
				ct.ThrowIfCancellationRequested();
				return Task.FromResult(Validate(Interlocked.Increment(ref _checks)));
			}
		}

		sealed class RecordingProcessRunner : IProcessRunner
		{
			readonly object _gate = new object();
			readonly List<(ContainedLaunch Launch, ProcessHandle Handle)> _runs = new List<(ContainedLaunch, ProcessHandle)>();
			public bool AutoComplete { get; set; } = true;
			public bool HoldCleanup { get; set; }
			public int ExitCode { get; set; }
			public TaskCompletionSource<ProcessHandle> Started { get; } = new TaskCompletionSource<ProcessHandle>(TaskCreationOptions.RunContinuationsAsynchronously);
			public IReadOnlyList<(ContainedLaunch Launch, ProcessHandle Handle)> Runs
			{
				get
				{
					lock (_gate)
					{
						return _runs.ToArray();
					}
				}
			}

			public void Start(ILaunchBlock launch) => throw new NotSupportedException();
			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch)
			{
				ContainedLaunch contained = Assert.IsType<ContainedLaunch>(launch);
				ProcessHandle handle = new ProcessHandle(AutoComplete, HoldCleanup, ExitCode);
				lock (_gate)
				{
					_runs.Add((contained, handle));
				}
				if (contained.Output is SplitOutputBlock output)
				{
					output.StdOut(new OutputLine("fixture deployment output", OutputSource.StdOut));
				}
				Started.TrySetResult(handle);
				return handle;
			}

			public void ReleaseAll()
			{
				foreach ((ContainedLaunch _, ProcessHandle handle) in Runs)
				{
					handle.Exit.TrySetResult(0);
					handle.AllowCleanup.TrySetResult();
				}
			}
		}

		sealed class ProcessHandle : IAwaitableProcessHandle
		{
			public TaskCompletionSource<int> Exit { get; } = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource CleanupStarted { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource AllowCleanup { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public bool Disposed { get; private set; }

			public ProcessHandle(bool autoComplete, bool holdCleanup, int exitCode)
			{
				if (autoComplete)
				{
					Exit.TrySetResult(exitCode);
				}
				if (!holdCleanup)
				{
					AllowCleanup.TrySetResult();
				}
			}

			public Task<int> WaitForExitAsync(CancellationToken ct) => Exit.Task.WaitAsync(ct);
			public async ValueTask DisposeAsync()
			{
				CleanupStarted.TrySetResult();
				await AllowCleanup.Task;
				Disposed = true;
			}
		}
	}
}
