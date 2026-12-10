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
using Microsoft.Extensions.Logging;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the coordinator's ownership of the journey history (Phase 2.2): the merged live + on-disk summary set is
	/// deduped by id (a journey both live and on disk appears once), a live journey's summary follows its terminal
	/// transition, and a rescan reflects on-disk terminal statuses with no live object. Its output surface goes to the one
	/// source a journey's output has — <c>output.log</c> — at each of the three timings a reader attaches: while the journey
	/// is still running and writing, immediately after it finishes, and long after, from a folder with nothing live behind
	/// it at all.
	/// </summary>
	public class UnrealOnboardCoordinatorHistoryTests
	{
		[Fact]
		public async Task Live_journey_summary_follows_its_terminal_transition()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			await EnqueueAndAwaitTerminal(coordinator, MakeJourney("j-live"));

			// The per-id refresh runs on the terminal StateChanged (no explicit rescan) — the summary tracks the outcome.
			JourneySummary summary = Assert.Single(coordinator.History);
			Assert.Equal("j-live", summary.Id);
			Assert.Equal(JourneyState.Completed, summary.Status);
		}

		[Fact]
		public async Task Journey_live_and_on_disk_appears_once()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// A reader on the journey's output is what a detail view open on it is; it holds the finished journey in the
			// live set, so the journey here is genuinely both live and on disk.
			Journey journey = MakeJourney("j-dup");
			using IDisposable reader = journey.Output.Subscribe(_ => { });
			await EnqueueAndAwaitTerminal(coordinator, journey);

			// A rescan must still yield exactly one summary for its id — dedupe is by id, the live one shadowing the record.
			await coordinator.RefreshHistoryAsync(CancellationToken.None);

			Assert.Contains(coordinator.Active, j => j.Id == journey.Id);
			Assert.Equal("j-dup", Assert.Single(coordinator.History).Id);
		}

		[Fact]
		public async Task Rescan_reflects_on_disk_terminal_status_without_a_live_object()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// A past journey with no live object — only its journey.json exists.
			WriteRecord(JourneyPaths.JourneysRoot(dirs), "j-past", JourneyState.Failed);

			await coordinator.RefreshHistoryAsync(CancellationToken.None);

			JourneySummary summary = Assert.Single(coordinator.History);
			Assert.Equal("j-past", summary.Id);
			Assert.Equal(JourneyState.Failed, summary.Status);
			Assert.DoesNotContain(coordinator.Active, j => j.Id == "j-past");
		}

		[Fact]
		public async Task A_finished_journeys_output_is_both_its_own_and_on_disk()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// Read for the whole run, so the finished journey is still held and its output is served from the journey
			// itself rather than re-read from its folder.
			Journey journey = MakeJourney("j-out");
			using IDisposable reader = journey.Output.Subscribe(_ => { });
			await EnqueueAndAwaitTerminal(coordinator, journey);

			// The run has ended: its output stays on the journey the session still holds, and the run's log subscriber left
			// the same line on disk for a later session to load it from.
			Assert.True(FileReference.Exists(JourneyPaths.OutputLog(JourneyPaths.JourneyDir(dirs, journey.Id))));
			OutputLine line = Assert.Single(journey.Output.Snapshot);
			Assert.Equal("hello from deploy", line.Text);
		}

		[Fact]
		public async Task A_finished_journey_nothing_is_reading_is_released_as_it_ends()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// Nothing subscribes to this journey's output, so the run's log writer is the last reader.
			Journey journey = MakeJourney("j-evict");
			Task released = WhenReleased(coordinator, journey.Id);

			await EnqueueAndAwaitTerminal(coordinator, journey);
			await released;

			// Released, not lost: it lists as its on-disk summary, its output reads back from its log, and it reconstructs
			// on open exactly as a journey from an earlier session does.
			Assert.DoesNotContain(coordinator.Active, j => j.Id == "j-evict");
			Assert.Equal("j-evict", Assert.Single(coordinator.History).Id);
			IReadOnlyList<OutputLine> output = JourneyOutputReader.Read(JourneyPaths.JourneyDir(dirs, "j-evict"));
			Assert.Equal("hello from deploy", Assert.Single(output).Text);
		}

		[Fact]
		public async Task A_finished_journey_still_being_read_is_held_until_its_last_reader_releases()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// The journey being read parks mid-run, so a second journey can be queued behind it. Two readers, so releasing
			// one is not releasing the last.
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ScriptedLeg gated = new ScriptedLeg(async output =>
			{
				output.Write(new OutputLine("hello from deploy", OutputSource.StdOut));
				entered.TrySetResult();
				await release.Task;
				return LegResult.Completed;
			});

			Journey watched = MakeJourney("j-watched", gated);
			using IDisposable firstReader = watched.Output.Subscribe(_ => { });
			using IDisposable lastReader = watched.Output.Subscribe(_ => { });
			Task watchedReleased = WhenReleased(coordinator, watched.Id);
			Journey follower = MakeJourney("j-follower");
			Task followerTerminal = WhenTerminal(coordinator, follower.Id);

			coordinator.Enqueue(watched);
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(30));

			// The follower starts only once the run before it has been offered for release — the release check precedes the
			// queue advance — so its own terminal state is proof the watched journey was offered and kept.
			try
			{
				coordinator.Enqueue(follower);
			}
			finally
			{
				release.TrySetResult();
			}
			await followerTerminal;

			Assert.Equal(JourneyState.Completed, watched.State);
			Assert.Contains(coordinator.Active, j => j.Id == "j-watched");

			// Losing one of two readers is not losing the last one.
			firstReader.Dispose();
			Assert.Contains(coordinator.Active, j => j.Id == "j-watched");

			lastReader.Dispose();
			await watchedReleased;

			Assert.DoesNotContain(coordinator.Active, j => j.Id == "j-watched");
			Assert.Contains(coordinator.History, summary => summary.Id == "j-watched");
			IReadOnlyList<OutputLine> output = JourneyOutputReader.Read(JourneyPaths.JourneyDir(dirs, "j-watched"));
			Assert.Equal("hello from deploy", Assert.Single(output).Text);
		}

		[Fact]
		public async Task A_running_journeys_output_is_read_while_it_is_still_writing()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// Fewer lines than the log's write batching flushes at, so they are still pending when the read comes in, and
			// the journey holds its log open for writing the whole time.
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ScriptedLeg gated = new ScriptedLeg(async output =>
			{
				output.Write(new OutputLine("first", OutputSource.StdOut));
				output.Write(new OutputLine("second", OutputSource.StdOut));
				entered.TrySetResult();
				await release.Task;
				return LegResult.Completed;
			});

			Task terminal = WhenTerminal(coordinator, "j-live-out");

			Journey journey = MakeJourney("j-live-out", gated);
			coordinator.Enqueue(journey);
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(30));

			try
			{
				// Reading mid-run: the lines are the journey's own, so they are there whether or not the log's batching has put
				// them on disk yet — a live journey's output is served the same way a finished one's is.
				Assert.Equal(new[] { "first", "second" }, journey.Output.Snapshot.Select(line => line.Text));
			}
			finally
			{
				release.TrySetResult();
			}
			await terminal;
		}

		[Fact]
		public async Task Running_journey_appears_in_history_with_Running_status()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// The leg parks mid-execution, holding the journey Running while the test observes the history.
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ScriptedLeg gated = new ScriptedLeg(async output =>
			{
				entered.TrySetResult();
				await release.Task;
				return LegResult.Completed;
			});

			Task terminal = WhenTerminal(coordinator, "j-run");

			coordinator.Enqueue(MakeJourney("j-run", gated));
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(30));

			try
			{
				// Observed mid-run: the record is on disk and its id is live, so it surfaces as Running (not stale-Failed,
				// not absent) — the run writes journey.json before it transitions the journey to Running.
				JourneySummary summary = Assert.Single(coordinator.History);
				Assert.Equal("j-run", summary.Id);
				Assert.Equal(JourneyState.Running, summary.Status);
			}
			finally
			{
				release.TrySetResult();
			}
			await terminal;
		}

		[Fact]
		public Task Live_journey_history_reflects_Failed_outcome()
			=> AssertLiveTerminalOutcome(LegResult.Failed, JourneyState.Failed);

		[Fact]
		public Task Live_journey_history_reflects_Cancelled_outcome()
			=> AssertLiveTerminalOutcome(LegResult.Cancelled, JourneyState.Cancelled);

		static async Task AssertLiveTerminalOutcome(LegResult result, JourneyState expected)
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			await EnqueueAndAwaitTerminal(coordinator, MakeJourney("j-term", result));

			Assert.Equal(expected, Assert.Single(coordinator.History).Status);
		}

		[Fact]
		public async Task HistoryChanged_fires_on_terminal_transition_and_on_rescan()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			TaskCompletionSource terminalSignal = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource rescanSignal = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			coordinator.HistoryChanged += () =>
			{
				if (coordinator.History.Any(summary => summary.Id == "j-signal" && summary.Status == JourneyState.Completed))
				{
					terminalSignal.TrySetResult();
				}
				if (coordinator.History.Any(summary => summary.Id == "j-rescan"))
				{
					rescanSignal.TrySetResult();
				}
			};

			await EnqueueAndAwaitTerminal(coordinator, MakeJourney("j-signal"));
			await terminalSignal.Task.WaitAsync(TimeSpan.FromSeconds(5));

			WriteRecord(JourneyPaths.JourneysRoot(dirs), "j-rescan", JourneyState.Failed);
			await coordinator.RefreshHistoryAsync(CancellationToken.None);
			await rescanSignal.Task.WaitAsync(TimeSpan.FromSeconds(5));
		}

		[Fact]
		public async Task Loads_a_past_journey_from_its_folder()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// A journey whose travel package is genuine v0.02 boarding-pass JSON (description => user-facing label).
			string rawJson = "{\"version\":\"v0.02\",\"description\":\"Cinematics Trailer\",\"stream\":\"//Project/Main\"}";
			BoardingPass pass = new BoardingPass("sample-cine", rawJson, "//Project/Main");
			await EnqueueAndAwaitTerminal(coordinator, MakeJourney("j-recon", "sample-cine", pass, EmittingLeg(LegResult.Completed)));
			await WhenReleased(coordinator, "j-recon");

			Journey? past = coordinator.LoadPastJourney("j-recon");
			Assert.NotNull(past);

			// The same Journey type a live journey is, with no execution behind it — a settled record, not a run.
			Assert.Equal("j-recon", past!.Id);
			Assert.Null(past.Execution);
			Assert.Empty(past.Legs);

			// Package identity + presentation come from re-parsing travel-package.json — genuine, real RawJson.
			Assert.Equal("sample-cine", past.Pass.Identifier);
			Assert.Equal("Cinematics Trailer", past.Pass.Label);
			Assert.Equal(rawJson, past.Pass.RawJson);
			Facet facet = Assert.Single(past.Pass.Facets);
			Assert.Equal("//Project/Main", facet.Value);

			// Times/status come from journey.json, onto the journey itself; its output.log seeds the journey's own output,
			// so a reader subscribes to the loaded journey exactly as it would a live one.
			Assert.Equal(JourneyState.Completed, past.State);
			Assert.NotNull(past.CreatedAt);
			Assert.NotNull(past.EndedAt);
			Assert.Equal("hello from deploy", Assert.Single(past.Output.Snapshot).Text);
		}

		[Fact]
		public async Task Load_returns_null_when_the_travel_package_is_unrecognized()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// MakeJourney's RawJson is not v0.02, so no parser recognizes its travel-package.json — the load fails
			// cleanly (null) rather than crashing.
			await EnqueueAndAwaitTerminal(coordinator, MakeJourney("j-bad"));
			await WhenReleased(coordinator, "j-bad");

			Assert.Null(coordinator.LoadPastJourney("j-bad"));
		}

		[Fact]
		public async Task Loads_a_journey_that_failed_before_staging_its_ticket()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// A journey whose leg fails before staging anything — so travel-package.json + journey.json (Failed) are on
			// disk but boarding-pass.json is not. It must still load: the folder is self-contained via the
			// travel-package file, no ticket needed.
			string rawJson = "{\"version\":\"v0.02\",\"description\":\"Trailer\",\"stream\":\"//Project/Main\"}";
			BoardingPass pass = new BoardingPass("sample-cine", rawJson, "//Project/Main");
			await EnqueueAndAwaitTerminal(coordinator, MakeJourney("j-prefail", "sample-cine", pass, EmittingLeg(LegResult.Failed)));
			await WhenReleased(coordinator, "j-prefail");

			DirectoryReference dir = JourneyPaths.JourneyDir(dirs, "j-prefail");
			Assert.True(FileReference.Exists(JourneyPaths.TravelPackage(dir)));
			Assert.False(FileReference.Exists(JourneyPaths.Ticket(dir)));

			Journey? past = coordinator.LoadPastJourney("j-prefail");
			Assert.NotNull(past);
			Assert.Equal("Trailer", past!.Pass.Label);
			Assert.Equal(JourneyState.Failed, past.State);
		}

		[Fact]
		public async Task List_build_does_not_parse_the_travel_package_file()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			CountingParser parser = new CountingParser();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs, new IPackageParser[] { parser });

			string rawJson = "{\"version\":\"v0.02\",\"description\":\"Trailer\",\"stream\":\"//Project/Main\"}";
			BoardingPass pass = new BoardingPass("sample-cine", rawJson, "//Project/Main");
			await EnqueueAndAwaitTerminal(coordinator, MakeJourney("j-list", "sample-cine", pass, EmittingLeg(LegResult.Completed)));
			await WhenReleased(coordinator, "j-list");

			await coordinator.RefreshHistoryAsync(CancellationToken.None);

			// The list is built from journey.json only (per-id refresh + scan); the travel-package file is parsed only on open.
			Assert.NotEmpty(coordinator.History);
			Assert.Equal(0, parser.ParseCalls);

			// Opening the journey is what parses the travel-package file.
			Assert.NotNull(coordinator.LoadPastJourney("j-list"));
			Assert.True(parser.ParseCalls > 0);
		}

		[Fact]
		public async Task A_journey_loaded_from_an_earlier_sessions_folder_carries_that_folders_output()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// A folder from an earlier process — nothing in this session has ever held this journey, so its output can only
			// come from the log on disk.
			DirectoryReference journeyDir = JourneyPaths.JourneyDir(dirs, "j-earlier");
			WriteRecord(JourneyPaths.JourneysRoot(dirs), "j-earlier", JourneyState.Completed);
			File.WriteAllText(
				JourneyPaths.TravelPackage(journeyDir).FullName,
				"{\"version\":\"v0.02\",\"description\":\"Trailer\",\"stream\":\"//Project/Main\"}");
			File.WriteAllLines(
				JourneyPaths.OutputLog(journeyDir).FullName,
				new[] { new OutputLine("provisioning", OutputSource.StdOut), new OutputLine("deployed", OutputSource.StdOut) }
					.Select(line => JsonSerializer.Serialize(line, UnrealOnboardJson.LogOptions)));

			Journey? past = coordinator.LoadPastJourney("j-earlier");

			// The journey arrives already carrying its output, so a reader subscribes to it without a second, disk-reading
			// path of its own.
			Assert.NotNull(past);
			Assert.Equal(new[] { "provisioning", "deployed" }, past!.Output.Snapshot.Select(line => line.Text));
		}

		[Fact]
		public async Task Load_returns_null_when_the_travel_package_file_is_absent()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// A folder with a valid journey.json but no travel-package.json (distinct from an unrecognized package): the
			// record reads, but there is no package data to parse — the load returns null, not a crash.
			WriteRecord(JourneyPaths.JourneysRoot(dirs), "j-nopkg", JourneyState.Completed);

			Assert.Null(coordinator.LoadPastJourney("j-nopkg"));
		}

		// --- Harness -----------------------------------------------------------------------------------------------

		static async Task<Journey> EnqueueAndAwaitTerminal(UnrealOnboardCoordinator coordinator, Journey journey)
		{
			coordinator.Enqueue(journey);
			await coordinator.WaitForCompletionAsync(journey.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30));
			return journey;
		}

		// Change signals direct consumers to the full snapshot. Register before enqueue, then re-read at every signal.
		static async Task WhenTerminal(UnrealOnboardCoordinator coordinator, string journeyId)
		{
			TaskCompletionSource done = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			void OnChanged()
			{
				if (coordinator.History.Any(summary => summary.Id == journeyId && summary.Status is JourneyState.Completed or JourneyState.Failed or JourneyState.Cancelled))
				{
					done.TrySetResult();
				}
			}
			coordinator.HistoryChanged += OnChanged;
			try
			{
				OnChanged();
				await done.Task.WaitAsync(TimeSpan.FromSeconds(30));
				await coordinator.WaitForCompletionAsync(journeyId, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30));
			}
			finally
			{
				coordinator.HistoryChanged -= OnChanged;
			}
		}

		static async Task WhenReleased(UnrealOnboardCoordinator coordinator, string journeyId)
		{
			TaskCompletionSource gone = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			void OnChanged()
			{
				if (coordinator.History.Any(summary => summary.Id == journeyId)
					&& coordinator.Active.All(journey => journey.Id != journeyId))
				{
					gone.TrySetResult();
				}
			}
			coordinator.HistoryChanged += OnChanged;
			try
			{
				OnChanged();
				await gone.Task.WaitAsync(TimeSpan.FromSeconds(30));
			}
			finally
			{
				coordinator.HistoryChanged -= OnChanged;
			}
		}

		static Journey MakeJourney(string id, LegResult result = LegResult.Completed) => MakeJourney(id, EmittingLeg(result));

		static Journey MakeJourney(string id, ILeg leg)
			=> MakeJourney(id, "Deploy " + id, new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main"), leg);

		static Journey MakeJourney(string id, string displayName, TravelPackage pass, ILeg leg)
			=> new Journey(
				id,
				displayName,
				pass,
				new FlightPlanContext(),
				new[] { new ResolvedLeg(new DeclaredLeg("deploy", "deploy", Array.Empty<string>(), null), leg) });

		// Writes one output line then reports the given result, so the run streams a line to output.log whatever its outcome.
		static ScriptedLeg EmittingLeg(LegResult result)
			=> new ScriptedLeg(output =>
			{
				output.Write(new OutputLine("hello from deploy", OutputSource.StdOut));
				return Task.FromResult(result);
			});

		static UnrealOnboardCoordinator MakeCoordinator(IAppDirectories<UnrealOnboardPlugin> dirs)
			=> MakeCoordinator(dirs, new IPackageParser[] { new BoardingPassParser() });

		static UnrealOnboardCoordinator MakeCoordinator(IAppDirectories<UnrealOnboardPlugin> dirs, IPackageParser[] parsers)
		{
			FileReference settingsFile = FileReference.Combine(dirs.GetDataDirectory(), "UnrealOnboard.json");
			return new UnrealOnboardCoordinator(
				Array.Empty<ITravelPackageSource>(),
				parsers,
				journey => new JourneyExecution(journey, dirs, new NoopLogger<JourneyExecution>()),
				dirs,
				new JourneyHistoryStore(dirs, new NoopLogger<JourneyHistoryStore>()),
				new JsonConfig<UnrealOnboardSettings>(settingsFile),
				new FakeToolService(),
				new NoopLogger<UnrealOnboardCoordinator>());
		}

		static void WriteRecord(DirectoryReference journeysRoot, string id, JourneyState status)
		{
			DirectoryReference dir = DirectoryReference.Combine(journeysRoot, id);
			DirectoryReference.CreateDirectory(dir);
			JourneyRecord record = new JourneyRecord
			{
				Id = id,
				DisplayName = "Deploy " + id,
				PackageIdentifier = "pkg-" + id,
				CreatedAt = DateTimeOffset.UtcNow,
				Status = status,
				FlightPlan = new Dictionary<string, JsonNode>(),
			};
			File.WriteAllText(JourneyPaths.Record(dir).FullName, JsonSerializer.Serialize(record, UnrealOnboardJson.Options));
		}

		/// <summary>
		/// A leg driven by a delegate — what it writes and what it reports when it runs. Stands in for the one real leg
		/// type, whose own execution (a deploy.exe launch) is not what these history assertions are about.
		/// </summary>
		sealed class ScriptedLeg : ObservableObject, ILeg
		{
			readonly Func<IOutputWriter, Task<LegResult>> _run;

			public ScriptedLeg(Func<IOutputWriter, Task<LegResult>> run) => _run = run;

			public bool IsValid => true;

			public void SeedContext(IFlightPlanContext context)
			{
			}

			public async Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
			{
				await Task.Yield();
				return await _run(output);
			}
		}

		// Wraps the real parser and counts parse calls, so a test can prove the list scan never parses travel-package.json.
		sealed class CountingParser : IPackageParser
		{
			readonly BoardingPassParser _inner = new BoardingPassParser();

			public int ParseCalls { get; private set; }

			public CatalogEntry? TryParseEntry(string identifier, PackageRef reference, string rawJson)
			{
				ParseCalls++;
				return _inner.TryParseEntry(identifier, reference, rawJson);
			}

			public TravelPackage? TryParsePackage(string identifier, string rawJson)
			{
				ParseCalls++;
				return _inner.TryParsePackage(identifier, rawJson);
			}
		}

		sealed class FakeToolService : IHordeToolService
		{
			public Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
				=> throw new NotSupportedException();
			public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct)
				=> Task.FromResult<IReadOnlyList<CachedTool>>(Array.Empty<CachedTool>());
			public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => Task.CompletedTask;
		}

		// Points the plugin's data directory at a throwaway temp folder, cleaned up on dispose.
		sealed class TempAppDirectories : IAppDirectories<UnrealOnboardPlugin>, IDisposable
		{
			readonly DirectoryReference _root;

			public TempAppDirectories()
			{
				_root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-coord-{Guid.NewGuid():N}"));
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

		// Swallows all log entries — these tests assert observable state, not logging.
		sealed class NoopLogger<T> : ILogger<T>
		{
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => false;
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter) { }
		}
	}
}
