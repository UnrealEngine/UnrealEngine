// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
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
			await using UnrealOnboardCoordinator coordinator = new UnrealOnboardCoordinator(
				Array.Empty<ITravelPackageSource>(),
				Array.Empty<IPackageParser>(),
				journey => new JourneyExecution(journey, executionDirectories, NullLogger<JourneyExecution>.Instance),
				directories,
				new JourneyHistoryStore(directories, NullLogger<JourneyHistoryStore>.Instance),
				new JsonConfig<UnrealOnboardSettings>(settingsFile),
				new UnusedToolService(),
				NullLogger<UnrealOnboardCoordinator>.Instance);

			Journey failed = MakeJourney("storage-failure");
			coordinator.Enqueue(failed);
			JourneyResult failedResult = await coordinator.WaitForCompletionAsync(failed.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30));

			Journey next = MakeJourney("after-storage-failure");
			Exception? escaped = Record.Exception(() => coordinator.Enqueue(next));
			Assert.Null(escaped);
			await coordinator.WaitForCompletionAsync(next.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30));

			Assert.Equal(JourneyState.Failed, failed.State);
			Assert.Equal(JourneyPersistenceStatus.Failed, failedResult.Persistence);
			Assert.Contains(failedResult.PersistenceFailures, failure => failure.FileName == "journey.json");
			Assert.Equal(JourneyState.Completed, next.State);
		}

		[Fact]
		public async Task Directory_lookup_surfaces_storage_failure_to_the_presentation_caller()
		{
			AppDirectoryException failure = new AppDirectoryException("data directory unavailable");
			FailingAppDirectories directories = new FailingAppDirectories(failure);
			await using UnrealOnboardCoordinator coordinator = new UnrealOnboardCoordinator(
				Array.Empty<ITravelPackageSource>(), Array.Empty<IPackageParser>(), _ => throw new NotSupportedException(),
				directories, new JourneyHistoryStore(directories, NullLogger<JourneyHistoryStore>.Instance),
				new JsonConfig<UnrealOnboardSettings>(new FileReference(Path.Combine(Path.GetTempPath(), $"uc-coord-storage-{Guid.NewGuid():N}.json"))),
				new UnusedToolService(), NullLogger<UnrealOnboardCoordinator>.Instance);

			Assert.Same(failure, Assert.Throws<AppDirectoryException>(() => coordinator.GetJourneysRootDirectory()));
			Assert.Same(failure, Assert.Throws<AppDirectoryException>(() => coordinator.GetJourneyDirectory("missing")));
		}

		[Fact]
		public async Task A_scan_cannot_remove_a_history_entry_added_after_it_started()
		{
			using TempAppDirectories directories = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = new UnrealOnboardCoordinator(
				Array.Empty<ITravelPackageSource>(),
				Array.Empty<IPackageParser>(),
				journey => new JourneyExecution(journey, directories, NullLogger<JourneyExecution>.Instance),
				directories,
				new JourneyHistoryStore(directories, NullLogger<JourneyHistoryStore>.Instance),
				new JsonConfig<UnrealOnboardSettings>(new FileReference(Path.Combine(Path.GetTempPath(), $"uc-coord-storage-{Guid.NewGuid():N}.json"))),
				new UnusedToolService(),
				NullLogger<UnrealOnboardCoordinator>.Instance);
			Journey completedWhileScanning = MakeJourney("completed-during-scan");
			coordinator.Enqueue(completedWhileScanning);
			await coordinator.WaitForCompletionAsync(completedWhileScanning.Id, CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(30));
			JourneySummary completedSummary = Assert.Single(coordinator.History);
			Assert.True(SpinWait.SpinUntil(
				() => coordinator.Active.All(journey => !string.Equals(journey.Id, completedWhileScanning.Id, StringComparison.OrdinalIgnoreCase)),
				TimeSpan.FromSeconds(5)));

			coordinator.MergeScan(Array.Empty<JourneySummary>(), new Dictionary<string, JourneySummary>(StringComparer.OrdinalIgnoreCase));

			Assert.Same(completedSummary, Assert.Single(coordinator.History));
		}

		[Fact]
		public async Task A_precancelled_history_refresh_returns_cancellation_and_does_not_block_later_refreshes()
		{
			using TempAppDirectories directories = new TempAppDirectories();
			await using UnrealOnboardCoordinator coordinator = new UnrealOnboardCoordinator(
				Array.Empty<ITravelPackageSource>(),
				Array.Empty<IPackageParser>(),
				journey => new JourneyExecution(journey, directories, NullLogger<JourneyExecution>.Instance),
				directories,
				new JourneyHistoryStore(directories, NullLogger<JourneyHistoryStore>.Instance),
				new JsonConfig<UnrealOnboardSettings>(new FileReference(Path.Combine(Path.GetTempPath(), $"uc-coord-storage-{Guid.NewGuid():N}.json"))),
				new UnusedToolService(),
				NullLogger<UnrealOnboardCoordinator>.Instance);
			TaskCompletionSource changed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			coordinator.HistoryChanged += () => changed.TrySetResult();
			using CancellationTokenSource cancelled = new CancellationTokenSource();
			cancelled.Cancel();

			Task refresh = coordinator.RefreshHistoryAsync(cancelled.Token);
			OperationCanceledException exception = await Assert.ThrowsAnyAsync<OperationCanceledException>(() => refresh);
			Assert.Equal(cancelled.Token, exception.CancellationToken);
			Assert.True(refresh.IsCanceled);
			await coordinator.RefreshHistoryAsync(CancellationToken.None);

			await changed.Task.WaitAsync(TimeSpan.FromSeconds(5));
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
				new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main"),
				new FlightPlanContext(),
				Array.Empty<ResolvedLeg>());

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

	}
}
