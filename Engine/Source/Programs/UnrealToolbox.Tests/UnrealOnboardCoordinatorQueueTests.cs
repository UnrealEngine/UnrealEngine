// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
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
	/// Covers the coordinator's ownership of the confirmed-journey queue: one journey runs at a time and the next starts
	/// only once the one before it is terminal (D-A-9), a running journey is stopped through the execution that owns its
	/// cancellation signal while a still-queued one is cancelled outright and never runs (REQ-F-16, REQ-F-19).
	/// </summary>
	public class UnrealOnboardCoordinatorQueueTests
	{
		[Fact]
		public async Task A_second_journey_starts_only_after_the_first_reaches_a_terminal_state()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			Gate first = new Gate();
			Journey running = MakeJourney("j-first", first.Leg);
			ScriptedLeg secondLeg = new ScriptedLeg((output, ct) => Task.FromResult(LegResult.Completed));
			Journey queued = MakeJourney("j-second", secondLeg);

			Task secondReleased = WhenReleased(coordinator, "j-second");
			coordinator.Enqueue(running);
			await first.Entered.WaitAsync(TimeSpan.FromSeconds(30));

			coordinator.Enqueue(queued);

			try
			{
				// One journey at a time (D-A-9): the second waits in confirmation order while the first holds the slot.
				Assert.Equal(JourneyState.Running, running.State);
				Assert.Equal(JourneyState.Queued, queued.State);
				Assert.False(secondLeg.Ran);
			}
			finally
			{
				first.Release();
			}
			await secondReleased;

			// The queue advances off the completed run, so the journey behind it runs without a second Enqueue.
			Assert.Equal(JourneyState.Completed, running.State);
			Assert.Equal(JourneyState.Completed, queued.State);
			Assert.True(secondLeg.Ran);
		}

		[Fact]
		public async Task Cancelling_the_running_journey_ends_it_cancelled()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// The leg runs until its token is cancelled — the signal reaches it through the journey's own execution.
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ScriptedLeg blocking = new ScriptedLeg(async (output, ct) =>
			{
				entered.TrySetResult();
				await Task.Delay(Timeout.Infinite, ct);
				return LegResult.Completed;
			});

			Journey journey = MakeJourney("j-cancel-running", blocking);
			Task released = WhenReleased(coordinator, journey.Id);
			coordinator.Enqueue(journey);
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(30));

			coordinator.Cancel(journey.Id);
			await released;

			Assert.Equal(JourneyState.Cancelled, journey.State);
		}

		[Fact]
		public async Task Cancelling_a_queued_journey_stops_it_ever_running()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			Gate first = new Gate();
			Journey running = MakeJourney("j-holding", first.Leg);
			ScriptedLeg queuedLeg = new ScriptedLeg((output, ct) => Task.FromResult(LegResult.Completed));
			Journey queued = MakeJourney("j-cancel-queued", queuedLeg);
			ScriptedLeg nextLeg = new ScriptedLeg((output, ct) => Task.FromResult(LegResult.Completed));
			Journey next = MakeJourney("j-after-cancelled", nextLeg);

			Task nextReleased = WhenReleased(coordinator, next.Id);
			coordinator.Enqueue(running);
			await first.Entered.WaitAsync(TimeSpan.FromSeconds(30));
			coordinator.Enqueue(queued);

			coordinator.Cancel(queued.Id);
			coordinator.Enqueue(next);

			try
			{
				// A journey with no run behind it yet goes straight to its terminal state, so the queue never picks it up.
				Assert.Equal(JourneyState.Cancelled, queued.State);
				Assert.Null(queued.Execution);
				Assert.DoesNotContain(coordinator.Active, journey => journey.Id == queued.Id);
			}
			finally
			{
				first.Release();
			}
			await nextReleased;

			Assert.False(queuedLeg.Ran);
			Assert.True(nextLeg.Ran);
		}

		// --- Harness -----------------------------------------------------------------------------------------------

		// Completes when the journey leaves the live set, after its run and output writer have released their files.
		static async Task WhenReleased(UnrealOnboardCoordinator coordinator, string journeyId)
		{
			TaskCompletionSource released = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool wasActive = false;
			void OnHistoryChanged()
			{
				bool isActive = coordinator.Active.Any(journey => string.Equals(journey.Id, journeyId, StringComparison.OrdinalIgnoreCase));
				wasActive |= isActive;
				if (wasActive && !isActive)
				{
					released.TrySetResult();
				}
			}
			coordinator.HistoryChanged += OnHistoryChanged;
			try
			{
				await released.Task.WaitAsync(TimeSpan.FromSeconds(30));
			}
			finally
			{
				coordinator.HistoryChanged -= OnHistoryChanged;
			}
		}

		static Journey MakeJourney(string id, ILeg leg)
			=> new Journey(
				id,
				"Deploy " + id,
				new BoardingPass("pkg-1", "{\"stream\":\"//Fortnite/Main\"}", "//Fortnite/Main"),
				new FlightPlanContext(),
				new[] { new ResolvedLeg(new DeclaredLeg("deploy", "deploy", Array.Empty<string>(), null), leg) });

		static UnrealOnboardCoordinator MakeCoordinator(IAppDirectories<UnrealOnboardPlugin> dirs)
			=> new UnrealOnboardCoordinator(
				Array.Empty<ITravelPackageSource>(),
				new IPackageParser[] { new V002BoardingPassParser() },
				journey => new JourneyExecution(journey, dirs, new NoopLogger<JourneyExecution>()),
				dirs,
				new JourneyHistoryStore(dirs, new NoopLogger<JourneyHistoryStore>()),
				new JsonConfig<UnrealOnboardSettings>(new FileReference(Path.Combine(Path.GetTempPath(), $"uc-queue-{Guid.NewGuid():N}.json"))),
				new FakeToolService(),
				new FakeHost(),
				new NoopLogger<UnrealOnboardCoordinator>());

		/// <summary>A leg that parks mid-run until released — what holds the running slot while the test observes the queue.</summary>
		sealed class Gate
		{
			readonly TaskCompletionSource _entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource _release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public Gate()
				=> Leg = new ScriptedLeg(async (output, ct) =>
				{
					_entered.TrySetResult();
					await _release.Task.WaitAsync(ct);
					return LegResult.Completed;
				});

			public ILeg Leg { get; }

			public Task Entered => _entered.Task;

			public void Release() => _release.TrySetResult();
		}

		/// <summary>
		/// A leg driven by a delegate — what it writes and what it reports when it runs. Stands in for the one real leg
		/// type, whose own execution (a deploy.exe launch) is not what these queue assertions are about.
		/// </summary>
		sealed class ScriptedLeg : ObservableObject, ILeg
		{
			readonly Func<IOutputWriter, CancellationToken, Task<LegResult>> _run;
			int _ran;

			public ScriptedLeg(Func<IOutputWriter, CancellationToken, Task<LegResult>> run) => _run = run;

			/// <summary>Whether this leg executed at all — false for a leg the queue never reached.</summary>
			public bool Ran => Volatile.Read(ref _ran) != 0;

			public bool IsValid => true;

			public void SeedContext(IFlightPlanContext context)
			{
			}

			public async Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
			{
				Interlocked.Exchange(ref _ran, 1);
				await Task.Yield();
				return await _run(output, ct);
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

		sealed class FakeHost : IToolboxPluginHost
		{
			public void UpdateStatus() { }
			public void OpenToolboxPage(ToolboxPage page) { }
			public void OpenToolsForUgs() { }
			public void OpenPluginSettings(Type pluginType) { }
			public IToolboxWindow ShowWindow(Avalonia.Controls.Control content, string title) => throw new NotSupportedException();
			public void RevealInFileBrowser(string path) { }
			public void ExitApplication() { }
		}

		// Points the plugin's data directory at a throwaway temp folder, cleaned up on dispose.
		sealed class TempAppDirectories : IAppDirectories<UnrealOnboardPlugin>, IDisposable
		{
			readonly DirectoryReference _root;

			public TempAppDirectories()
			{
				_root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-queue-{Guid.NewGuid():N}"));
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
