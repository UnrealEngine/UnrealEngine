// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Controls;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class UnrealOnboardCoordinatorStorageTests
	{
		[Fact]
		public async Task Journey_storage_failure_does_not_block_the_next_queued_journey()
		{
			using TempAppDirectories directories = new TempAppDirectories();
			FailFirstDataDirectory executionDirectories = new FailFirstDataDirectory(directories, new AppDirectoryException("data directory unavailable"));
			FileReference settingsFile = new FileReference(Path.Combine(Path.GetTempPath(), $"uc-coord-storage-{Guid.NewGuid():N}.json"));
			UnrealOnboardCoordinator coordinator = new UnrealOnboardCoordinator(
				Array.Empty<ITravelPackageSource>(),
				Array.Empty<IPackageParser>(),
				journey => new JourneyExecution(journey, executionDirectories, NullLogger<JourneyExecution>.Instance),
				directories,
				new JourneyHistoryStore(directories, NullLogger<JourneyHistoryStore>.Instance),
				new JsonConfig<UnrealOnboardSettings>(settingsFile),
				new UnusedToolService(),
				new UnusedHost(),
				NullLogger<UnrealOnboardCoordinator>.Instance);

			Journey failed = MakeJourney("storage-failure");
			Task failedTerminal = WhenTerminal(coordinator, failed.Id);
			coordinator.Enqueue(failed);
			await failedTerminal.WaitAsync(TimeSpan.FromSeconds(30));

			Journey next = MakeJourney("after-storage-failure");
			Task nextTerminal = WhenTerminal(coordinator, next.Id);
			Exception? escaped = Record.Exception(() => coordinator.Enqueue(next));
			await nextTerminal.WaitAsync(TimeSpan.FromSeconds(30));

			Assert.Null(escaped);
			Assert.Equal(JourneyState.Failed, failed.State);
			Assert.Equal(JourneyState.Completed, next.State);
		}

		[Fact]
		public void Opening_the_journeys_root_contains_data_directory_failures()
		{
			AppDirectoryException failure = new AppDirectoryException("data directory unavailable");
			CapturingLogger<UnrealOnboardCoordinator> logger = new CapturingLogger<UnrealOnboardCoordinator>();
			FailingAppDirectories directories = new FailingAppDirectories(failure);
			FileReference settingsFile = new FileReference(Path.Combine(Path.GetTempPath(), $"uc-coord-storage-{Guid.NewGuid():N}.json"));
			UnrealOnboardCoordinator coordinator = new UnrealOnboardCoordinator(
				Array.Empty<ITravelPackageSource>(),
				Array.Empty<IPackageParser>(),
				_ => throw new NotSupportedException(),
				directories,
				new JourneyHistoryStore(directories, NullLogger<JourneyHistoryStore>.Instance),
				new JsonConfig<UnrealOnboardSettings>(settingsFile),
				new UnusedToolService(),
				new UnusedHost(),
				logger);

			Exception? escaped = Record.Exception(coordinator.OpenJourneysRootLocation);

			Assert.Null(escaped);
			Assert.Same(failure, Assert.Single(logger.Exceptions));
		}

		[Fact]
		public void Opening_a_journeys_log_contains_data_directory_failures()
		{
			AppDirectoryException failure = new AppDirectoryException("data directory unavailable");
			CapturingLogger<UnrealOnboardCoordinator> logger = new CapturingLogger<UnrealOnboardCoordinator>();
			FailingAppDirectories directories = new FailingAppDirectories(failure);
			FileReference settingsFile = new FileReference(Path.Combine(Path.GetTempPath(), $"uc-coord-storage-{Guid.NewGuid():N}.json"));
			UnrealOnboardCoordinator coordinator = new UnrealOnboardCoordinator(
				Array.Empty<ITravelPackageSource>(),
				Array.Empty<IPackageParser>(),
				_ => throw new NotSupportedException(),
				directories,
				new JourneyHistoryStore(directories, NullLogger<JourneyHistoryStore>.Instance),
				new JsonConfig<UnrealOnboardSettings>(settingsFile),
				new UnusedToolService(),
				new UnusedHost(),
				logger);

			Exception? escaped = Record.Exception(() => coordinator.OpenJourneyLogLocation("missing"));

			Assert.Null(escaped);
			Assert.Same(failure, Assert.Single(logger.Exceptions));
		}

		[Fact]
		public async Task A_scan_cannot_remove_a_history_entry_added_after_it_started()
		{
			using TempAppDirectories directories = new TempAppDirectories();
			UnrealOnboardCoordinator coordinator = new UnrealOnboardCoordinator(
				Array.Empty<ITravelPackageSource>(),
				Array.Empty<IPackageParser>(),
				journey => new JourneyExecution(journey, directories, NullLogger<JourneyExecution>.Instance),
				directories,
				new JourneyHistoryStore(directories, NullLogger<JourneyHistoryStore>.Instance),
				new JsonConfig<UnrealOnboardSettings>(new FileReference(Path.Combine(Path.GetTempPath(), $"uc-coord-storage-{Guid.NewGuid():N}.json"))),
				new UnusedToolService(),
				new UnusedHost(),
				NullLogger<UnrealOnboardCoordinator>.Instance);
			Journey completedWhileScanning = MakeJourney("completed-during-scan");
			Task terminal = WhenTerminal(coordinator, completedWhileScanning.Id);
			coordinator.Enqueue(completedWhileScanning);
			await terminal.WaitAsync(TimeSpan.FromSeconds(30));
			JourneySummary completedSummary = Assert.Single(coordinator.History);
			Assert.True(SpinWait.SpinUntil(
				() => coordinator.Active.All(journey => !string.Equals(journey.Id, completedWhileScanning.Id, StringComparison.OrdinalIgnoreCase)),
				TimeSpan.FromSeconds(5)));

			coordinator.MergeScan(Array.Empty<JourneySummary>(), new Dictionary<string, JourneySummary>(StringComparer.OrdinalIgnoreCase));

			Assert.Same(completedSummary, Assert.Single(coordinator.History));
		}

		[Fact]
		public async Task A_synchronously_cancelled_history_scan_does_not_block_later_refreshes()
		{
			using TempAppDirectories directories = new TempAppDirectories();
			UnrealOnboardCoordinator coordinator = new UnrealOnboardCoordinator(
				Array.Empty<ITravelPackageSource>(),
				Array.Empty<IPackageParser>(),
				journey => new JourneyExecution(journey, directories, NullLogger<JourneyExecution>.Instance),
				directories,
				new JourneyHistoryStore(directories, NullLogger<JourneyHistoryStore>.Instance),
				new JsonConfig<UnrealOnboardSettings>(new FileReference(Path.Combine(Path.GetTempPath(), $"uc-coord-storage-{Guid.NewGuid():N}.json"))),
				new UnusedToolService(),
				new UnusedHost(),
				NullLogger<UnrealOnboardCoordinator>.Instance);
			int changes = 0;
			coordinator.HistoryChanged += () => changes++;
			using CancellationTokenSource cancelled = new CancellationTokenSource();
			cancelled.Cancel();

			Task cancelledScan = coordinator.RefreshHistoryAsync(cancelled.Token);
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => cancelledScan);
			await coordinator.RefreshHistoryAsync(CancellationToken.None);

			Assert.Equal(1, changes);
		}

		[Theory]
		[InlineData("")]
		[InlineData(".")]
		[InlineData("..")]
		[InlineData("../outside")]
		[InlineData("..\\outside")]
		[InlineData("/outside")]
		[InlineData("C:outside")]
		[InlineData("journey.")]
		[InlineData("journey ")]
		public void Journey_ids_must_be_single_safe_directory_names(string journeyId)
		{
			using TempAppDirectories directories = new TempAppDirectories();

			Assert.Throws<ArgumentException>(() => JourneyPaths.JourneyDir(directories, journeyId));
		}

		static Journey MakeJourney(string id)
			=> new Journey(
				id,
				"Deploy " + id,
				new BoardingPass("pkg-1", "{\"stream\":\"//Fortnite/Main\"}", "//Fortnite/Main"),
				new FlightPlanContext(),
				Array.Empty<ResolvedLeg>());

		static Task WhenTerminal(UnrealOnboardCoordinator coordinator, string journeyId)
		{
			TaskCompletionSource done = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			coordinator.StateChanged += journey =>
			{
				if (journey.Id == journeyId && journey.State is JourneyState.Completed or JourneyState.Failed or JourneyState.Cancelled)
				{
					done.TrySetResult();
				}
			};
			return done.Task;
		}

		sealed class FailFirstDataDirectory : IAppDirectories<UnrealOnboardPlugin>
		{
			readonly IAppDirectories<UnrealOnboardPlugin> _inner;
			readonly AppDirectoryException _failure;
			int _fail = 1;

			public FailFirstDataDirectory(IAppDirectories<UnrealOnboardPlugin> inner, AppDirectoryException failure)
			{
				_inner = inner;
				_failure = failure;
			}

			public DirectoryReference GetDataDirectory()
			{
				if (Interlocked.Exchange(ref _fail, 0) == 1)
				{
					throw _failure;
				}
				return _inner.GetDataDirectory();
			}

			public DirectoryReference GetCacheDirectory() => _inner.GetCacheDirectory();
		}

		sealed class FailingAppDirectories : IAppDirectories<UnrealOnboardPlugin>
		{
			readonly AppDirectoryException _failure;

			public FailingAppDirectories(AppDirectoryException failure) => _failure = failure;

			public DirectoryReference GetDataDirectory() => throw _failure;
			public DirectoryReference GetCacheDirectory() => throw _failure;
		}

		sealed class UnusedToolService : IHordeToolService
		{
			public Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct) => throw new NotSupportedException();
			public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct) => throw new NotSupportedException();
			public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => throw new NotSupportedException();
		}

		sealed class UnusedHost : IToolboxPluginHost
		{
			public void UpdateStatus() { }
			public void OpenToolboxPage(ToolboxPage page) { }
			public void OpenToolsForUgs() { }
			public void OpenPluginSettings(Type pluginType) { }
			public IToolboxWindow ShowWindow(Control content, string title) => throw new NotSupportedException();
			public void RevealInFileBrowser(string path) => throw new NotSupportedException();
			public void ExitApplication() { }
		}

		sealed class TempAppDirectories : IAppDirectories<UnrealOnboardPlugin>, IDisposable
		{
			readonly DirectoryReference _root;

			public TempAppDirectories()
			{
				_root = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-coord-storage-{Guid.NewGuid():N}"));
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

		sealed class CapturingLogger<T> : ILogger<T>
		{
			public List<Exception> Exceptions { get; } = new List<Exception>();

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (logLevel >= LogLevel.Error && exception != null)
				{
					Exceptions.Add(exception);
				}
			}
		}
	}
}
