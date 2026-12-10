// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the journey's own lifecycle surface: the <c>StateChanged</c> event a view observes instead of polling
	/// <see cref="Journey.State"/> with coalesced delivery, the inline adapter that receives every allowed transition
	/// (D-A-10), the single <see cref="IJourneyExecution"/> a journey binds while it runs, and the record-loading
	/// entry point that restores a persisted state the live DAG has no path to, with the times the record carries.
	/// </summary>
	public class JourneyLifecycleTests
	{
		static readonly DateTimeOffset Created = new DateTimeOffset(2026, 7, 23, 10, 0, 0, TimeSpan.Zero);

		static Journey MakeJourney()
			=> new Journey(
				"j-1",
				"Deploy Project Main",
				new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main"),
				new FlightPlanContext(),
				Array.Empty<ResolvedLeg>());

		static Journey MakeLoaded(JourneyState state) => MakeLoaded(state, Array.Empty<OutputLine>());

		static Journey MakeLoaded(JourneyState state, IReadOnlyList<OutputLine> output)
			=> Journey.FromRecord(
				new JourneyRecord
				{
					Id = "j-1",
					DisplayName = "Deploy Project Main",
					PackageIdentifier = "pkg-1",
					CreatedAt = Created,
					EndedAt = Created.AddSeconds(75),
					Status = state,
					FlightPlan = new Dictionary<string, JsonNode>(),
				},
				new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main"),
				Array.Empty<ResolvedLeg>(),
				output);

		[Fact]
		public void A_confirmed_journey_starts_queued()
		{
			Assert.Equal(JourneyState.Queued, MakeJourney().State);
		}

		[Fact]
		public void A_journey_owns_confirmed_values_and_exposes_only_nonsecret_observation()
		{
			FlightPlanContext draft = new FlightPlanContext();
			draft.Set("deploy.root", "D:/confirmed");
			draft.Set<string?>("deploy.pin", null);
			draft.SetEphemeral("credential", "synthetic-private-value");
			Journey journey = new Journey("owned", "Owned inputs", MakeJourney().Pass, draft, Array.Empty<ResolvedLeg>());
			draft.Set("deploy.root", "D:/later-edit");
			draft.Set("deploy.pin", "later-pin");

			Assert.Equal("D:/confirmed", journey.Context.Get<string>("deploy.root"));
			Assert.False(journey.Context is IFlightPlanContext);
			Assert.Null(journey.Context.Get<string>("credential"));
			Assert.Equal("synthetic-private-value", journey.ExecutionContext.Get<string>("credential"));
			Assert.Throws<InvalidOperationException>(() => journey.ExecutionContext.Set("deploy.root", "D:/leg-edit"));
			Assert.Throws<InvalidOperationException>(() => journey.ExecutionContext.Set("deploy.pin", "leg-pin"));
			journey.ExecutionContext.Set("output", "leg-output");
			Assert.Equal("leg-output", journey.Context.Get<string>("output"));
		}

		[Fact]
		public void Draft_and_observer_declarations_cannot_change_the_execution()
		{
			string[] dependencies = { "first" };
			JsonNode config = JsonNode.Parse("""{"nested":{"tool":"confirmed"}}""")!;
			ResolvedLeg[] draft = { new ResolvedLeg(new DeclaredLeg("second", "second", dependencies, config), new StubLeg()) };
			Journey journey = new Journey("owned", "Owned declarations", MakeJourney().Pass, new FlightPlanContext(), draft);
			dependencies[0] = "changed";
			config["nested"]!["tool"] = "caller-change";
			draft[0] = new ResolvedLeg(new DeclaredLeg("other", "other", Array.Empty<string>(), null), new StubLeg());
			ResolvedLeg observed = Assert.Single(journey.Legs);
			observed.Declaration.Config!["nested"]!["tool"] = "observer-change";

			ResolvedLeg execution = Assert.Single(journey.ExecutionLegs);
			Assert.Equal("second", execution.Declaration.Id);
			Assert.Equal(new[] { "first" }, execution.Declaration.DependsOn);
			Assert.Equal("confirmed", execution.Declaration.Config!["nested"]!["tool"]!.GetValue<string>());
			Assert.Equal("confirmed", Assert.Single(journey.Legs).Declaration.Config!["nested"]!["tool"]!.GetValue<string>());
		}

		sealed class StubLeg : ILeg
		{
			public Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
				=> Task.FromResult(LegResult.Completed);
		}

		[Fact]
		public void A_confirmed_journey_has_no_times_until_it_runs()
		{
			// A journey waiting in the queue has not started, so it has neither time — and no record either (D-A-17).
			Journey journey = MakeJourney();

			Assert.Null(journey.CreatedAt);
			Assert.Null(journey.EndedAt);
		}

		// One fact covers the same restoration behavior across all three terminal outcomes.
		[Fact]
		public void A_loaded_journey_reports_the_state_its_record_persisted()
		{
			// The record's outcome is restored as-is: it is read back, not transitioned to, so none of these depends on a
			// path through the live DAG (which has none from Queued to Completed or Failed).
			Assert.Equal(JourneyState.Completed, MakeLoaded(JourneyState.Completed).State);
			Assert.Equal(JourneyState.Failed, MakeLoaded(JourneyState.Failed).State);
			Assert.Equal(JourneyState.Cancelled, MakeLoaded(JourneyState.Cancelled).State);
		}

		[Fact]
		public void A_loaded_journey_carries_the_identity_and_times_its_record_persisted()
		{
			// Everything the record holds comes back on the journey itself — no separate record wrapper for a view to read.
			Journey journey = MakeLoaded(JourneyState.Completed);

			Assert.Equal("j-1", journey.Id);
			Assert.Equal("Deploy Project Main", journey.DisplayName);
			Assert.Equal(Created, journey.CreatedAt);
			Assert.Equal(Created.AddSeconds(75), journey.EndedAt);
		}

		[Fact]
		public void A_loaded_journey_reads_its_flight_plan_context_back()
		{
			// The record's flat context seeds the journey's own store, so a leg's keys read back through Get<T>.
			Journey journey = Journey.FromRecord(
				new JourneyRecord
				{
					Id = "j-1",
					DisplayName = "Deploy Project Main",
					PackageIdentifier = "pkg-1",
					CreatedAt = Created,
					Status = JourneyState.Completed,
					FlightPlan = new Dictionary<string, JsonNode> { ["stage.synced-cl"] = JsonValue.Create("cl-12345")! },
				},
				new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main"),
				Array.Empty<ResolvedLeg>(),
				Array.Empty<OutputLine>());

			Assert.Equal("cl-12345", journey.Context.Get<string>("stage.synced-cl"));
		}

		[Fact]
		public void A_confirmed_journeys_output_starts_empty_and_takes_what_is_published_to_it()
		{
			Journey journey = MakeJourney();

			Assert.Empty(journey.Output.Snapshot);

			journey.Output.Publish(new OutputLine("provisioning", OutputSource.StdOut));

			Assert.Equal(new[] { "provisioning" }, journey.Output.Snapshot.Select(line => line.Text));
		}

		[Fact]
		public void A_loaded_journeys_output_starts_with_the_log_it_was_built_from()
		{
			// The run that wrote these lines ended in an earlier process: the journey carries its output from the moment it
			// is built, so a reader's initial snapshot is the persisted log.
			Journey journey = MakeLoaded(
				JourneyState.Completed,
				new[] { new OutputLine("hello from deploy", OutputSource.StdOut), new OutputLine("done", OutputSource.StdOut) });

			List<IReadOnlyList<OutputLine>> snapshots = new List<IReadOnlyList<OutputLine>>();
			using IDisposable subscription = journey.Output.SubscribeInline(snapshots.Add);

			IReadOnlyList<OutputLine> seed = Assert.Single(snapshots);
			Assert.Equal(new[] { "hello from deploy", "done" }, seed.Select(line => line.Text));
		}

		[Theory]
		[InlineData(JourneyState.Completed)]
		[InlineData(JourneyState.Failed)]
		[InlineData(JourneyState.Cancelled)]
		public void A_loaded_terminal_journey_is_still_terminal(object value)
		{
			JourneyState persisted = Assert.IsType<JourneyState>(value);
			Journey journey = MakeLoaded(persisted);
			List<JourneyState> raised = new List<JourneyState>();
			journey.StateChangedInline += state => raised.Add(state);

			Assert.False(journey.TryTransition(JourneyState.Running));

			Assert.Empty(raised);
			Assert.Equal(persisted, journey.State);
		}

		[Fact]
		public void A_loaded_journey_has_no_execution()
		{
			// Re-running a past journey is out of scope, so nothing attaches to one loaded from disk (D-A-27).
			Assert.Null(MakeLoaded(JourneyState.Completed).Execution);
		}

		[Theory]
		[InlineData(JourneyState.Queued)]
		[InlineData(JourneyState.Running)]
		public void FromRecord_refuses_a_state_a_live_journey_would_be_in(object value)
		{
			// Bypassing the DAG is only for an outcome it has no path to. A journey still queued or running is this
			// process's to drive, so restoring one is a backdoor around the ordinary constructor, not a history read.
			JourneyState live = Assert.IsType<JourneyState>(value);
			ArgumentException ex = Assert.Throws<ArgumentException>(() => MakeLoaded(live));
			Assert.Equal("record", ex.ParamName);
		}

		[Fact]
		public void A_loaded_journey_refuses_an_execution()
		{
			// The record is settled: attaching would mean re-running a journey whose outcome is already written.
			Journey journey = MakeLoaded(JourneyState.Completed);

			InvalidOperationException ex = Assert.Throws<InvalidOperationException>(() => journey.AttachExecution(new StubExecution()));

			Assert.Contains("j-1", ex.Message);
			Assert.Null(journey.Execution);
		}

		[Fact]
		public void A_journey_past_queued_refuses_an_execution()
		{
			Journey journey = MakeJourney();
			journey.TryTransition(JourneyState.Running);

			Assert.Throws<InvalidOperationException>(() => journey.AttachExecution(new StubExecution()));

			Assert.Null(journey.Execution);
		}

		[Fact]
		public void A_successful_transition_raises_StateChanged_once_with_the_state_moved_to()
		{
			Journey journey = MakeJourney();
			List<JourneyState> raised = new List<JourneyState>();
			journey.StateChangedInline += state => raised.Add(state);

			Assert.True(journey.TryTransition(JourneyState.Running));

			Assert.Equal(new[] { JourneyState.Running }, raised);
			Assert.Equal(JourneyState.Running, journey.State);
		}

		[Fact]
		public void A_queued_journey_cancels_without_ever_running()
		{
			Journey journey = MakeJourney();
			List<JourneyState> raised = new List<JourneyState>();
			journey.StateChangedInline += state => raised.Add(state);

			// The coordinator cancels a still-queued journey straight to its terminal state, with no Running in between.
			Assert.True(journey.TryTransition(JourneyState.Cancelled));

			Assert.Equal(new[] { JourneyState.Cancelled }, raised);
			Assert.Equal(JourneyState.Cancelled, journey.State);
		}

		[Fact]
		public void A_running_journey_cancels()
		{
			Journey journey = MakeJourney();
			journey.TryTransition(JourneyState.Running);

			List<JourneyState> raised = new List<JourneyState>();
			journey.StateChangedInline += state => raised.Add(state);

			Assert.True(journey.TryTransition(JourneyState.Cancelled));

			Assert.Equal(new[] { JourneyState.Cancelled }, raised);
			Assert.Equal(JourneyState.Cancelled, journey.State);
		}

		[Fact]
		public void A_queued_journey_cannot_reach_an_outcome_it_never_ran_for()
		{
			Journey journey = MakeJourney();
			List<JourneyState> raised = new List<JourneyState>();
			journey.StateChangedInline += state => raised.Add(state);

			// Completed and Failed are outcomes of running, so neither is reachable from Queued — rejection here is what
			// keeps a journey that never started from being recorded as one that finished.
			Assert.False(journey.TryTransition(JourneyState.Completed));
			Assert.False(journey.TryTransition(JourneyState.Failed));

			Assert.Empty(raised);
			Assert.Equal(JourneyState.Queued, journey.State);
		}

		[Fact]
		public void A_rejected_transition_raises_nothing()
		{
			Journey journey = MakeJourney();
			journey.TryTransition(JourneyState.Running);
			journey.TryTransition(JourneyState.Completed);

			List<JourneyState> raised = new List<JourneyState>();
			journey.StateChangedInline += state => raised.Add(state);

			// Completed is terminal, so this changes nothing — and an event here would tell a view a journey restarted.
			Assert.False(journey.TryTransition(JourneyState.Running));

			Assert.Empty(raised);
			Assert.Equal(JourneyState.Completed, journey.State);
		}

		[Fact]
		public void Internal_state_adapters_receive_each_transition_once()
		{
			Journey journey = MakeJourney();
			List<JourneyState> raised = new List<JourneyState>();
			journey.StateChangedInline += state => raised.Add(state);

			journey.TryTransition(JourneyState.Running);
			journey.TryTransition(JourneyState.Completed);
			journey.TryTransition(JourneyState.Failed);

			// The whole run's worth of events, in order, with the post-terminal move contributing none.
			Assert.Equal(new[] { JourneyState.Running, JourneyState.Completed }, raised);
		}

		[Fact]
		public void A_journey_that_has_not_run_has_no_execution()
		{
			Assert.Null(MakeJourney().Execution);
		}

		[Fact]
		public void AttachExecution_binds_the_execution_the_journey_exposes()
		{
			Journey journey = MakeJourney();
			StubExecution execution = new StubExecution();

			journey.AttachExecution(execution);

			Assert.Same(execution, journey.Execution);
		}

		[Fact]
		public void A_second_AttachExecution_throws_and_keeps_the_first()
		{
			Journey journey = MakeJourney();
			StubExecution first = new StubExecution();
			StubExecution second = new StubExecution();
			journey.AttachExecution(first);

			InvalidOperationException ex = Assert.Throws<InvalidOperationException>(() => journey.AttachExecution(second));

			Assert.Contains("j-1", ex.Message);
			Assert.Same(first, journey.Execution);
		}

		[Fact]
		public void A_second_MarkStarted_throws_and_keeps_the_first_time()
		{
			Journey journey = MakeJourney();
			journey.MarkStarted(Created);

			InvalidOperationException ex = Assert.Throws<InvalidOperationException>(() => journey.MarkStarted(Created.AddMinutes(5)));

			Assert.Contains("j-1", ex.Message);
			Assert.Equal(Created, journey.CreatedAt);
		}

		[Fact]
		public void A_second_MarkEnded_throws_and_keeps_the_first_time()
		{
			Journey journey = MakeJourney();
			journey.MarkEnded(Created);

			InvalidOperationException ex = Assert.Throws<InvalidOperationException>(() => journey.MarkEnded(Created.AddMinutes(5)));

			Assert.Contains("j-1", ex.Message);
			Assert.Equal(Created, journey.EndedAt);
		}

		[Fact]
		public void A_loaded_journey_refuses_a_restamp_of_either_time()
		{
			// The record's times are settled facts: nothing re-stamps a journey read back from disk, as nothing re-runs it.
			Journey journey = MakeLoaded(JourneyState.Completed);

			Assert.Throws<InvalidOperationException>(() => journey.MarkStarted(DateTimeOffset.UtcNow));
			Assert.Throws<InvalidOperationException>(() => journey.MarkEnded(DateTimeOffset.UtcNow));

			Assert.Equal(Created, journey.CreatedAt);
			Assert.Equal(Created.AddSeconds(75), journey.EndedAt);
		}

		/// <summary>An execution that runs nothing — the tests assert on the attachment, not on a run.</summary>
		sealed class StubExecution : IJourneyExecution
		{
			public Task RunAsync(CancellationToken ct) => Task.CompletedTask;

			public void Cancel()
			{
			}
		}
		[Fact]
		public async Task Public_state_observers_cannot_block_a_terminal_transition()
		{
			Journey journey = MakeJourney();
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource exited = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource terminal = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			void Blocked(JourneyState state)
			{
				entered.TrySetResult();
				release.Task.Wait(TimeSpan.FromSeconds(10));
				exited.TrySetResult();
			}
			journey.StateChanged += Blocked;
			journey.StateChanged += _ => throw new InvalidOperationException("state observer fixture");
			journey.StateChanged += state =>
			{
				if (state == JourneyState.Completed)
				{
					terminal.TrySetResult();
				}
			};
			try
			{
				Assert.True(journey.TryTransition(JourneyState.Running));
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.True(journey.TryTransition(JourneyState.Completed));
				await terminal.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Equal(JourneyState.Completed, journey.State);
			}
			finally
			{
				journey.StateChanged -= Blocked;
				release.TrySetResult();
				if (entered.Task.IsCompletedSuccessfully)
				{
					await exited.Task.WaitAsync(TimeSpan.FromSeconds(5));
				}
			}
		}

	}
}
