// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class SourceSettingsViewModelTests
	{
		[AvaloniaFact]
		public async Task Background_catalog_change_updates_added_files_on_the_UI_thread()
		{
			FileSourceSettingsCoordinator coordinator = new FileSourceSettingsCoordinator();
			using FileSourceSettingsViewModel viewModel = new FileSourceSettingsViewModel(coordinator);
			TaskCompletionSource<bool> refreshedOnUiThread = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			viewModel.AddedFiles.CollectionChanged += (_, _) =>
			{
				if (viewModel.AddedFiles.Count == 1)
				{
					refreshedOnUiThread.TrySetResult(Dispatcher.UIThread.CheckAccess());
				}
			};
			coordinator.AddedFilePasses = new[] { Entry("background") };

			await Task.Run(coordinator.RaiseCatalogChanged);

			Assert.True(await refreshedOnUiThread.Task.WaitAsync(TimeSpan.FromSeconds(5)));
		}

		[AvaloniaFact]
		public void Catalog_change_captured_before_disposal_is_inert_after_disposal()
		{
			FileSourceSettingsCoordinator coordinator = new FileSourceSettingsCoordinator();
			FileSourceSettingsViewModel viewModel = new FileSourceSettingsViewModel(coordinator);
			Action capturedCatalogChanged = coordinator.CaptureCatalogChanged();
			coordinator.AddedFilePasses = new[] { Entry("disposed") };

			viewModel.Dispose();
			capturedCatalogChanged();
			Dispatcher.UIThread.RunJobs();

			Assert.Empty(viewModel.AddedFiles);
		}

		[Fact]
		public async Task File_picker_failure_is_reported_and_contained()
		{
			InvalidOperationException failure = new InvalidOperationException("File picker failed.");
			List<Exception> reported = new List<Exception>();
			bool addCalled = false;

			await FileSourceSettingsView.PickAndAddFilesAsync(
				() => Task.FromException<IReadOnlyList<IStorageFile>>(failure),
				_ => addCalled = true,
				reported.Add);

			Assert.False(addCalled);
			Assert.Same(failure, Assert.Single(reported));
		}

		[Fact]
		public async Task Selected_file_ingestion_failure_is_reported_and_contained()
		{
			InvalidOperationException failure = new InvalidOperationException("Ingestion failed.");
			List<Exception> reported = new List<Exception>();

			await FileSourceSettingsView.PickAndAddFilesAsync(
				() => Task.FromResult<IReadOnlyList<IStorageFile>>(Array.Empty<IStorageFile>()),
				_ => throw failure,
				reported.Add);

			Assert.Same(failure, Assert.Single(reported));
		}

		static CatalogEntry Entry(string identifier) => new CatalogEntry(
			Identifier: identifier,
			Label: identifier,
			Ref: new PackageRef("file", identifier + ".json"),
			Facets: Array.Empty<Facet>(),
			Description: "",
			IsFeatured: false,
			Presentation: null,
			Detail: null);
	}

	sealed class FileSourceSettingsCoordinator : IUnrealOnboardCoordinator
	{
		public IReadOnlyList<Journey> Active => Array.Empty<Journey>();
		public event Action<Journey>? StateChanged { add { } remove { } }
		public event Action? CatalogChanged;
		public event Action<Journey>? JourneyAdded { add { } remove { } }
		public IReadOnlyList<JourneySummary> History => Array.Empty<JourneySummary>();
		public event Action? HistoryChanged { add { } remove { } }
		public IReadOnlyCollection<string> Favorites => Array.Empty<string>();
		public bool DiscoverFeaturedExpanded { get; set; } = true;
		public bool DiscoverFavoritesExpanded { get; set; } = true;
		public string DeployToolId { get; set; } = "deploy-tool-windows";
		public string? DeployToolPinnedDeploymentId { get; set; }
		public IReadOnlyList<CatalogEntry> AddedFilePasses { get; set; } = Array.Empty<CatalogEntry>();

		public Action CaptureCatalogChanged() => CatalogChanged ?? throw new InvalidOperationException("No catalog subscriber.");
		public void RaiseCatalogChanged() => CatalogChanged?.Invoke();
		public Task<OnboardInputDescription> DescribeInputsAsync(string identifier, CancellationToken ct) => throw new NotSupportedException();
		public Task<OnboardInputDescription> DescribeInputsAsync(OnboardInputDraft draft, CancellationToken ct) => throw new NotSupportedException();
		public Task<OnboardPreparationResult> PrepareAsync(OnboardInputDraft draft, CancellationToken ct) => throw new NotSupportedException();
		public Journey Accept(PreparedOnboardOperation prepared, CancellationToken ct) => throw new NotSupportedException();
		public OnboardInputDraft CreateRetryDraft(Journey journey) => throw new NotSupportedException();
		public Task<JourneyResult> WaitForCompletionAsync(string journeyId, CancellationToken ct) => throw new NotSupportedException();
		public Task<JourneyResult> CancelAsync(string journeyId, CancellationToken ct) => throw new NotSupportedException();
		public Task StopAsync() => Task.CompletedTask;

		public EpicGames.Core.DirectoryReference GetJourneyDirectory(string journeyId) => throw new NotSupportedException();
		public EpicGames.Core.DirectoryReference GetJourneysRootDirectory() => throw new NotSupportedException();
		public Task RefreshHistoryAsync(CancellationToken ct) => Task.CompletedTask;
		public Journey? LoadPastJourney(string journeyId) => null;
		public void SaveFavorites(IEnumerable<string> identifiers) { }
		public Task<IReadOnlyList<CachedTool>> ListCachedToolsAsync(CancellationToken ct) => Task.FromResult<IReadOnlyList<CachedTool>>(Array.Empty<CachedTool>());
		public Task DeleteCachedToolAsync(string toolId, string deploymentId, CancellationToken ct) => Task.CompletedTask;

		public async IAsyncEnumerable<CatalogEntry> GetCatalogAsync([EnumeratorCancellation] CancellationToken ct)
		{
			await Task.CompletedTask;
			yield break;
		}

		public Task<HydratedCard?> HydrateAsync(string identifier, CancellationToken ct) => Task.FromResult<HydratedCard?>(null);
		public Task<byte[]?> FetchImageAsync(PackageRef imageRef, CancellationToken ct) => Task.FromResult<byte[]?>(null);
		public Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct) => throw new PackageNotFoundException(identifier);
		public CatalogEntry? IngestFile(string filePath) => null;
		public void RemoveFile(string identifier) { }
		public void RefreshCatalog() { }
		public void Enqueue(Journey journey) { }
		public void Cancel(string journeyId) { }
	}
}
