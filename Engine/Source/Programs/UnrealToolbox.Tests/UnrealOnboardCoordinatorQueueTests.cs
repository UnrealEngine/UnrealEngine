// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			Gate first = new Gate();
			Journey running = MakeJourney("j-first", first.Leg);
			ScriptedLeg secondLeg = new ScriptedLeg((output, ct) => Task.FromResult(LegResult.Completed));
			Journey queued = MakeJourney("j-second", secondLeg);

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
			await coordinator.WaitForCompletionAsync(queued.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30));

			// The queue advances off the completed run, so the journey behind it runs without a second Enqueue.
			Assert.Equal(JourneyState.Completed, running.State);
			Assert.Equal(JourneyState.Completed, queued.State);
			Assert.True(secondLeg.Ran);
		}

		[Fact]
		public async Task Cancelling_the_running_journey_ends_it_cancelled()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			// The leg runs until its token is cancelled — the signal reaches it through the journey's own execution.
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ScriptedLeg blocking = new ScriptedLeg(async (output, ct) =>
			{
				entered.TrySetResult();
				await Task.Delay(Timeout.Infinite, ct);
				return LegResult.Completed;
			});

			Journey journey = MakeJourney("j-cancel-running", blocking);
			journey.ExecutionContext.SetEphemeral("credential", "synthetic-private-value");
			coordinator.Enqueue(journey);
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(30));

			JourneyResult result = await coordinator.CancelAsync(journey.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30));
			Assert.Equal(JourneyState.Cancelled, result.State);

			Assert.Equal(JourneyState.Cancelled, journey.State);
			Assert.Null(journey.ExecutionContext.Get<string>("credential"));
		}

		[Fact]
		public async Task Cancelling_a_queued_journey_stops_it_ever_running()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);

			Gate first = new Gate();
			Journey running = MakeJourney("j-holding", first.Leg);
			ScriptedLeg queuedLeg = new ScriptedLeg((output, ct) => Task.FromResult(LegResult.Completed));
			Journey queued = MakeJourney("j-cancel-queued", queuedLeg);
			queued.ExecutionContext.SetEphemeral("credential", "synthetic-private-value");
			queued.ExecutionContext.Set("saved-choice", "retry-value");
			ScriptedLeg nextLeg = new ScriptedLeg((output, ct) => Task.FromResult(LegResult.Completed));
			Journey next = MakeJourney("j-after-cancelled", nextLeg);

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
				Assert.Null(queued.ExecutionContext.Get<string>("credential"));
				Assert.Equal("retry-value", queued.Context.Get<string>("saved-choice"));
				Assert.Contains(coordinator.Active, journey => journey.Id == queued.Id);
				JourneyResult result = await coordinator.WaitForCompletionAsync(queued.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30));
				Assert.Equal(JourneyPersistenceStatus.NotAttempted, result.Persistence);
				Assert.NotNull(result.EndedAt);
			}
			finally
			{
				first.Release();
			}
			await coordinator.WaitForCompletionAsync(next.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30));

			Assert.False(queuedLeg.Ran);
			Assert.True(nextLeg.Ran);
		}

		[Fact]
		public async Task Shutdown_cancels_the_queue_and_waits_for_the_running_legs_cleanup()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource cleanupEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseCleanup = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ScriptedLeg first = new ScriptedLeg(async (_, ct) =>
			{
				try
				{
					entered.TrySetResult();
					await Task.Delay(Timeout.Infinite, ct);
					return LegResult.Completed;
				}
				finally
				{
					cleanupEntered.TrySetResult();
					await releaseCleanup.Task;
				}
			});
			ScriptedLeg queuedLeg = new ScriptedLeg((_, _) => Task.FromResult(LegResult.Completed));
			Journey running = MakeJourney("shutdown-running", first);
			Journey queued = MakeJourney("shutdown-queued", queuedLeg);
			coordinator.Enqueue(running);
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
			coordinator.Enqueue(queued);
			Task stopping = coordinator.StopAsync();
			try
			{
				await cleanupEntered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.False(stopping.IsCompleted);
				Assert.False(coordinator.WaitForCompletionAsync(running.Id, CancellationToken.None).IsCompleted);
				JourneyResult queuedResult = await coordinator.WaitForCompletionAsync(queued.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Equal(JourneyState.Cancelled, queuedResult.State);
				Assert.Equal(JourneyPersistenceStatus.NotAttempted, queuedResult.Persistence);
				Assert.False(queuedLeg.Ran);
				Assert.Throws<ObjectDisposedException>(() => coordinator.Enqueue(MakeJourney("too-late", queuedLeg)));
			}
			finally
			{
				releaseCleanup.TrySetResult();
			}
			await stopping.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Equal(JourneyState.Cancelled, (await coordinator.WaitForCompletionAsync(running.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5))).State);
			Assert.False(queuedLeg.Ran);
			Assert.Same(stopping, coordinator.StopAsync());
		}

		[Fact]
		public async Task Shutdown_does_not_require_a_callers_synchronization_context_to_run()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task owned = coordinator.RunOwnedAsync(async ct =>
			{
				entered.TrySetResult();
				await Task.Delay(Timeout.Infinite, ct);
				return true;
			}, CancellationToken.None);
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
			DeferredSynchronizationContext deferred = new DeferredSynchronizationContext();
			SynchronizationContext? previous = SynchronizationContext.Current;
			Task stopping;
			try
			{
				SynchronizationContext.SetSynchronizationContext(deferred);
				stopping = coordinator.StopAsync();
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previous);
			}
			await stopping.WaitAsync(TimeSpan.FromSeconds(5));
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => owned);
			Assert.Equal(0, deferred.PostCount);
		}

		[Fact]
		public async Task Throwing_and_blocked_observers_do_not_interrupt_acceptance_or_queue_completion()
		{
			using TempAppDirectories dirs = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = MakeCoordinator(dirs);
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource exited = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using ManualResetEventSlim release = new ManualResetEventSlim();
			void Blocked(Journey journey)
			{
				entered.TrySetResult();
				release.Wait(TimeSpan.FromSeconds(10));
				exited.TrySetResult();
			}
			coordinator.JourneyAdded += _ => throw new InvalidOperationException("added observer fixture");
			coordinator.StateChanged += _ => throw new InvalidOperationException("state observer fixture");
			coordinator.JourneyAdded += Blocked;
			Gate first = new Gate();
			Journey running = MakeJourney("observer-first", first.Leg);
			Journey queued = MakeJourney("observer-next", new ScriptedLeg((_, _) => Task.FromResult(LegResult.Completed)));
			try
			{
				coordinator.Enqueue(running);
				await first.Entered.WaitAsync(TimeSpan.FromSeconds(5));
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				coordinator.Enqueue(queued);
				first.Release();
				Assert.Equal(JourneyState.Completed, (await coordinator.WaitForCompletionAsync(queued.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5))).State);
				coordinator.JourneyAdded -= Blocked;
			}
			finally
			{
				first.Release();
				release.Set();
				if (entered.Task.IsCompletedSuccessfully)
				{
					await exited.Task.WaitAsync(TimeSpan.FromSeconds(5));
				}
			}
		}

		sealed class DeferredSynchronizationContext : SynchronizationContext
		{
			int _posts;
			public int PostCount => Volatile.Read(ref _posts);
			public override void Post(SendOrPostCallback callback, object? state) => Interlocked.Increment(ref _posts);
		}

		// --- Harness -----------------------------------------------------------------------------------------------

		static Journey MakeJourney(string id, ILeg leg)
			=> new Journey(
				id,
				"Deploy " + id,
				new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main"),
				new FlightPlanContext(),
				new[] { new ResolvedLeg(new DeclaredLeg("deploy", "deploy", Array.Empty<string>(), null), leg) });

		static UnrealOnboardCoordinator MakeCoordinator(IAppDirectories<UnrealOnboardPlugin> dirs)
			=> new UnrealOnboardCoordinator(
				Array.Empty<ITravelPackageSource>(),
				new IPackageParser[] { new BoardingPassParser() },
				journey => new JourneyExecution(journey, dirs, new NoopLogger<JourneyExecution>()),
				dirs,
				new JourneyHistoryStore(dirs, new NoopLogger<JourneyHistoryStore>()),
				new JsonConfig<UnrealOnboardSettings>(new FileReference(Path.Combine(Path.GetTempPath(), $"uc-queue-{Guid.NewGuid():N}.json"))),
				new FakeToolService(),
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
