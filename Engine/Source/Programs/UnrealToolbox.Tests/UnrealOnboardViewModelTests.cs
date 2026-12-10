// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.IO;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using Avalonia.Threading;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the CommunityToolkit source-generated change notification in the Unreal Onboard catalog view-models and in
	/// the deploy leg's form section: setting a source <c>[ObservableProperty]</c> raises
	/// <see cref="System.ComponentModel.INotifyPropertyChanged.PropertyChanged"/> for each
	/// <c>[NotifyPropertyChangedFor]</c> dependent, so the derived bindings still update.
	/// </summary>
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class UnrealOnboardViewModelTests
	{
		[Fact]
		public void Setting_IsFavorite_raises_change_for_FavoriteMenuText()
		{
			CatalogEntryViewModel entry = new CatalogEntryViewModel(
				owner: null!,
				identifier: "sample-pass",
				label: "Sample",
				sourceTag: "file",
				facets: Array.Empty<Facet>(),
				description: "",
				presentation: null,
				detail: null,
				onFavoriteToggled: () => { });

			List<string?> changed = new List<string?>();
			entry.PropertyChanged += (_, e) => changed.Add(e.PropertyName);

			entry.IsFavorite = true;

			Assert.Contains(nameof(CatalogEntryViewModel.FavoriteMenuText), changed);
			Assert.Equal("Remove from favorites", entry.FavoriteMenuText);
		}

		[AvaloniaFact]
		public void Setting_IsLoading_raises_change_for_its_dependents()
		{
			CatalogViewModel vm = new CatalogViewModel(null!, new NullUnrealOnboardCoordinator());

			List<string?> changed = new List<string?>();
			vm.PropertyChanged += (_, e) => changed.Add(e.PropertyName);

			vm.IsLoading = true;

			Assert.Contains(nameof(CatalogViewModel.ShowCatalogSkeleton), changed);
			Assert.Contains(nameof(CatalogViewModel.IsEmptyCatalog), changed);
			Assert.Contains(nameof(CatalogViewModel.ShowDiscoverNoMatches), changed);
			Assert.Contains(nameof(CatalogViewModel.ShowBrowseNoMatches), changed);
			Assert.True(vm.ShowCatalogSkeleton);
		}

		[Fact]
		public void Setting_IsLoadingWorkspaces_raises_change_for_its_dependents()
		{
			DeployLegViewModel leg = BuildDeployLeg(new StaticP4WorkspaceProvider());

			List<string?> changed = new List<string?>();
			leg.PropertyChanged += (_, e) => changed.Add(e.PropertyName);

			leg.IsLoadingWorkspaces = true;

			Assert.Contains(nameof(DeployLegViewModel.ShowWorkspaceSkeleton), changed);
			Assert.Contains(nameof(DeployLegViewModel.ShowNoWorkspaces), changed);
			Assert.True(leg.ShowWorkspaceSkeleton);
		}

		// Guards the PRESERVED collection-driven trigger: after the catalog is populated (IsLoading back to false),
		// re-deriving the collections via RefilterBrowse (ClearFilters) and RefilterDiscover (a favorite toggle) must
		// raise the collection-driven dependents. Subscribing only after the load isolates these from the loading-flag
		// [NotifyPropertyChangedFor] path, so dropping the manual raises in RefilterDiscover/RefilterBrowse is caught.
		[AvaloniaFact]
		public async Task Populating_catalog_raises_collection_driven_dependents_without_the_loading_flag()
		{
			FakeCatalogCoordinator coordinator = new FakeCatalogCoordinator(
				new CatalogEntry(
					Identifier: "sample-pass",
					Label: "Sample",
					Ref: new PackageRef("file", "sample.json"),
					Facets: Array.Empty<Facet>(),
					Description: "",
					IsFeatured: true,
					Presentation: null,
					Detail: null));
			CatalogViewModel vm = new CatalogViewModel(null!, coordinator);

			await vm.LoadAsync(CancellationToken.None);
			Assert.False(vm.IsLoading);
			Assert.False(vm.IsEmptyCatalog);

			List<string?> changed = new List<string?>();
			vm.PropertyChanged += (_, e) => changed.Add(e.PropertyName);

			vm.ClearFilters();          // RefilterBrowse
			Assert.Single(vm.All).ToggleFavorite(); // OnFavoriteChanged -> RefilterDiscover

			Assert.False(vm.IsLoading);
			Assert.Contains(nameof(CatalogViewModel.IsEmptyCatalog), changed);
			Assert.Contains(nameof(CatalogViewModel.ShowBrowseNoMatches), changed);
			Assert.Contains(nameof(CatalogViewModel.ShowDiscoverNoMatches), changed);
		}

		// Selecting the Workspace tab lazily loads the workspace list off the injected provider seam (no live Perforce).
		// Guards the collection-driven notification path in LoadWorkspacesAsync: once a workspace lands and the load
		// settles (IsLoadingWorkspaces back to false), HasWorkspaces and ShowNoWorkspaces must have been raised, and
		// ShowNoWorkspaces resolves to false. HasWorkspaces is raised only from the collection path, so its presence
		// isolates that path from the loading-flag [NotifyPropertyChangedFor]. The load completing is awaited via the
		// IsLoadingWorkspaces-to-false transition, so the assert is deterministic without a timing sleep.
		[AvaloniaFact]
		public async Task Loading_workspaces_raises_collection_driven_dependents()
		{
			StaticP4WorkspaceProvider provider = new StaticP4WorkspaceProvider(
				new P4Workspace("ws-1", @"D:\ws-1", "//depot/main"));
			DeployLegViewModel leg = BuildDeployLeg(provider);

			ConcurrentBag<string?> changed = new ConcurrentBag<string?>();
			TaskCompletionSource loaded = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			leg.PropertyChanged += (_, e) =>
			{
				changed.Add(e.PropertyName);
				if (e.PropertyName == nameof(DeployLegViewModel.IsLoadingWorkspaces) && !leg.IsLoadingWorkspaces)
				{
					Dispatcher.UIThread.Post(() => loaded.TrySetResult());
				}
			};

			leg.WorkspaceTabIndex = 1; // 1 = Workspace tab; kicks off the lazy load.
			await loaded.Task.WaitAsync(TimeSpan.FromSeconds(30));

			Assert.False(leg.IsLoadingWorkspaces);
			Assert.True(leg.HasWorkspaces);
			Assert.Contains(nameof(DeployLegViewModel.HasWorkspaces), changed);
			Assert.Contains(nameof(DeployLegViewModel.ShowNoWorkspaces), changed);
			Assert.False(leg.ShowNoWorkspaces);
		}

		// The deploy leg's form half, with nothing set: the notification paths under test are the section's own, so the
		// execution-side collaborators are never reached.
		static DeployLegViewModel BuildDeployLeg(IP4WorkspaceProvider workspaceProvider)
			=> new DeployLegViewModel(
				workspaceProvider,
				new JsonConfig<UnrealOnboardSettings>(new FileReference(Path.Combine(Path.GetTempPath(), $"uc-vm-{Guid.NewGuid():N}.json"))),
				new UnsetPerforceEnvironment(),
				NullLogger<DeployLegViewModel>.Instance);

		/// <summary>A Perforce environment with nothing set — the connection fields start null.</summary>
		sealed class UnsetPerforceEnvironment : IPerforceEnvironment
		{
			public string? GetValue(string name) => null;
			public IReadOnlyDictionary<string, string> GetAllVariables() => ReadOnlyDictionary<string, string>.Empty;
		}

	}

	/// <summary>Workspace-provider fake yielding a fixed, already-complete list — exercises the deploy-leg collection
	/// path with no live Perforce.</summary>
	sealed class StaticP4WorkspaceProvider : IP4WorkspaceProvider
	{
		readonly IReadOnlyList<P4Workspace> _workspaces;

		public StaticP4WorkspaceProvider(params P4Workspace[] workspaces) => _workspaces = workspaces;

		public Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceValidation(null));


		public Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct) => Task.FromResult(new P4WorkspaceList(_workspaces, port, user));
	}

	/// <summary>Coordinator fake whose catalog yields a fixed set of entries; every other surface mirrors the inert
	/// <see cref="NullUnrealOnboardCoordinator"/>. Drives <see cref="CatalogViewModel.LoadAsync"/>'s populate path.</summary>
	sealed class FakeCatalogCoordinator : IUnrealOnboardCoordinator
	{
		readonly IReadOnlyList<CatalogEntry> _entries;

		public FakeCatalogCoordinator(params CatalogEntry[] entries) => _entries = entries;

		public IReadOnlyList<Journey> Active => Array.Empty<Journey>();
		public event Action<Journey>? StateChanged { add { } remove { } }
		public event Action? CatalogChanged { add { } remove { } }
		public event Action<Journey>? JourneyAdded { add { } remove { } }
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

		public IReadOnlyList<JourneySummary> History => Array.Empty<JourneySummary>();
		public event Action? HistoryChanged { add { } remove { } }
		public Task RefreshHistoryAsync(CancellationToken ct) => Task.CompletedTask;
		public Journey? LoadPastJourney(string journeyId) => null;

		public IReadOnlyCollection<string> Favorites => Array.Empty<string>();
		public void SaveFavorites(IEnumerable<string> identifiers) { }
		public bool DiscoverFeaturedExpanded { get; set; } = true;
		public bool DiscoverFavoritesExpanded { get; set; } = true;

		public string DeployToolId { get; set; } = "deploy-tool-windows";
		public string? DeployToolPinnedDeploymentId { get; set; }
		public Task<IReadOnlyList<CachedTool>> ListCachedToolsAsync(CancellationToken ct) => Task.FromResult<IReadOnlyList<CachedTool>>(Array.Empty<CachedTool>());
		public Task DeleteCachedToolAsync(string toolId, string deploymentId, CancellationToken ct) => Task.CompletedTask;

		public async IAsyncEnumerable<CatalogEntry> GetCatalogAsync([EnumeratorCancellation] CancellationToken ct)
		{
			foreach (CatalogEntry entry in _entries)
			{
				yield return entry;
			}
			await Task.CompletedTask;
		}

		public Task<HydratedCard?> HydrateAsync(string identifier, CancellationToken ct) => Task.FromResult<HydratedCard?>(null);
		public Task<byte[]?> FetchImageAsync(PackageRef imageRef, CancellationToken ct) => Task.FromResult<byte[]?>(null);
		public Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct) => throw new PackageNotFoundException(identifier);
		public CatalogEntry? IngestFile(string filePath) => null;
		public IReadOnlyList<CatalogEntry> AddedFilePasses => Array.Empty<CatalogEntry>();
		public void RemoveFile(string identifier) { }
		public void RefreshCatalog() { }

		public void Enqueue(Journey journey) { }
		public void Cancel(string journeyId) { }
	}
}
