// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers <see cref="JourneyExecution"/>, the per-run component a journey binds while it runs: it attaches itself to
	/// its journey at construction, runs the journey's legs in dependency order (D-LC-9) with fail-fast on the first
	/// non-completing leg (REQ-F-8), ends the journey <see cref="JourneyState.Cancelled"/> on its own
	/// <see cref="JourneyExecution.Cancel"/> signal or its caller's token (REQ-F-16), keeps <c>journey.json</c> current at
	/// Running start / after every leg / at the terminal transition, and publishes every output line into the journey's
	/// <see cref="Journey.Output"/> — where a subscriber that attaches mid-storm gets the whole of it exactly once, and
	/// the run's own log subscriber persists each line to <c>output.log</c> exactly once.
	/// <para>
	/// The legs are fakes: only one leg type exists (deploy), it launches deploy.exe, and a boarding pass declares exactly
	/// one entry with an empty <c>DependsOn</c> — so a real multi-leg graph is unreachable.
	/// </para>
	/// </summary>
	public class JourneyExecutionTests
	{
		const string SeedKey = "stage.workspace";
		const string WrittenKey = "stage.synced-cl";

		static TravelPackage MakePass() => new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main");

		/// <summary>One declared entry paired with the leg it resolved to. Its type is its id, as the real deploy entry's
		/// is — execution reads the id, <c>DependsOn</c> and <c>Config</c>; resolving the type already happened.</summary>
		static ResolvedLeg Declare(ILeg leg, string id, params string[] dependsOn)
			=> new ResolvedLeg(new DeclaredLeg(id, id, dependsOn, null), leg);

		static ResolvedLeg Declare(ILeg leg, string id, JsonNode? config, params string[] dependsOn)
			=> new ResolvedLeg(new DeclaredLeg(id, id, dependsOn, config), leg);

		// Construct explicit fixture input before accepting a journey: one input store per journey, each fixture writing its explicit input
		// into it before the journey exists — so what the run starts from is a seeded context, as in the product.
		static Journey MakeJourney(string journeyId, params ResolvedLeg[] legs)
		{
			FlightPlanContext context = new FlightPlanContext();
			foreach (ResolvedLeg leg in legs)
			{
				if (leg.Instance is ScriptedLeg scripted)
				{
					scripted.WriteFixtureInputs(context);
				}
			}
			return new Journey(journeyId, "Deploy Project Main", MakePass(), context, legs);
		}

		static JourneyExecution MakeExecution(IAppDirectories<UnrealOnboardPlugin> dirs, Journey journey)
			=> new JourneyExecution(journey, dirs, NullLogger<JourneyExecution>.Instance);

		static JourneyRecord ReadRecord(DirectoryReference journeyDir)
			=> JsonSerializer.Deserialize<JourneyRecord>(File.ReadAllText(JourneyPaths.Record(journeyDir).FullName), UnrealOnboardJson.Options)!;

		static string? Value(JourneyRecord record, string key)
			=> record.FlightPlan.TryGetValue(key, out JsonNode? node) ? node.GetValue<string>() : null;

		// The journey's output the way every reader of it sees it: the JSONL output.log on disk, nothing in memory. Opened
		// FileShare.ReadWrite because a running journey holds the file open for writing — a reader denying that share
		// cannot open a live journey's log at all.
		static IReadOnlyList<OutputLine> ReadLog(DirectoryReference journeyDir)
		{
			FileReference file = JourneyPaths.OutputLog(journeyDir);
			if (!FileReference.Exists(file))
			{
				return Array.Empty<OutputLine>();
			}
			List<OutputLine> lines = new List<OutputLine>();
			using FileStream stream = new FileStream(file.FullName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
			using StreamReader reader = new StreamReader(stream);
			while (reader.ReadLine() is string text)
			{
				if (text.Length > 0)
				{
					lines.Add(JsonSerializer.Deserialize<OutputLine>(text, UnrealOnboardJson.LogOptions)!);
				}
			}
			return lines;
		}

		// The journey's output as one block of text, for asserting on the cause a failed run reported.
		static string Log(IAppDirectories<UnrealOnboardPlugin> dirs, Journey journey)
			=> string.Join(Environment.NewLine, ReadLog(JourneyPaths.JourneyDir(dirs, journey.Id)).Select(line => line.Text));

		// Accumulates the journey's output into <paramref name="observed"/> the way every subscriber does: each snapshot
		// carries the whole output, so only the part past what this one already took is new to it. The list is locked
		// because the run publishes from its own thread.
		static IDisposable Subscribe(Journey journey, List<OutputLine> observed)
			=> journey.Output.SubscribeInline(snapshot =>
			{
				lock (observed)
				{
					for (int idx = observed.Count; idx < snapshot.Count; idx++)
					{
						observed.Add(snapshot[idx]);
					}
				}
			});

		[Fact]
		public void The_constructor_binds_the_execution_to_the_journey_it_runs()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			Journey journey = MakeJourney("j-attach");

			JourneyExecution execution = MakeExecution(dirs, journey);

			// Attachment is the constructor's own last step, so an orchestrator never performs it separately.
			Assert.Same(execution, journey.Execution);
		}

		[Fact]
		public async Task A_journey_runs_its_legs_in_dependency_order_and_completes()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			List<string> ran = new List<string>();

			// Declared out of dependency order, so list order and dependency order disagree: c waits on b, b on a.
			Journey journey = MakeJourney(
				"j-order",
				Declare(new RecordingLeg(ran, "c"), "c", "b"),
				Declare(new RecordingLeg(ran, "a"), "a"),
				Declare(new RecordingLeg(ran, "b"), "b", "a"));

			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			Assert.Equal(new[] { "a", "b", "c" }, ran);
			Assert.Equal(JourneyState.Completed, journey.State);
		}

		[Fact]
		public async Task A_journey_with_no_legs_completes()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			Journey journey = MakeJourney("j-nolegs");

			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			// Nothing to order and nothing to run, so the journey reaches its terminal state on the empty leg loop.
			Assert.Equal(JourneyState.Completed, journey.State);
			Assert.Equal(JourneyState.Completed, ReadRecord(JourneyPaths.JourneyDir(dirs, journey.Id)).Status);
		}

		[Fact]
		public async Task Independent_legs_run_in_declaration_order()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			List<string> ran = new List<string>();

			Journey journey = MakeJourney("j-ab", Declare(new RecordingLeg(ran, "a"), "a"), Declare(new RecordingLeg(ran, "b"), "b"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			Assert.Equal(new[] { "a", "b" }, ran);

			// With no edge to order them, the package's own order decides — not the ids, and not a sort accident.
			List<string> reversed = new List<string>();
			Journey mirrored = MakeJourney("j-ba", Declare(new RecordingLeg(reversed, "b"), "b"), Declare(new RecordingLeg(reversed, "a"), "a"));
			await MakeExecution(dirs, mirrored).RunAsync(CancellationToken.None);

			Assert.Equal(new[] { "b", "a" }, reversed);
		}

		[Fact]
		public async Task Legs_never_run_concurrently()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			Overlap overlap = new Overlap();

			// Independent legs (no edge between them) are exactly the case a concurrent run would overlap.
			Journey journey = MakeJourney(
				"j-sequential",
				Declare(new OverlapDetectingLeg(overlap), "a"),
				Declare(new OverlapDetectingLeg(overlap), "b"),
				Declare(new OverlapDetectingLeg(overlap), "c"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			Assert.False(overlap.Overlapped);
			Assert.Equal(JourneyState.Completed, journey.State);
		}

		[Fact]
		public async Task Each_leg_is_handed_its_own_declared_config_and_the_journeys_shared_context()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			List<string> ran = new List<string>();
			RecordingLeg configured = new RecordingLeg(ran, "a");
			RecordingLeg plain = new RecordingLeg(ran, "b");
			JsonNode config = JsonNode.Parse("{\"toolId\":\"deploy-tool-windows\"}")!;

			Journey journey = MakeJourney("j-handed", Declare(configured, "a", config), Declare(plain, "b"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			// The declaring entry's own payload reaches only that leg; a leg declaring none is handed null.
			Assert.NotSame(config, configured.SeenConfig);
			Assert.True(JsonNode.DeepEquals(config, configured.SeenConfig));
			Assert.Null(plain.SeenConfig);

			// One store per journey, shared by every leg — the carrier a dependent leg reads an earlier leg's keys from.
			Assert.Same(journey.ExecutionContext, configured.SeenContext);
			Assert.Same(journey.ExecutionContext, plain.SeenContext);
			Assert.Same(journey.Pass, configured.SeenPackage);
			Assert.Equal(JourneyPaths.JourneyDir(dirs, journey.Id).FullName, configured.SeenJourneyDir!.FullName);
		}

		[Fact]
		public async Task A_dependency_cycle_fails_the_journey_naming_the_legs_and_runs_nothing()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			List<string> ran = new List<string>();
			RecordingLeg first = new RecordingLeg(ran, "a");
			RecordingLeg second = new RecordingLeg(ran, "b");

			Journey journey = MakeJourney("j-cycle", Declare(first, "a", "b"), Declare(second, "b", "a"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			// The order is computed before anything runs, so a cycle costs no partial execution — and the walk is
			// iterative, so this returns with a specific message rather than hanging or overflowing the stack.
			Assert.Equal(JourneyState.Failed, journey.State);
			Assert.False(first.Ran);
			Assert.False(second.Ran);

			string log = Log(dirs, journey);
			Assert.Contains("cycle", log, StringComparison.OrdinalIgnoreCase);
			Assert.Contains("'a'", log);
			Assert.Contains("'b'", log);
		}

		[Fact]
		public async Task A_leg_depending_on_itself_fails_the_journey_naming_it()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			List<string> ran = new List<string>();
			RecordingLeg leg = new RecordingLeg(ran, "a");

			Journey journey = MakeJourney("j-selfcycle", Declare(leg, "a", "a"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			Assert.Equal(JourneyState.Failed, journey.State);
			Assert.False(leg.Ran);
			Assert.Contains("cycle", Log(dirs, journey), StringComparison.OrdinalIgnoreCase);
		}

		[Fact]
		public async Task A_dependency_on_a_leg_the_package_never_declares_fails_the_journey_naming_it()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			List<string> ran = new List<string>();
			RecordingLeg leg = new RecordingLeg(ran, "a");

			Journey journey = MakeJourney("j-missingdep", Declare(leg, "a", "does-not-exist"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			// Ignoring the edge would run the leg as if it declared no dependency, masking the authoring mistake.
			Assert.Equal(JourneyState.Failed, journey.State);
			Assert.False(leg.Ran);
			Assert.Contains("'does-not-exist'", Log(dirs, journey));
		}

		[Fact]
		public async Task Two_legs_declared_with_one_id_fail_the_journey_naming_the_id()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			List<string> ran = new List<string>();

			// An id is what a DependsOn entry names, so a shared id leaves every edge to it ambiguous.
			Journey journey = MakeJourney(
				"j-duplicateid",
				new ResolvedLeg(new DeclaredLeg("first", "a", Array.Empty<string>(), null), new RecordingLeg(ran, "first")),
				new ResolvedLeg(new DeclaredLeg("second", "a", Array.Empty<string>(), null), new RecordingLeg(ran, "second")));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			Assert.Equal(JourneyState.Failed, journey.State);
			Assert.Empty(ran);
			Assert.Contains("'a'", Log(dirs, journey));
		}

		[Fact]
		public async Task A_leg_reporting_failure_fails_the_journey_and_starts_no_dependent_leg()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			List<string> ran = new List<string>();
			RecordingLeg failing = new RecordingLeg(ran, "a", LegResult.Failed);
			RecordingLeg dependent = new RecordingLeg(ran, "b");

			Journey journey = MakeJourney("j-failfast", Declare(failing, "a"), Declare(dependent, "b", "a"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			// Fail-fast (REQ-F-8): the first non-completing leg ends the journey with its own outcome and starts nothing
			// further, so the leg whose dependency did not complete is never reached.
			Assert.Equal(new[] { "a" }, ran);
			Assert.False(dependent.Ran);
			Assert.Equal(JourneyState.Failed, journey.State);
			Assert.Equal(JourneyState.Failed, ReadRecord(JourneyPaths.JourneyDir(dirs, journey.Id)).Status);
		}

		[Fact]
		public async Task A_leg_reporting_cancellation_cancels_the_journey_and_starts_no_dependent_leg()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			List<string> ran = new List<string>();
			RecordingLeg cancelled = new RecordingLeg(ran, "a", LegResult.Cancelled);
			RecordingLeg dependent = new RecordingLeg(ran, "b");

			Journey journey = MakeJourney("j-legcancelled", Declare(cancelled, "a"), Declare(dependent, "b", "a"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			// The journey's terminal state is the stopping leg's own outcome: cancellation is a separate terminal state,
			// not a failure (REQ-F-8).
			Assert.False(dependent.Ran);
			Assert.Equal(JourneyState.Cancelled, journey.State);
		}

		[Fact]
		public async Task Horde_tool_failures_keep_the_specific_cause_in_the_result_and_persisted_output()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			HordeToolException failure = new HordeToolException("Failed to provision fixture tool because its cache is unavailable.");
			ScriptedLeg leg = new ScriptedLeg((journeyDir, context, output, ct) => Task.FromException<LegResult>(failure));
			Journey journey = MakeJourney("j-tool-failure", Declare(leg, "a"));
			JourneyExecution execution = MakeExecution(dirs, journey);

			await execution.RunAsync(CancellationToken.None);

			JourneyResult result = Assert.IsType<JourneyResult>(execution.Result);
			Assert.Equal(JourneyState.Failed, journey.State);
			Assert.Equal(JourneyState.Failed, result.State);
			OnboardRequirement requirement = Assert.Single(result.Requirements);
			Assert.Equal(OnboardRequirementKind.Prerequisite, requirement.Kind);
			Assert.Equal(failure.Message, requirement.Message);
			Assert.Equal(new[] { OnboardInputNames.ToolId }, requirement.Fields);
			Assert.Equal("Horde", requirement.Service);
			Assert.Null(requirement.RecoveryAction);
			Assert.Contains(ReadLog(JourneyPaths.JourneyDir(dirs, journey.Id)), line => line.Text == failure.Message);
		}

		[Theory]
		[InlineData((int)HordeToolFailureKind.AuthenticationRequired, true)]
		[InlineData((int)HordeToolFailureKind.AuthorizationDenied, false)]
		[InlineData((int)HordeToolFailureKind.Unavailable, false)]
		[InlineData((int)HordeToolFailureKind.MissingTool, false)]
		[InlineData((int)HordeToolFailureKind.Failure, false)]
		public async Task Only_Horde_sign_in_failures_notify_a_user_who_may_not_be_watching_the_journey(int kind, bool notifies)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			HordeToolException failure = new HordeToolException((HordeToolFailureKind)kind, "Fixture Horde failure.");
			ScriptedLeg leg = new ScriptedLeg((journeyDir, context, output, ct) => Task.FromException<LegResult>(failure));
			Journey journey = MakeJourney("j-tool-notification", Declare(leg, "a"));
			List<string> posted = new List<string>();
			JourneyExecution execution = new JourneyExecution(journey, dirs, NullLogger<JourneyExecution>.Instance,
				file => new StreamWriter(file.FullName, append: true), (title, body) => posted.Add(title));

			await execution.RunAsync(CancellationToken.None);

			// Sign-in is the one failure the user must fix outside the journey. Other failures stay in the journey output.
			Assert.Equal(JourneyState.Failed, journey.State);
			if (notifies)
			{
				Assert.Equal("Unreal Onboard: Horde sign-in required", Assert.Single(posted));
			}
			else
			{
				Assert.Empty(posted);
			}
		}

		[Fact]
		public async Task A_leg_internal_cancellation_without_a_journey_signal_fails_the_journey()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			ScriptedLeg timedOut = new ScriptedLeg((journeyDir, context, output, ct) =>
				Task.FromException<LegResult>(new OperationCanceledException("leg timed out")));
			Journey journey = MakeJourney("j-leg-timeout", Declare(timedOut, "a"));

			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			DirectoryReference journeyDir = JourneyPaths.JourneyDir(dirs, journey.Id);
			Assert.Equal(JourneyState.Failed, journey.State);
			Assert.Equal(JourneyState.Failed, ReadRecord(journeyDir).Status);
			Assert.Contains(ReadLog(journeyDir), line => line.Text == "journey failed: leg timed out");
			Assert.DoesNotContain(ReadLog(journeyDir), line => line.Text == "cancelled");
		}

		[Fact]
		public async Task Nothing_after_a_failed_leg_runs_whether_it_is_chained_to_it_or_not()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			List<string> ran = new List<string>();
			RecordingLeg failing = new RecordingLeg(ran, "a", LegResult.Failed);
			RecordingLeg chained = new RecordingLeg(ran, "b");
			RecordingLeg twiceRemoved = new RecordingLeg(ran, "c");
			RecordingLeg unrelated = new RecordingLeg(ran, "d");

			// 'b' depends on the failed leg, 'c' on 'b' (two edges away), 'd' on nothing at all.
			Journey journey = MakeJourney(
				"j-stopchain",
				Declare(failing, "a"),
				Declare(chained, "b", "a"),
				Declare(twiceRemoved, "c", "b"),
				Declare(unrelated, "d"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			// Fail-fast is journey-wide (REQ-F-8): the first failure starts no further leg at all, and 'd' declares no
			// dependency on 'a' — so this is the case that distinguishes stopping the journey from skipping dependents.
			Assert.Equal(new[] { "a" }, ran);
			Assert.False(chained.Ran);
			Assert.False(twiceRemoved.Ran);
			Assert.False(unrelated.Ran);
			Assert.Equal(JourneyState.Failed, journey.State);
		}

		[Fact]
		public async Task Cancel_before_the_run_starts_cancels_the_journey_without_running_a_leg()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			List<string> ran = new List<string>();
			RecordingLeg leg = new RecordingLeg(ran, "a");

			Journey journey = MakeJourney("j-earlycancel", Declare(leg, "a"));
			JourneyExecution execution = MakeExecution(dirs, journey);
			execution.Cancel();

			await execution.RunAsync(CancellationToken.None);

			// The signal is the execution's own and outlives the moment it is raised, so a cancel landing between
			// construction and the first leg is honored rather than lost.
			Assert.False(leg.Ran);
			Assert.Equal(JourneyState.Cancelled, journey.State);
			Assert.Equal(JourneyState.Cancelled, ReadRecord(JourneyPaths.JourneyDir(dirs, journey.Id)).Status);
		}

		[Fact]
		public async Task Cancel_during_a_run_cancels_the_journey()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ScriptedLeg blocking = new ScriptedLeg(async (journeyDir, context, output, ct) =>
			{
				entered.TrySetResult();
				await Task.Delay(Timeout.Infinite, ct);
				return LegResult.Completed;
			});

			Journey journey = MakeJourney("j-cancel", Declare(blocking, "a"));
			JourneyExecution execution = MakeExecution(dirs, journey);
			Task run = execution.RunAsync(CancellationToken.None);
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(30));

			// The execution owns its own cancellation signal (REQ-F-16): the caller holds no CancellationTokenSource.
			execution.Cancel();
			await run.WaitAsync(TimeSpan.FromSeconds(30));

			DirectoryReference journeyDir = JourneyPaths.JourneyDir(dirs, journey.Id);
			Assert.Equal(JourneyState.Cancelled, journey.State);
			Assert.Equal(JourneyState.Cancelled, ReadRecord(journeyDir).Status);
			Assert.Contains(ReadLog(journeyDir), line => line.Text == "cancelled");
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Cancel_marks_the_leg_token_before_returning_and_drains_callbacks(bool dependentLeg)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			using ManualResetEventSlim release = new ManualResetEventSlim();
			TaskCompletionSource<bool> observed = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource callbackEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			CancellationTokenRegistration registration = default;
			JourneyExecution? execution = null;
			ScriptedLeg cancelling = new ScriptedLeg((journeyDir, context, output, ct) =>
			{
				registration = ct.Register(() =>
				{
					callbackEntered.TrySetResult();
					release.Wait(TimeSpan.FromSeconds(5));
				});
				execution!.Cancel();
				observed.TrySetResult(ct.IsCancellationRequested);
				return Task.FromResult(LegResult.Completed);
			});
			RecordingLeg next = new RecordingLeg(new List<string>(), "next");
			Journey journey = dependentLeg
				? MakeJourney("j-immediate-cancel", Declare(cancelling, "first"), Declare(next, "next", "first"))
				: MakeJourney("j-immediate-cancel", Declare(cancelling, "first"));
			execution = MakeExecution(dirs, journey);
			Task run = execution.RunAsync(CancellationToken.None);
			Exception? testFailure = null;
			try
			{
				Assert.True(await observed.Task.WaitAsync(TimeSpan.FromSeconds(5)));
				await callbackEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.False(run.IsCompleted);
			}
			catch (Exception exception)
			{
				testFailure = exception;
				throw;
			}
			finally
			{
				release.Set();
				try
				{
					await run.WaitAsync(TimeSpan.FromSeconds(5));
				}
				catch (Exception cleanupFailure) when (testFailure != null)
				{
					throw new AggregateException("The test and its cancellation cleanup both failed.", testFailure, cleanupFailure);
				}
				registration.Dispose();
			}
			Assert.False(next.Ran);
			Assert.Equal(JourneyState.Cancelled, journey.State);
			Assert.Equal(JourneyState.Cancelled, Assert.IsType<JourneyResult>(execution.Result).State);
		}

		[Fact]
		public async Task Cancel_after_the_run_ends_is_harmless()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			Journey journey = MakeJourney("j-latecancel", Declare(new RecordingLeg(new List<string>(), "a"), "a"));
			JourneyExecution execution = MakeExecution(dirs, journey);

			await execution.RunAsync(CancellationToken.None);
			execution.Cancel();

			// The journey permanently retains its execution, so a later coordinator Cancel still reaches it and must not
			// turn a completed journey into an error or throw because the execution disposed its cancellation source.
			Assert.Same(execution, journey.Execution);
			Assert.Equal(JourneyState.Completed, journey.State);
		}

		[Fact]
		public async Task The_callers_token_cancels_the_run_alongside_Cancel()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			List<string> ran = new List<string>();
			RecordingLeg leg = new RecordingLeg(ran, "a");

			using CancellationTokenSource cts = new CancellationTokenSource();
			cts.Cancel();

			Journey journey = MakeJourney("j-tokencancel", Declare(leg, "a"));
			await MakeExecution(dirs, journey).RunAsync(cts.Token);

			// The run honors the caller's token linked with its own signal, and the token is checked before each leg — so
			// an already-cancelled run reaches no leg at all.
			Assert.False(leg.Ran);
			Assert.Equal(JourneyState.Cancelled, journey.State);
		}

		[Fact]
		public async Task The_record_is_on_disk_at_running_start_with_the_flight_plan_context()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ScriptedLeg gated = new ScriptedLeg(
				async (journeyDir, context, output, ct) => { entered.TrySetResult(); await release.Task; return LegResult.Completed; },
				context => context.Set(SeedKey, "ws-client"));

			Journey journey = MakeJourney("j-runningstart", Declare(gated, "a"));
			Task run = MakeExecution(dirs, journey).RunAsync(CancellationToken.None);
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(30));

			try
			{
				// The Running-start write: the user's confirmed input is durable from the moment the journey starts, with the
				// run still open (no EndedAt) — alongside the folder's own copy of the package that seeded it.
				DirectoryReference journeyDir = JourneyPaths.JourneyDir(dirs, journey.Id);
				JourneyRecord running = ReadRecord(journeyDir);
				Assert.Equal(JourneyState.Running, running.Status);
				Assert.Null(running.EndedAt);
				Assert.Equal("ws-client", Value(running, SeedKey));
				Assert.Equal(journey.Pass.RawJson, File.ReadAllText(JourneyPaths.TravelPackage(journeyDir).FullName));

				// The journey carries the same start time its record does — one clock read, stamped on both — and no end time
				// while the run is still open.
				Assert.Equal(running.CreatedAt, journey.CreatedAt);
				Assert.Null(journey.EndedAt);
			}
			finally
			{
				release.TrySetResult();
			}
			await run.WaitAsync(TimeSpan.FromSeconds(30));
		}

		[Fact]
		public async Task The_record_is_rewritten_after_every_leg_and_at_the_terminal_transition()
		{
			using TempAppDirectories dirs = new TempAppDirectories();

			// The key is one the second leg declares nothing about upfront — it exists only because the first leg wrote it.
			ScriptedLeg writer = new ScriptedLeg(
				(journeyDir, context, output, ct) => { context.Set(WrittenKey, "cl-12345"); return Task.FromResult(LegResult.Completed); },
				context => context.Set(SeedKey, "ws-client"));

			JourneyRecord? seenByReader = null;
			ScriptedLeg reader = new ScriptedLeg((journeyDir, context, output, ct) =>
			{
				seenByReader = ReadRecord(journeyDir);
				return Task.FromResult(LegResult.Completed);
			});

			Journey journey = MakeJourney("j-perleg", Declare(writer, "a"), Declare(reader, "b", "a"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			// Read off disk by the dependent leg itself, from inside its own execution: the write after each leg attempt is
			// durable before the next leg starts, not only once the journey ends.
			Assert.NotNull(seenByReader);
			Assert.Equal(JourneyState.Running, seenByReader!.Status);
			Assert.Equal("cl-12345", Value(seenByReader!, WrittenKey));

			// The terminal write stamps the outcome and EndedAt over a record that still carries the whole context.
			JourneyRecord final = ReadRecord(JourneyPaths.JourneyDir(dirs, journey.Id));
			Assert.Equal(JourneyState.Completed, final.Status);
			Assert.NotNull(final.EndedAt);
			Assert.Equal("cl-12345", Value(final, WrittenKey));
			Assert.Equal("ws-client", Value(final, SeedKey));

			// Both of the journey's own times match the record's, so a view reading either sees the same run.
			Assert.Equal(final.CreatedAt, journey.CreatedAt);
			Assert.Equal(final.EndedAt, journey.EndedAt);
		}

		[Fact]
		public async Task Every_line_a_leg_writes_reaches_the_journeys_output_and_its_log_exactly_once()
		{
			using TempAppDirectories dirs = new TempAppDirectories();

			// More lines than the log's write batching holds at once, so the run crosses several flush boundaries mid-leg.
			const int LineCount = 100;
			ScriptedLeg chatty = new ScriptedLeg((journeyDir, context, output, ct) =>
			{
				for (int idx = 0; idx < LineCount; idx++)
				{
					output.Write(new OutputLine($"line {idx}", idx % 2 == 0 ? OutputSource.StdOut : OutputSource.StdErr));
				}
				return Task.FromResult(LegResult.Completed);
			});

			Journey journey = MakeJourney("j-output", Declare(chatty, "a"));
			JourneyExecution execution = MakeExecution(dirs, journey);

			List<OutputLine> observed = new List<OutputLine>();
			using IDisposable subscription = Subscribe(journey, observed);
			Assert.Empty(observed);                                          // nothing has run, so the journey has no output

			await execution.RunAsync(CancellationToken.None);

			// Each snapshot carries the whole output, so a subscriber taking only what is new to it ends up with every line
			// exactly once — and so does the log, whose writer is one such subscriber. A writer persisting whole snapshots
			// would leave the file holding each line as many times as there were lines after it.
			Assert.Equal(LineCount, observed.Count);
			Assert.Equal(observed, ReadLog(JourneyPaths.JourneyDir(dirs, journey.Id)));
		}

		[Fact]
		public async Task A_subscriber_attaching_mid_run_gets_every_line_exactly_once()
		{
			using TempAppDirectories dirs = new TempAppDirectories();

			// A write storm long enough that the subscribe below lands in the middle of it — the race it has to survive,
			// not a quiet moment between two lines.
			const int LineCount = 500;
			TaskCompletionSource writing = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ScriptedLeg chatty = new ScriptedLeg(async (journeyDir, context, output, ct) =>
			{
				for (int idx = 0; idx < LineCount; idx++)
				{
					output.Write(new OutputLine($"line {idx}", OutputSource.StdOut));
					writing.TrySetResult();
					await Task.Yield();
				}
				return LegResult.Completed;
			});

			Journey journey = MakeJourney("j-attach-race", Declare(chatty, "a"));
			JourneyExecution execution = MakeExecution(dirs, journey);
			Task run = execution.RunAsync(CancellationToken.None);
			await writing.Task.WaitAsync(TimeSpan.FromSeconds(30));

			List<OutputLine> observed = new List<OutputLine>();
			using IDisposable subscription = Subscribe(journey, observed);

			await run.WaitAsync(TimeSpan.FromSeconds(30));

			// The first snapshot and the ones after it partition the run's output: the catch-up and the tail are handed over
			// as one step, so every line lands on exactly one side of it, in order, none dropped and none carried by both.
			lock (observed)
			{
				Assert.Equal(
					Enumerable.Range(0, LineCount).Select(idx => $"line {idx}"),
					observed.Select(line => line.Text));
			}
		}

		[Fact]
		public async Task A_line_published_after_the_run_ends_never_reopens_the_closed_log()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			IOutputWriter? stashed = null;
			ScriptedLeg leaking = new ScriptedLeg((journeyDir, context, output, ct) =>
			{
				stashed = output;
				output.Write(new OutputLine("during", OutputSource.StdOut));
				return Task.FromResult(LegResult.Completed);
			});

			Journey journey = MakeJourney("j-latewrite", Declare(leaking, "a"));
			JourneyExecution execution = MakeExecution(dirs, journey);
			await execution.RunAsync(CancellationToken.None);

			// A leg that outlives its own ExecuteAsync (a background pump, say) still holds the sink the run handed it.
			stashed!.Write(new OutputLine("late", OutputSource.StdOut));

			// The journey's output outlives its run and takes the line; the log the run released does not.
			DirectoryReference journeyDir = JourneyPaths.JourneyDir(dirs, journey.Id);
			Assert.Equal(new[] { "during", "late" }, journey.Output.Snapshot.Select(line => line.Text));
			Assert.Equal(new[] { "during" }, ReadLog(journeyDir).Select(line => line.Text));

			// Opening the log exclusively is what proves it: a log that reopened itself for the late line would still hold
			// the handle, leaving the file open for as long as the process lives.
			using FileStream exclusive = new FileStream(
				JourneyPaths.OutputLog(journeyDir).FullName, FileMode.Open, FileAccess.Read, FileShare.None);
			Assert.True(exclusive.CanRead);
		}

		[Fact]
		public async Task A_readers_output_is_the_journeys_own_not_whatever_the_logs_batching_has_reached_disk()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			// Fewer lines than the log's batching flushes at, so they are still pending on the writer when the read below
			// comes in.
			ScriptedLeg gated = new ScriptedLeg(async (journeyDir, context, output, ct) =>
			{
				output.Write(new OutputLine("first", OutputSource.StdOut));
				output.Write(new OutputLine("second", OutputSource.StdOut));
				entered.TrySetResult();
				await release.Task;
				return LegResult.Completed;
			});

			Journey journey = MakeJourney("j-batched", Declare(gated, "a"));
			JourneyExecution execution = MakeExecution(dirs, journey);
			Task run = execution.RunAsync(CancellationToken.None);
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(30));

			DirectoryReference journeyDir = JourneyPaths.JourneyDir(dirs, journey.Id);
			try
			{
				// The journey's output holds both lines while the log still holds them in its batch — so no reader ever needs
				// the disk forced current before it reads.
				Assert.Equal(new[] { "first", "second" }, journey.Output.Snapshot.Select(line => line.Text));
				Assert.Empty(ReadLog(journeyDir));
			}
			finally
			{
				release.TrySetResult();
			}
			await run.WaitAsync(TimeSpan.FromSeconds(30));

			// Closing the log at the end of the run puts the batch on disk.
			Assert.Equal(new[] { "first", "second" }, ReadLog(journeyDir).Select(line => line.Text));
			Assert.Equal(JourneyState.Completed, journey.State);
		}

		[Fact]
		public async Task A_final_output_log_flush_failure_does_not_prevent_the_terminal_record()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			ScriptedLeg writer = new ScriptedLeg((journeyDir, context, output, ct) =>
			{
				output.Write(new OutputLine("last buffered line", OutputSource.StdOut));
				return Task.FromResult(LegResult.Completed);
			});
			Journey journey = MakeJourney("j-final-flush-failure", Declare(writer, "a"));
			JourneyExecution execution = new JourneyExecution(
				journey,
				dirs,
				NullLogger<JourneyExecution>.Instance,
				_ => new ThrowOnDisposeTextWriter());

			await execution.RunAsync(CancellationToken.None);

			JourneyRecord record = ReadRecord(JourneyPaths.JourneyDir(dirs, journey.Id));
			Assert.Equal(JourneyState.Completed, journey.State);
			Assert.Equal(JourneyState.Completed, record.Status);
			Assert.NotNull(record.EndedAt);
			JourneyResult result = Assert.IsType<JourneyResult>(execution.Result);
			Assert.Equal(JourneyPersistenceStatus.Failed, result.Persistence);
			Assert.Contains(result.PersistenceFailures, failure => failure.FileName == "output.log" && failure.Operation == "flush");
		}

		/// <summary>
		/// A leg that appends its declared id to a shared list as it runs and returns a set result. Stands in for the
		/// second leg type that does not exist yet, which is the only way a graph with edges is reachable at all.
		/// </summary>
		sealed class RecordingLeg : ObservableObject, ILeg
		{
			readonly List<string> _ran;
			readonly string _id;
			readonly LegResult _result;

			public RecordingLeg(List<string> ran, string id, LegResult result = LegResult.Completed)
			{
				_ran = ran;
				_id = id;
				_result = result;
			}

			/// <summary>Whether this leg executed at all — false for a leg the run never reached.</summary>
			public bool Ran { get; private set; }

			public JsonNode? SeenConfig { get; private set; }
			public IFlightPlanContext? SeenContext { get; private set; }
			public DirectoryReference? SeenJourneyDir { get; private set; }
			public TravelPackage? SeenPackage { get; private set; }

			public Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
			{
				Ran = true;
				SeenConfig = config;
				SeenContext = context;
				SeenJourneyDir = journeyDir;
				SeenPackage = package;
				_ran.Add(_id);
				return Task.FromResult(_result);
			}
		}

		sealed class ThrowOnDisposeTextWriter : StringWriter
		{
			protected override void Dispose(bool disposing)
			{
				if (disposing)
				{
					throw new IOException("final flush failed");
				}
				base.Dispose(disposing);
			}
		}

		/// <summary>Shared flag a set of legs raises if two of them are ever in flight at once.</summary>
		sealed class Overlap
		{
			public int InFlight;
			public bool Overlapped;
		}

		/// <summary>A leg that yields mid-execution — a run starting legs concurrently would overlap two of these.</summary>
		sealed class OverlapDetectingLeg : ObservableObject, ILeg
		{
			readonly Overlap _overlap;

			public OverlapDetectingLeg(Overlap overlap) => _overlap = overlap;

			public async Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
			{
				if (Interlocked.Increment(ref _overlap.InFlight) > 1)
				{
					_overlap.Overlapped = true;
				}
				await Task.Delay(5, ct);
				Interlocked.Decrement(ref _overlap.InFlight);
				return LegResult.Completed;
			}
		}

		/// <summary>
		/// A leg driven by fixture input and execution delegates, with an async boundary before execution.
		/// Stands in for the deploy leg without launching deploy.exe.
		/// </summary>
		sealed class ScriptedLeg : ObservableObject, ILeg
		{
			readonly Func<DirectoryReference, IFlightPlanContext, IOutputWriter, CancellationToken, Task<LegResult>> _run;
			readonly Action<IFlightPlanContext>? _seed;

			public ScriptedLeg(
				Func<DirectoryReference, IFlightPlanContext, IOutputWriter, CancellationToken, Task<LegResult>> run,
				Action<IFlightPlanContext>? seed = null)
			{
				_run = run;
				_seed = seed;
			}

			public void WriteFixtureInputs(IFlightPlanContext context) => _seed?.Invoke(context);

			public async Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
			{
				await Task.Yield();
				return await _run(journeyDir, context, output, ct);
			}
		}

		// Points the plugin's data directory at a throwaway temp folder, cleaned up on dispose.
		sealed class TempAppDirectories : IAppDirectories<UnrealOnboardPlugin>, IDisposable
		{
			readonly DirectoryReference _root;

			public TempAppDirectories()
			{
				_root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-execution-{Guid.NewGuid():N}"));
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
