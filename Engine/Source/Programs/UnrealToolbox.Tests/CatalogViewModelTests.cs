// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.Specialized;
using System.IO;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using Avalonia.Threading;
using Microsoft.Extensions.Logging;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>Catalog reloads publish only the latest complete snapshot on the UI thread.</summary>
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class CatalogViewModelTests
	{
		[AvaloniaFact]
		public async Task Overlapping_loads_publish_only_the_latest_snapshot()
		{
			ControlledCatalogCoordinator coordinator = new ControlledCatalogCoordinator();
			PendingCatalogLoad first = coordinator.QueueLoad();
			PendingCatalogLoad second = coordinator.QueueLoad();
			using CatalogViewModel vm = new CatalogViewModel(null!, coordinator);

			Task firstTask = vm.LoadAsync(CancellationToken.None);
			await first.Started.Task;
			Task secondTask = vm.LoadAsync(CancellationToken.None);
			await second.Started.Task;

			second.Complete(Entry("latest"));
			await secondTask;
			first.Complete(Entry("stale"));
			await firstTask;

			Assert.Single(vm.All);
			Assert.Equal("latest", vm.All[0].Identifier);
		}

		[AvaloniaFact]
		public async Task Reload_preserves_visible_selection_by_identifier()
		{
			ControlledCatalogCoordinator coordinator = new ControlledCatalogCoordinator();
			PendingCatalogLoad first = coordinator.QueueLoad();
			PendingCatalogLoad second = coordinator.QueueLoad();
			using CatalogViewModel vm = new CatalogViewModel(null!, coordinator);

			Task firstTask = vm.LoadAsync(CancellationToken.None);
			first.Complete(Entry("selected"));
			await firstTask;
			CatalogEntryViewModel original = vm.All[0];
			vm.SelectedEntry = original;

			Task secondTask = vm.LoadAsync(CancellationToken.None);
			second.Complete(Entry("selected"));
			await secondTask;

			Assert.NotNull(vm.SelectedEntry);
			Assert.Equal("selected", vm.SelectedEntry.Identifier);
			Assert.NotSame(original, vm.SelectedEntry);
		}

		[AvaloniaFact]
		public async Task Background_catalog_change_publishes_on_the_UI_thread()
		{
			ControlledCatalogCoordinator coordinator = new ControlledCatalogCoordinator();
			PendingCatalogLoad load = coordinator.QueueLoad();
			using CatalogViewModel vm = new CatalogViewModel(null!, coordinator);
			TaskCompletionSource<bool> publishedOnUiThread = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			vm.All.CollectionChanged += (_, _) => publishedOnUiThread.TrySetResult(Dispatcher.UIThread.CheckAccess());

			await Task.Run(coordinator.RaiseCatalogChanged);
			await load.Started.Task;
			load.Complete(Entry("background"));

			Assert.True(await publishedOnUiThread.Task.WaitAsync(TimeSpan.FromSeconds(5)));
		}

		[AvaloniaFact]
		public async Task Catalog_failure_is_logged_and_leaves_the_existing_snapshot()
		{
			ControlledCatalogCoordinator coordinator = new ControlledCatalogCoordinator();
			PendingCatalogLoad initial = coordinator.QueueLoad();
			PendingCatalogLoad failed = coordinator.QueueLoad();
			CapturingLogger<CatalogViewModel> logger = new CapturingLogger<CatalogViewModel>();
			using CatalogViewModel vm = new CatalogViewModel(null!, coordinator, logger);

			Task initialTask = vm.LoadAsync(CancellationToken.None);
			initial.Complete(Entry("existing"));
			await initialTask;
			Task failedTask = vm.LoadAsync(CancellationToken.None);
			failed.Fail(new IOException("catalog unavailable"));
			await failedTask;

			Assert.Single(vm.All);
			Assert.Equal("existing", vm.All[0].Identifier);
			Assert.IsType<IOException>(Assert.Single(logger.Exceptions));
		}

		[AvaloniaFact]
		public async Task Toggling_a_visible_favorite_preserves_unavailable_saved_favorites()
		{
			ControlledCatalogCoordinator coordinator = new ControlledCatalogCoordinator
			{
				Favorites = new[] { "unavailable" },
			};
			PendingCatalogLoad load = coordinator.QueueLoad();
			using CatalogViewModel vm = new CatalogViewModel(null!, coordinator);

			Task loadTask = vm.LoadAsync(CancellationToken.None);
			load.Complete(Entry("visible"));
			await loadTask;
			vm.All[0].ToggleFavorite();

			IReadOnlyCollection<string> saved = Assert.IsAssignableFrom<IReadOnlyCollection<string>>(coordinator.SavedFavorites);
			Assert.Equal(2, saved.Count);
			Assert.Contains("unavailable", saved);
			Assert.Contains("visible", saved);
		}

		[AvaloniaFact]
		public async Task Reload_with_a_selected_facet_rebuilds_the_browse_results_once()
		{
			ControlledCatalogCoordinator coordinator = new ControlledCatalogCoordinator();
			PendingCatalogLoad initial = coordinator.QueueLoad();
			PendingCatalogLoad reload = coordinator.QueueLoad();
			using CatalogViewModel vm = new CatalogViewModel(null!, coordinator);
			CatalogEntry[] entries =
			[
				Entry("selected", new Facet("Role", "selected")),
				Entry("hidden", new Facet("Role", "hidden")),
			];

			Task initialTask = vm.LoadAsync(CancellationToken.None);
			initial.Complete(entries);
			await initialTask;
			FacetGroupViewModel role = Assert.Single(vm.FacetGroups, group => group.Category == "Role");
			Assert.Single(role.Options, option => option.Value == "selected").IsChecked = true;
			int browseResets = 0;
			vm.All.CollectionChanged += (_, args) => browseResets += args.Action == NotifyCollectionChangedAction.Reset ? 1 : 0;

			Task reloadTask = vm.LoadAsync(CancellationToken.None);
			reload.Complete(entries);
			await reloadTask;

			Assert.Equal(1, browseResets);
			Assert.Equal("selected", Assert.Single(vm.All).Identifier);
		}

		[AvaloniaFact]
		public void Repeated_display_events_do_not_retry_failed_hydration()
		{
			TaskCompletionSource release = new TaskCompletionSource();
			int calls = 0;
			CatalogEntryViewModel vm = new CatalogEntryViewModel(
				null!, "pass", "Pass", "p4", Array.Empty<Facet>(), "", null, null, () => { },
				async (_, _) =>
				{
					calls++;
					await release.Task;
				});

			vm.OnDisplayed();
			vm.OnDisplayed();
			release.SetResult();
			Dispatcher.UIThread.RunJobs();

			vm.OnDisplayed();
			Assert.Equal(1, calls);
			vm.OnHidden();
			vm.OnDisplayed();

			Assert.Equal(2, calls);
		}

		[AvaloniaFact]
		public void Repeated_display_events_do_not_retry_failed_image_load()
		{
			TaskCompletionSource release = new TaskCompletionSource();
			int calls = 0;
			CatalogEntryViewModel vm = new CatalogEntryViewModel(
				null!, "pass", "Pass", "p4", Array.Empty<Facet>(), "", null, null, () => { },
				image: new PackageRef("p4", "//depot/image.png"),
				fetchImage: async (_, _) =>
				{
					calls++;
					await release.Task;
					return null;
				});

			vm.OnDisplayed();
			vm.OnDisplayed();
			release.SetResult();
			Dispatcher.UIThread.RunJobs();

			vm.OnDisplayed();
			Assert.Equal(1, calls);
			vm.OnHidden();
			vm.OnDisplayed();

			Assert.Equal(2, calls);
		}

		[AvaloniaFact]
		public void Cancelled_hydration_retries_if_redisplayed_before_completion()
		{
			TaskCompletionSource release = new TaskCompletionSource();
			int calls = 0;
			CatalogEntryViewModel vm = new CatalogEntryViewModel(
				null!, "pass", "Pass", "p4", Array.Empty<Facet>(), "", null, null, () => { },
				async (_, _) =>
				{
					if (++calls == 1)
					{
						await release.Task;
					}
				});

			vm.OnDisplayed();
			vm.OnHidden();
			vm.OnDisplayed();
			release.SetResult();
			Dispatcher.UIThread.RunJobs();

			Assert.Equal(2, calls);
		}

		[AvaloniaFact]
		public void Cancelled_image_load_retries_if_redisplayed_before_completion()
		{
			TaskCompletionSource release = new TaskCompletionSource();
			int calls = 0;
			CatalogEntryViewModel vm = new CatalogEntryViewModel(
				null!, "pass", "Pass", "p4", Array.Empty<Facet>(), "", null, null, () => { },
				image: new PackageRef("p4", "//depot/image.png"),
				fetchImage: async (_, _) =>
				{
					if (++calls == 1)
					{
						await release.Task;
					}
					return null;
				});

			vm.OnDisplayed();
			vm.OnHidden();
			vm.OnDisplayed();
			release.SetResult();
			Dispatcher.UIThread.RunJobs();

			Assert.Equal(2, calls);
		}

		[Fact]
		public void Search_matches_the_user_facing_label()
		{
			CatalogEntryViewModel entry = new CatalogEntryViewModel(
				null!, "sample-cine", "Cinematics Trailer", "p4", Array.Empty<Facet>(), "Unrelated description", null, null, () => { });

			Assert.True(CatalogViewModel.MatchesSearch(entry, "cinematics"));
		}

		static CatalogEntry Entry(string identifier, params Facet[] facets) => new CatalogEntry(
			Identifier: identifier,
			Label: identifier,
			Ref: new PackageRef("file", identifier + ".json"),
			Facets: facets,
			Description: "",
			IsFeatured: false,
			Presentation: null,
			Detail: null);
	}

	sealed class PendingCatalogLoad
	{
		readonly TaskCompletionSource<IReadOnlyList<CatalogEntry>> _completion = new TaskCompletionSource<IReadOnlyList<CatalogEntry>>(TaskCreationOptions.RunContinuationsAsynchronously);

		public TaskCompletionSource Started { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

		public Task<IReadOnlyList<CatalogEntry>> Completion => _completion.Task;

		public void Complete(params CatalogEntry[] entries) => _completion.TrySetResult(entries);

		public void Fail(Exception exception) => _completion.TrySetException(exception);
	}

	sealed class ControlledCatalogCoordinator : IUnrealOnboardCoordinator
	{
		readonly Queue<PendingCatalogLoad> _loads = new Queue<PendingCatalogLoad>();

		public IReadOnlyList<Journey> Active => Array.Empty<Journey>();
		public event Action<Journey>? StateChanged { add { } remove { } }
		public event Action? CatalogChanged;
		public event Action<Journey>? JourneyAdded { add { } remove { } }
		public IReadOnlyList<JourneySummary> History => Array.Empty<JourneySummary>();
		public event Action? HistoryChanged { add { } remove { } }
		public IReadOnlyCollection<string> Favorites { get; set; } = Array.Empty<string>();
		public IReadOnlyCollection<string>? SavedFavorites { get; private set; }
		public bool DiscoverFeaturedExpanded { get; set; } = true;
		public bool DiscoverFavoritesExpanded { get; set; } = true;
		public string DeployToolId { get; set; } = "deploy-tool-windows";
		public string? DeployToolPinnedDeploymentId { get; set; }
		public IReadOnlyList<CatalogEntry> AddedFilePasses => Array.Empty<CatalogEntry>();

		public PendingCatalogLoad QueueLoad()
		{
			PendingCatalogLoad load = new PendingCatalogLoad();
			_loads.Enqueue(load);
			return load;
		}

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
		public void SaveFavorites(IEnumerable<string> identifiers) => SavedFavorites = new List<string>(identifiers);
		public Task<IReadOnlyList<CachedTool>> ListCachedToolsAsync(CancellationToken ct) => Task.FromResult<IReadOnlyList<CachedTool>>(Array.Empty<CachedTool>());
		public Task DeleteCachedToolAsync(string toolId, string deploymentId, CancellationToken ct) => Task.CompletedTask;

		public async IAsyncEnumerable<CatalogEntry> GetCatalogAsync([EnumeratorCancellation] CancellationToken ct)
		{
			PendingCatalogLoad load = _loads.Dequeue();
			load.Started.TrySetResult();
			IReadOnlyList<CatalogEntry> entries = await load.Completion.WaitAsync(ct);
			foreach (CatalogEntry entry in entries)
			{
				yield return entry;
			}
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

	sealed class CapturingLogger<T> : ILogger<T>
	{
		public List<Exception> Exceptions { get; } = new List<Exception>();

		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			if (exception != null)
			{
				Exceptions.Add(exception);
			}
		}
	}

}
