// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the journey's own lifecycle surface: the <c>StateChanged</c> event a view observes instead of polling
	/// <see cref="Journey.State"/> — raised once per transition the legality DAG allows (D-A-10) and not at all for one
	/// it rejects — the single <see cref="IJourneyExecution"/> a journey binds while it runs, and the record-loading
	/// entry point that restores a persisted state the live DAG has no path to, with the times the record carries.
	/// </summary>
	public class JourneyLifecycleTests
	{
		static readonly DateTimeOffset Created = new DateTimeOffset(2026, 7, 23, 10, 0, 0, TimeSpan.Zero);

		static Journey MakeJourney()
			=> new Journey(
				"j-1",
				"Deploy Fortnite Main",
				new BoardingPass("pkg-1", "{\"stream\":\"//Fortnite/Main\"}", "//Fortnite/Main"),
				new FlightPlanContext(),
				Array.Empty<ResolvedLeg>());

		static Journey MakeLoaded(JourneyState state) => MakeLoaded(state, Array.Empty<OutputLine>());

		static Journey MakeLoaded(JourneyState state, IReadOnlyList<OutputLine> output)
			=> Journey.FromRecord(
				new JourneyRecord
				{
					Id = "j-1",
					DisplayName = "Deploy Fortnite Main",
					PackageIdentifier = "pkg-1",
					CreatedAt = Created,
					EndedAt = Created.AddSeconds(75),
					Status = state,
					FlightPlan = new Dictionary<string, JsonNode>(),
				},
				new BoardingPass("pkg-1", "{\"stream\":\"//Fortnite/Main\"}", "//Fortnite/Main"),
				Array.Empty<ResolvedLeg>(),
				output);

		[Fact]
		public void A_confirmed_journey_starts_queued()
		{
			Assert.Equal(JourneyState.Queued, MakeJourney().State);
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
			Assert.Equal("Deploy Fortnite Main", journey.DisplayName);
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
					DisplayName = "Deploy Fortnite Main",
					PackageIdentifier = "pkg-1",
					CreatedAt = Created,
					Status = JourneyState.Completed,
					FlightPlan = new Dictionary<string, JsonNode> { ["stage.synced-cl"] = JsonValue.Create("cl-12345")! },
				},
				new BoardingPass("pkg-1", "{\"stream\":\"//Fortnite/Main\"}", "//Fortnite/Main"),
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
			using IDisposable subscription = journey.Output.Subscribe(snapshots.Add);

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
			journey.StateChanged += state => raised.Add(state);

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
			journey.StateChanged += state => raised.Add(state);

			Assert.True(journey.TryTransition(JourneyState.Running));

			Assert.Equal(new[] { JourneyState.Running }, raised);
			Assert.Equal(JourneyState.Running, journey.State);
		}

		[Fact]
		public void A_queued_journey_cancels_without_ever_running()
		{
			Journey journey = MakeJourney();
			List<JourneyState> raised = new List<JourneyState>();
			journey.StateChanged += state => raised.Add(state);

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
			journey.StateChanged += state => raised.Add(state);

			Assert.True(journey.TryTransition(JourneyState.Cancelled));

			Assert.Equal(new[] { JourneyState.Cancelled }, raised);
			Assert.Equal(JourneyState.Cancelled, journey.State);
		}

		[Fact]
		public void A_queued_journey_cannot_reach_an_outcome_it_never_ran_for()
		{
			Journey journey = MakeJourney();
			List<JourneyState> raised = new List<JourneyState>();
			journey.StateChanged += state => raised.Add(state);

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
			journey.StateChanged += state => raised.Add(state);

			// Completed is terminal, so this changes nothing — and an event here would tell a view a journey restarted.
			Assert.False(journey.TryTransition(JourneyState.Running));

			Assert.Empty(raised);
			Assert.Equal(JourneyState.Completed, journey.State);
		}

		[Fact]
		public void Each_transition_of_a_run_raises_exactly_once()
		{
			Journey journey = MakeJourney();
			List<JourneyState> raised = new List<JourneyState>();
			journey.StateChanged += state => raised.Add(state);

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
	}
}
