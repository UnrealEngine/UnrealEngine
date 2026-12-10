// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers what a run leaves on disk in <c>journey.json</c> (D-A-17, D-LC-9, D-JHH-2) beyond the write points
	/// <see cref="JourneyExecutionTests"/> asserts: the record's identity fields and the flight-plan context it carries
	/// flat — durable across a leg that writes a key and then throws — the Running record being on disk before the
	/// transition to Running is announced, and a folder or record write that fails being logged without taking the run
	/// with it (<c>output.log</c> stays canonical).
	/// <para>
	/// The legs are fakes: the one real leg type launches deploy.exe, and a boarding pass declares exactly one entry, so a
	/// journey where one leg writes a key another reads is otherwise unreachable.
	/// </para>
	/// </summary>
	public class JourneyExecutionPersistenceTests
	{
		[Fact]
		public async Task An_ephemeral_secret_reaches_the_leg_without_entering_any_journey_file()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			ScriptedLeg leg = new ScriptedLeg(
				(journeyDir, context) =>
				{
					Assert.Equal("synthetic-secret", context.Get<string>("secret"));
					Assert.DoesNotContain("secret", ReadRecord(journeyDir).FlightPlan.Keys);
					return Task.FromResult(LegResult.Completed);
				},
				context => context.SetEphemeral("secret", "synthetic-secret"));
			Journey journey = MakeJourney("j-ephemeral", Declare(leg, "deploy"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);
			DirectoryReference directory = JourneyPaths.JourneyDir(dirs, journey.Id);
			Assert.Equal(JourneyState.Completed, journey.State);
			foreach (string file in Directory.GetFiles(directory.FullName))
			{
				Assert.DoesNotContain("synthetic-secret", File.ReadAllText(file), StringComparison.Ordinal);
			}
		}

		const string RootKey = "deploy.p4.root";
		const string SeedKey = "stage.workspace";
		const string WrittenKey = "stage.synced-cl";

		static TravelPackage MakePass() => new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main");

		/// <summary>One declared entry paired with the leg it resolved to — its type is its id, as the real deploy entry's is.</summary>
		static ResolvedLeg Declare(ILeg leg, string id, params string[] dependsOn)
			=> new ResolvedLeg(new DeclaredLeg(id, id, dependsOn, null), leg);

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

		static JourneyExecution MakeExecution(IAppDirectories<UnrealOnboardPlugin> dirs, Journey journey, ILogger<JourneyExecution>? logger = null)
			=> new JourneyExecution(journey, dirs, logger ?? NullLogger<JourneyExecution>.Instance);

		static JourneyRecord ReadRecord(DirectoryReference journeyDir)
			=> JsonSerializer.Deserialize<JourneyRecord>(File.ReadAllText(JourneyPaths.Record(journeyDir).FullName), UnrealOnboardJson.Options)!;

		static string? Value(JourneyRecord record, string key)
			=> record.FlightPlan.TryGetValue(key, out JsonNode? node) && node != null ? node.GetValue<string>() : null;

		[Fact]
		public async Task The_record_names_the_journey_and_the_package_it_ran()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			ScriptedLeg leg = new ScriptedLeg(
				(journeyDir, context) => Task.FromResult(LegResult.Completed),
				context => context.Set(RootKey, "D:/ws"));

			Journey journey = MakeJourney("j-record", Declare(leg, "deploy"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			JourneyRecord record = ReadRecord(JourneyPaths.JourneyDir(dirs, journey.Id));
			Assert.Equal("j-record", record.Id);
			Assert.Equal("Deploy Project Main", record.DisplayName);
			// The package identifier is persisted (the key to re-parse travel-package.json); presentation is not.
			Assert.Equal("pkg-1", record.PackageIdentifier);

			// The frozen flight-plan context round-trips flat, under the leg's own key — nothing wraps it in a per-leg
			// section, and shared code never interprets it.
			Assert.Equal("D:/ws", Value(record, RootKey));
			Assert.Single(record.FlightPlan);
		}

		[Fact]
		public async Task A_journey_that_fails_before_staging_a_ticket_writes_Failed_with_the_travel_package_and_no_ticket()
		{
			using TempAppDirectories dirs = new TempAppDirectories();

			// The leg throws before doing any of its own staging, so the journey ends Failed through the run's catch.
			ScriptedLeg leg = new ScriptedLeg((journeyDir, context) => throw new InvalidOperationException("leg blew up before staging anything"));
			Journey journey = MakeJourney("j-fail-early", Declare(leg, "deploy"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			DirectoryReference dir = JourneyPaths.JourneyDir(dirs, journey.Id);
			Assert.Equal(JourneyState.Failed, ReadRecord(dir).Status);
			Assert.True(FileReference.Exists(JourneyPaths.Record(dir)));
			// travel-package.json is staged at Running start, so it is present even for a journey whose leg failed
			// immediately — unlike boarding-pass.json, which only the deploy leg writes.
			Assert.True(FileReference.Exists(JourneyPaths.TravelPackage(dir)));
			Assert.False(FileReference.Exists(JourneyPaths.Ticket(dir)));
		}

		[Fact]
		public async Task A_key_written_before_a_leg_throws_is_on_disk_after_the_journey_fails()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			ScriptedLeg thrower = new ScriptedLeg(
				(journeyDir, context) =>
				{
					context.Set(WrittenKey, "cl-12345");
					throw new InvalidOperationException("leg blew up after writing its key");
				},
				context => context.Set(SeedKey, "ws-client"));

			Journey journey = MakeJourney("j-midfail", Declare(thrower, "a"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			// The leg never returned, so its own post-attempt write never happened — the terminal write snapshots the
			// context too, which is what keeps a partial leg's writes from being lost.
			Assert.Equal(JourneyState.Failed, journey.State);

			JourneyRecord record = ReadRecord(JourneyPaths.JourneyDir(dirs, journey.Id));
			Assert.Equal(JourneyState.Failed, record.Status);
			Assert.Equal("cl-12345", Value(record, WrittenKey));
			Assert.Equal("ws-client", Value(record, SeedKey));
		}

		[Fact]
		public async Task A_key_written_by_a_leg_that_reports_failure_is_on_disk_after_the_journey_fails()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			ScriptedLeg failing = new ScriptedLeg(
				(journeyDir, context) => { context.Set(WrittenKey, "cl-12345"); return Task.FromResult(LegResult.Failed); });

			Journey journey = MakeJourney("j-reportedfail", Declare(failing, "a"));
			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			// A leg that reports failure rather than throwing is a leg attempt like any other: its writes persist.
			Assert.Equal(JourneyState.Failed, journey.State);
			Assert.Equal("cl-12345", Value(ReadRecord(JourneyPaths.JourneyDir(dirs, journey.Id)), WrittenKey));
		}

		[Fact]
		public async Task The_record_is_on_disk_when_the_journey_announces_Running()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			Journey journey = MakeJourney("j-runningsignal", Declare(new ScriptedLeg((journeyDir, context) => Task.FromResult(LegResult.Completed)), "a"));

			JourneyState? statusOnDiskAtRunning = null;
			Exception? recordReadFailure = null;
			journey.StateChangedInline += state =>
			{
				if (state == JourneyState.Running)
				{
					try
					{
						statusOnDiskAtRunning = ReadRecord(JourneyPaths.JourneyDir(dirs, journey.Id)).Status;
					}
					catch (Exception ex)
					{
						recordReadFailure = ex;
					}
				}
			};

			await MakeExecution(dirs, journey).RunAsync(CancellationToken.None);

			// StateChangedInline runs inside the transition, so a subscriber that reads the journey's record on the
			// signal — as the coordinator's history refresh does — has to find it there, already saying Running.
			Assert.Null(recordReadFailure);
			Assert.Equal(JourneyState.Running, statusOnDiskAtRunning);
		}

		[Fact]
		public async Task A_folder_that_cannot_be_created_ends_the_journey_Failed_and_is_logged()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			CapturingLogger<JourneyExecution> logger = new CapturingLogger<JourneyExecution>();
			Journey journey = MakeJourney("j-setupfail", Declare(new ScriptedLeg((journeyDir, context) => Task.FromResult(LegResult.Completed)), "a"));

			// Occupy the journey folder's own path with a file so DirectoryReference.CreateDirectory throws in setup.
			DirectoryReference journeysRoot = JourneyPaths.JourneysRoot(dirs);
			DirectoryReference.CreateDirectory(journeysRoot);
			File.WriteAllText(FileReference.Combine(journeysRoot, journey.Id).FullName, "");

			JourneyExecution execution = MakeExecution(dirs, journey, logger);
			await execution.RunAsync(CancellationToken.None);

			// A journey with nowhere to write is a failed journey, not a stuck one: the run reaches its terminal state
			// even though it never announced Running from a folder that exists.
			Assert.Equal(JourneyState.Failed, journey.State);
			Assert.Equal(JourneyPersistenceStatus.Failed, execution.Result?.Persistence);
			JourneyResult result = Assert.IsType<JourneyResult>(execution.Result);
			Assert.Equal(3, result.PersistenceFailures.Count);
			Assert.All(result.PersistenceFailures, failure => Assert.Equal("prepare directory", failure.Operation));
			Assert.NotEmpty(logger.Errors);
		}

		[Fact]
		public async Task A_record_write_that_fails_is_logged_and_does_not_crash_the_run()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			CapturingLogger<JourneyExecution> logger = new CapturingLogger<JourneyExecution>();
			Journey journey = MakeJourney("j-writefail", Declare(new ScriptedLeg((journeyDir, context) => Task.FromResult(LegResult.Completed)), "a"));

			// Occupy journey.json's path with a directory so File.WriteAllText throws on every record write.
			DirectoryReference journeyDir = JourneyPaths.JourneyDir(dirs, journey.Id);
			DirectoryReference.CreateDirectory(new DirectoryReference(JourneyPaths.Record(journeyDir).FullName));

			JourneyExecution execution = MakeExecution(dirs, journey, logger);
			await execution.RunAsync(CancellationToken.None);

			Assert.Equal(JourneyState.Completed, journey.State);
			JourneyResult result = Assert.IsType<JourneyResult>(execution.Result);
			Assert.Equal(JourneyPersistenceStatus.Failed, result.Persistence);
			Assert.Contains(result.PersistenceFailures, failure => failure.FileName == "journey.json" && failure.Operation == "write");
			Assert.NotEmpty(logger.Errors);
		}

		[Fact]
		public async Task A_travel_package_write_that_fails_is_logged_and_does_not_crash_the_run()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			CapturingLogger<JourneyExecution> logger = new CapturingLogger<JourneyExecution>();
			Journey journey = MakeJourney("j-tpwritefail", Declare(new ScriptedLeg((journeyDir, context) => Task.FromResult(LegResult.Completed)), "a"));

			// Occupy travel-package.json's path with a directory so File.WriteAllText throws on the travel-package write.
			DirectoryReference journeyDir = JourneyPaths.JourneyDir(dirs, journey.Id);
			DirectoryReference.CreateDirectory(new DirectoryReference(JourneyPaths.TravelPackage(journeyDir).FullName));

			JourneyExecution execution = MakeExecution(dirs, journey, logger);
			await execution.RunAsync(CancellationToken.None);

			Assert.Equal(JourneyState.Completed, journey.State);
			JourneyResult result = Assert.IsType<JourneyResult>(execution.Result);
			Assert.Equal(JourneyPersistenceStatus.Failed, result.Persistence);
			Assert.Contains(result.PersistenceFailures, failure => failure.FileName == "travel-package.json" && failure.Operation == "write");
			Assert.NotEmpty(logger.Errors);
		}

		[Fact]
		public async Task A_record_write_that_fails_after_a_leg_is_logged_and_the_run_continues()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows mandatory file locking.");
			using TempAppDirectories dirs = new TempAppDirectories();
			CapturingLogger<JourneyExecution> logger = new CapturingLogger<JourneyExecution>();

			// The first leg leaves journey.json exclusively locked, so the write after its own attempt throws; the second
			// releases the lock, so the journey's later writes go through.
			FileStream? lockOnRecord = null;
			ScriptedLeg locking = new ScriptedLeg((journeyDir, context) =>
			{
				context.Set(WrittenKey, "cl-12345");
				lockOnRecord = new FileStream(JourneyPaths.Record(journeyDir).FullName, FileMode.Open, FileAccess.Read, FileShare.None);
				return Task.FromResult(LegResult.Completed);
			});
			ScriptedLeg unlocking = new ScriptedLeg((journeyDir, context) =>
			{
				Assert.NotNull(lockOnRecord);
				lockOnRecord.Dispose();
				return Task.FromResult(LegResult.Completed);
			});

			Journey journey = MakeJourney("j-legwritefail", Declare(locking, "a"), Declare(unlocking, "b", "a"));
			try
			{
				JourneyExecution execution = MakeExecution(dirs, journey, logger);
				await execution.RunAsync(CancellationToken.None);

				// Guarded like every other record write: the fault is logged and the run carries on to its own outcome —
				// output.log stays canonical, and the next successful write catches the record up.
				Assert.NotEmpty(logger.Errors);
				Assert.True(unlocking.Ran);
				Assert.Equal(JourneyState.Completed, journey.State);
				Assert.Equal("cl-12345", Value(ReadRecord(JourneyPaths.JourneyDir(dirs, journey.Id)), WrittenKey));
			}
			finally
			{
				lockOnRecord?.Dispose();
			}
		}

		/// <summary>
		/// A leg driven by two delegates — what it seeds at confirm, and what it does when it runs, with a real async
		/// boundary before it. Stands in for the one real leg type, whose own execution (a deploy.exe launch) is not what
		/// these record assertions are about.
		/// </summary>
		sealed class ScriptedLeg : ObservableObject, ILeg
		{
			readonly Func<DirectoryReference, IFlightPlanContext, Task<LegResult>> _run;
			readonly Action<IFlightPlanContext>? _seed;

			public ScriptedLeg(Func<DirectoryReference, IFlightPlanContext, Task<LegResult>> run, Action<IFlightPlanContext>? seed = null)
			{
				_run = run;
				_seed = seed;
			}

			/// <summary>Whether this leg executed at all — false for a leg the run never reached.</summary>
			public bool Ran { get; private set; }

			public bool IsValid => true;

			public void WriteFixtureInputs(IFlightPlanContext context) => _seed?.Invoke(context);

			public async Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
			{
				Ran = true;
				await Task.Yield();
				return await _run(journeyDir, context);
			}
		}

		[Fact]
		public async Task Completion_and_result_wait_for_output_writer_disposal()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			TaskCompletionSource disposeEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseDispose = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			HeldDisposeWriter writer = new HeldDisposeWriter(disposeEntered, releaseDispose);
			Journey journey = MakeJourney("j-held-flush");
			journey.Output.Publish(new OutputLine("final output", OutputSource.StdOut));
			JourneyExecution execution = new JourneyExecution(journey, dirs, NullLogger<JourneyExecution>.Instance, _ => writer);
			Task run = execution.RunAsync(CancellationToken.None);
			try
			{
				await disposeEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.False(run.IsCompleted);
				Assert.Null(execution.Result);
				Assert.Equal(JourneyState.Running, ReadRecord(JourneyPaths.JourneyDir(dirs, journey.Id)).Status);
			}
			finally
			{
				releaseDispose.TrySetResult();
			}
			await run.WaitAsync(TimeSpan.FromSeconds(5));
			JourneyResult result = Assert.IsType<JourneyResult>(execution.Result);
			Assert.Equal(JourneyState.Completed, result.State);
			Assert.Equal(JourneyPersistenceStatus.Succeeded, result.Persistence);
			Assert.Contains("final output", writer.Written);
			Assert.Equal(JourneyState.Completed, ReadRecord(JourneyPaths.JourneyDir(dirs, journey.Id)).Status);
		}

		[Fact]
		public async Task A_typed_execution_requirement_remains_available_in_the_final_result()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			OnboardRequirement requirement = new OnboardRequirement(OnboardRequirementKind.Review, "Review changed workspace", new[] { OnboardInputNames.Workspace });
			Journey journey = MakeJourney("j-required", Declare(new ScriptedLeg((_, _) => throw new OnboardRequirementException(requirement)), "deploy"));
			JourneyExecution execution = MakeExecution(dirs, journey);
			await execution.RunAsync(CancellationToken.None);
			JourneyResult result = Assert.IsType<JourneyResult>(execution.Result);
			Assert.Equal(JourneyState.Failed, result.State);
			Assert.Equal(requirement, Assert.Single(result.Requirements));
			Assert.Equal(JourneyPersistenceStatus.Succeeded, result.Persistence);
		}

		sealed class HeldDisposeWriter : StringWriter
		{
			readonly TaskCompletionSource _entered;
			readonly TaskCompletionSource _release;
			public string Written { get; private set; } = "";
			public HeldDisposeWriter(TaskCompletionSource entered, TaskCompletionSource release)
			{
				_entered = entered;
				_release = release;
			}
			public override async ValueTask DisposeAsync()
			{
				_entered.TrySetResult();
				await _release.Task;
				Written = ToString();
				base.Dispose(true);
			}
		}

		// Points the plugin's data directory at a throwaway temp folder, cleaned up on dispose.
		sealed class TempAppDirectories : IAppDirectories<UnrealOnboardPlugin>, IDisposable
		{
			readonly DirectoryReference _root;

			public TempAppDirectories()
			{
				_root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-persistence-{Guid.NewGuid():N}"));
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

		// Captures error-level log entries so a write-failure test can assert the fault was logged.
		sealed class CapturingLogger<T> : ILogger<T>
		{
			public List<string> Errors { get; } = new List<string>();

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (logLevel == LogLevel.Error)
				{
					Errors.Add(formatter(state, exception));
				}
			}
		}
	}
}
