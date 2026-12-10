// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.ObjectModel;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>Browse-tab presentation: a card grid, or a rich-row list.</summary>
enum CatalogViewMode { Grid, List }

/// <summary>
/// View-model for the catalog surface — a <b>store</b> of travel packages aggregated across all provider
/// sources, organised as a storefront. Two tabs:
/// <list type="bullet">
/// <item><b>Discover</b> — curated <i>Featured</i> and <i>Favorites</i> carousels (search only).</item>
/// <item><b>Browse all</b> — every package in a grid with an opt-in facet sidebar.</item>
/// </list>
/// Facets are generic: one filter group per <see cref="Facet.Category"/> present in the catalog (a
/// catalog-derived <i>Source</i> group plus whatever categories providers contribute). The view-model knows no
/// specific category — a source-control stream is just one facet a provider supplies. Search is global; facets narrow
/// Browse only.
/// </summary>
partial class CatalogViewModel : ObservableObject, IDisposable
{
	readonly UnrealOnboardViewModel _owner;
	readonly IUnrealOnboardCoordinator _coordinator;
	readonly ILogger<CatalogViewModel>? _logger;
	readonly Action _onCatalogChanged;
	readonly DispatcherTimer _searchDebounce;
	readonly List<CatalogEntryViewModel> _all = new List<CatalogEntryViewModel>();
	int _loadGeneration;
	volatile bool _disposed;

	// Caps concurrent card hydrations so scrolling a large catalog does not hammer the transport (D-PCM-7). Shared
	// across every card; a card queues here before fetching and releases when done.
#pragma warning disable CA2213 // In-flight card work may still release this handle-free gate after view-model teardown.
	readonly SemaphoreSlim _hydrationGate = new SemaphoreSlim(3);
#pragma warning restore CA2213

	// Caps concurrent hero-image loads independently of hydration, so art fetches and detail fetches don't starve each
	// other. Shared across every card; a card queues here before fetching its image and releases when done.
#pragma warning disable CA2213 // In-flight card work may still release this handle-free gate after view-model teardown.
	readonly SemaphoreSlim _imageGate = new SemaphoreSlim(3);
#pragma warning restore CA2213

	// Favorite is user state, not source data — loaded from the plugin's persisted state and saved on change.
	readonly HashSet<string> _favorites = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

	bool _suspend;

	// The catalog-derived facet category for a package's source; other categories come from provider facets.
	const string SourceCategory = "Source";

	// Discover tab — curated carousels (search only).
	public ObservableCollection<CatalogEntryViewModel> Featured { get; } = new ObservableCollection<CatalogEntryViewModel>();
	public ObservableCollection<CatalogEntryViewModel> Favorites { get; } = new ObservableCollection<CatalogEntryViewModel>();

	// Discover tab — one carousel per catalog source (the File source first, then each P4 catalog), search-filtered.
	public ObservableCollection<CatalogGroupViewModel> CatalogGroups { get; } = new ObservableCollection<CatalogGroupViewModel>();

	// Browse tab — the full grid (search + facets + sort).
	public ObservableCollection<CatalogEntryViewModel> All { get; } = new ObservableCollection<CatalogEntryViewModel>();

	// Browse facets — one group per category present. Multi-select within a group = OR; across groups = AND.
	public ObservableCollection<FacetGroupViewModel> FacetGroups { get; } = new ObservableCollection<FacetGroupViewModel>();

	public IReadOnlyList<string> SortOptions { get; } = new[] { "Featured first", "Identifier (A–Z)", "Identifier (Z–A)" };

	[ObservableProperty] int _catalogTabIndex;
	[ObservableProperty] string _searchText = "";
	[ObservableProperty] int _sortIndex;

	// True while a catalog fetch is in flight. Drives the loading skeleton and suppresses the empty/no-match copy
	// so it can't flash before the cards arrive.
	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(ShowCatalogSkeleton))]
	[NotifyPropertyChangedFor(nameof(IsEmptyCatalog))]
	[NotifyPropertyChangedFor(nameof(ShowDiscoverNoMatches))]
	[NotifyPropertyChangedFor(nameof(ShowBrowseNoMatches))]
	bool _isLoading;

	// Placeholder slots the skeleton card panels repeat over — a fixed set of dummy items, no real data.
	public IReadOnlyList<int> SkeletonSlots { get; } = Enumerable.Repeat(0, 8).ToList();

	public bool ShowCatalogSkeleton => IsLoading;

	// Discover accordion collapse state — initialised from, and persisted back to, the plugin's state store.
	[ObservableProperty] bool _featuredExpanded = true;
	[ObservableProperty] bool _favoritesExpanded = true;

	// The shared list-detail selection is set by any surface and cleared when the entry leaves the visible set.
	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(HasSelection))]
	[NotifyPropertyChangedFor(nameof(DetailColumnWidth))]
	[NotifyPropertyChangedFor(nameof(DetailColumnMinWidth))]
	CatalogEntryViewModel? _selectedEntry;

	public bool HasSelection => SelectedEntry is not null;

	// The detail column width: 0 (collapsed) when nothing is selected, else the last user-resized width.
	// Two-way bound to the Grid column so the GridSplitter persists the resized width back here.
	GridLength _detailWidth = new GridLength(360);
	public GridLength DetailColumnWidth
	{
		get => HasSelection ? _detailWidth : new GridLength(0);
		set
		{
			if (value.IsAbsolute && value.Value > 0)
			{
				_detailWidth = value;
			}
		}
	}

	// Min width is 0 while collapsed (so the column truly disappears) and a sensible floor while shown.
	public double DetailColumnMinWidth => HasSelection ? 280 : 0;

	// Browse view mode — a card grid or a rich-row list; both share the sorted All collection.
	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(IsGridView))]
	[NotifyPropertyChangedFor(nameof(IsListView))]
	CatalogViewMode _viewMode;

	public bool IsGridView => ViewMode == CatalogViewMode.Grid;
	public bool IsListView => ViewMode == CatalogViewMode.List;

	public void ShowGrid() => ViewMode = CatalogViewMode.Grid;
	public void ShowList() => ViewMode = CatalogViewMode.List;

	public CatalogViewModel(UnrealOnboardViewModel owner, IUnrealOnboardCoordinator coordinator, ILogger<CatalogViewModel>? logger = null)
	{
		_owner = owner;
		_coordinator = coordinator;
		_logger = logger;
		foreach (string identifier in _coordinator.Favorites)
		{
			_favorites.Add(identifier);
		}
		_featuredExpanded = _coordinator.DiscoverFeaturedExpanded;
		_favoritesExpanded = _coordinator.DiscoverFavoritesExpanded;
		_onCatalogChanged = () => Dispatcher.UIThread.Post(() => _ = LoadAsync(CancellationToken.None));
		_coordinator.CatalogChanged += _onCatalogChanged;

		// Debounce search so typing doesn't rebuild the card lists on every keystroke.
		_searchDebounce = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(250) };
		_searchDebounce.Tick += (_, _) =>
		{
			_searchDebounce.Stop();
			Refilter();
		};
	}

	public void Dispose()
	{
		_disposed = true;
		Interlocked.Increment(ref _loadGeneration);
		_searchDebounce.Stop();
		_coordinator.CatalogChanged -= _onCatalogChanged;
		// The throttle semaphores are intentionally not disposed: they allocate no wait handle (AvailableWaitHandle is
		// never used), so nothing needs releasing, and disposing would race an in-flight fetch's Release() at teardown.
	}

	// Empty/no-match copy is suppressed while loading so it can't flash over the skeleton before cards arrive.
	public bool IsEmptyCatalog => !IsLoading && _all.Count == 0;

	// Discover
	public bool HasFeatured => Featured.Count > 0;
	public bool HasFavorites => Favorites.Count > 0;
	public bool DiscoverHasContent => HasFeatured || HasFavorites || CatalogGroups.Count > 0;
	public bool ShowDiscoverNoMatches => !IsLoading && !IsEmptyCatalog && !DiscoverHasContent;

	// Browse
	public bool HasAll => All.Count > 0;
	public int MatchCount => All.Count;
	public string ResultSummary => $"{MatchCount} boarding pass{(MatchCount == 1 ? "" : "es")}";
	public bool ShowBrowseNoMatches => !IsLoading && !IsEmptyCatalog && !HasAll;
	public bool HasActiveFilters => FacetGroups.Any(g => g.Options.Any(o => o.IsChecked));

	/// <summary>Fetches the catalog from the coordinator (aggregated across the sources) and shows it.</summary>
	public async Task LoadAsync(CancellationToken ct)
	{
		int generation = Interlocked.Increment(ref _loadGeneration);
		// Hold the skeleton for a short floor so a fast/warm load doesn't flicker it on and off.
		long started = Environment.TickCount64;
		try
		{
			await Dispatcher.UIThread.InvokeAsync(() =>
			{
				if (IsCurrentLoad(generation))
				{
					IsLoading = true;
				}
			});
			if (!IsCurrentLoad(generation))
			{
				return;
			}

			List<CatalogEntryViewModel> fetched = new List<CatalogEntryViewModel>();
			await foreach (CatalogEntry entry in _coordinator.GetCatalogAsync(ct).WithCancellation(ct))
			{
				fetched.Add(new CatalogEntryViewModel(_owner, entry.Identifier, entry.Label, entry.Ref.Scheme, entry.Facets,
					entry.Description, entry.Presentation, entry.Detail, OnFavoriteChanged, HydrateCardAsync, entry.IsFeatured, _favorites.Contains(entry.Identifier),
					entry.Image, (imageRef, ct) => WrapWithGateAsync(_imageGate, () => _coordinator.FetchImageAsync(imageRef, ct), ct)));
			}
			await Dispatcher.UIThread.InvokeAsync(() =>
			{
				if (IsCurrentLoad(generation))
				{
					Apply(fetched);
				}
			});

			long remaining = 400 - (Environment.TickCount64 - started);
			if (remaining > 0)
			{
				await Task.Delay((int)remaining, ct);
			}
		}
		catch (OperationCanceledException) when (ct.IsCancellationRequested)
		{
			throw;
		}
		catch (Exception ex)
		{
			_logger?.LogWarning(ex, "Failed to load the Unreal Onboard catalog.");
		}
		finally
		{
			await Dispatcher.UIThread.InvokeAsync(() =>
			{
				if (IsCurrentLoad(generation))
				{
					IsLoading = false;
				}
			});
		}
	}

	bool IsCurrentLoad(int generation) => !_disposed && generation == Volatile.Read(ref _loadGeneration);

	// Runs one card's hydration through the shared throttle (D-PCM-7): fetch its type-specific presentation/detail and
	// apply it on the UI thread. On cancellation (scrolled off / catalog reloaded) or any failure the card is left in
	// its generic form with no user-facing error (D-A-1b). The coordinator caches per id, so a re-shown card re-runs
	// this without issuing a new fetch.
	async Task HydrateCardAsync(CatalogEntryViewModel card, CancellationToken ct)
	{
		try
		{
			await _hydrationGate.WaitAsync(ct);
		}
		catch (OperationCanceledException)
		{
			return;
		}
		try
		{
			HydratedCard? result = await _coordinator.HydrateAsync(card.Identifier, ct);
			if (result != null && !ct.IsCancellationRequested)
			{
				await Dispatcher.UIThread.InvokeAsync(() => card.ApplyHydration(result.Presentation, result.Detail));
			}
		}
		catch (OperationCanceledException)
		{
		}
		finally
		{
			_hydrationGate.Release();
		}
	}

	// Runs a fetch through a shared throttle so scrolling a large catalog does not hammer the transport, releasing the
	// slot once the fetch completes or faults. The fetch closes over the card's token, so a cancelled card stops at the
	// transport once its slot is acquired.
	static async Task<byte[]?> WrapWithGateAsync(SemaphoreSlim gate, Func<Task<byte[]?>> fetch, CancellationToken ct)
	{
		// Honor the card's token while queued so a card scrolled off before acquiring a slot leaves the queue at once
		// (matches the hydration gate). If it throws here no slot was taken, so nothing is released.
		await gate.WaitAsync(ct);
		try
		{
			return await fetch();
		}
		finally
		{
			gate.Release();
		}
	}

	void Apply(IReadOnlyList<CatalogEntryViewModel> fetched)
	{
		string? selectedIdentifier = SelectedEntry?.Identifier;
		// Cancel any in-flight hydrate/image load on the cards being replaced, so a reload doesn't leave orphaned fetches
		// competing for the shared throttles. Their decoded bitmaps are finalizer-reclaimed once unreferenced.
		foreach (CatalogEntryViewModel old in _all)
		{
			old.OnHidden();
		}
		_all.Clear();
		_all.AddRange(fetched);
		_suspend = true;
		try
		{
			BuildFacets();
		}
		finally
		{
			_suspend = false;
		}
		SelectedEntry = selectedIdentifier == null
			? null
			: _all.FirstOrDefault(entry => string.Equals(entry.Identifier, selectedIdentifier, StringComparison.OrdinalIgnoreCase));
		Refilter();
	}

	// Builds the facet groups generically: a catalog-derived Source group, then one group per facet category the
	// providers contribute. Selections are preserved across a rebuild (e.g. after a file drop).
	void BuildFacets()
	{
		HashSet<(string Category, string Value)> selected = FacetGroups
			.SelectMany(g => g.Options.Where(o => o.IsChecked).Select(o => (g.Category, o.Value)))
			.ToHashSet();

		FacetGroups.Clear();

		AddGroup(SourceCategory, _all
			.GroupBy(e => e.SourceTag)
			.Select(g => (Value: g.Key, Label: SourceLabel(g.Key), Count: g.Count())), selected);

		foreach (IGrouping<string, Facet> category in _all
			.SelectMany(e => e.Facets)
			.GroupBy(f => f.Category, StringComparer.OrdinalIgnoreCase)
			.OrderBy(g => g.Key, StringComparer.OrdinalIgnoreCase))
		{
			AddGroup(category.Key, category
				.GroupBy(f => f.Value)
				.Select(g => (Value: g.Key, Label: g.First().DisplayLabel, Count: g.Count()))
				.OrderBy(x => x.Label, StringComparer.OrdinalIgnoreCase), selected);
		}
	}

	void AddGroup(string category, IEnumerable<(string Value, string Label, int Count)> options, HashSet<(string, string)> selected)
	{
		FacetGroupViewModel group = new FacetGroupViewModel(category);
		foreach ((string value, string label, int count) in options)
		{
			group.Options.Add(new FilterOptionViewModel(label, value, count, OnFacetChanged)
			{
				IsChecked = selected.Contains((category, value)),
			});
		}
		if (group.Options.Count > 0)
		{
			FacetGroups.Add(group);
		}
	}

	// Search is global → both tabs refresh. Sort/facets are Browse-only.
	partial void OnSearchTextChanged(string value)
	{
		_searchDebounce.Stop();
		_searchDebounce.Start();
	}
	partial void OnSortIndexChanged(int value) => RefilterBrowse();
	void OnFacetChanged() => RefilterBrowse();
	partial void OnViewModeChanged(CatalogViewMode value) => RefilterBrowse();

	partial void OnFeaturedExpandedChanged(bool value) => _coordinator.DiscoverFeaturedExpanded = value;

	partial void OnFavoritesExpandedChanged(bool value) => _coordinator.DiscoverFavoritesExpanded = value;

	// A favorite toggle changes the Discover Favorites carousel; the Browse grid membership is unaffected.
	void OnFavoriteChanged()
	{
		foreach (CatalogEntryViewModel entry in _all)
		{
			if (entry.IsFavorite)
			{
				_favorites.Add(entry.Identifier);
			}
			else
			{
				_favorites.Remove(entry.Identifier);
			}
		}
		_coordinator.SaveFavorites(_favorites);
		RefilterDiscover();
	}

	public void ClearFilters()
	{
		_suspend = true;
		foreach (FacetGroupViewModel group in FacetGroups)
		{
			foreach (FilterOptionViewModel option in group.Options)
			{
				option.IsChecked = false;
			}
		}
		SortIndex = 0;
		_suspend = false;
		RefilterBrowse();
	}

	void Refilter()
	{
		RefilterDiscover();
		RefilterBrowse();
	}

	// Clears the shared selection when the selected entry is no longer in any visible collection (filtered/searched
	// out, or removed). Checks all three collections, so it is safe to call after any single refilter.
	void ClearSelectionIfHidden()
	{
		CatalogEntryViewModel? selected = SelectedEntry;
		if (selected != null && !Featured.Contains(selected) && !Favorites.Contains(selected) && !All.Contains(selected)
			&& !CatalogGroups.Any(g => g.Items.Contains(selected)))
		{
			SelectedEntry = null;
		}
	}

	void RefilterDiscover()
	{
		if (_suspend)
		{
			return;
		}

		string query = (SearchText ?? "").Trim();
		Replace(Featured, _all.Where(e => e.IsFeatured && MatchesSearch(e, query)).OrderBy(e => e.Identifier, StringComparer.OrdinalIgnoreCase));
		Replace(Favorites, _all.Where(e => e.IsFavorite && MatchesSearch(e, query)).OrderBy(e => e.Identifier, StringComparer.OrdinalIgnoreCase));
		RebuildCatalogGroups(query);

		OnPropertyChanged(nameof(HasFeatured));
		OnPropertyChanged(nameof(HasFavorites));
		OnPropertyChanged(nameof(DiscoverHasContent));
		OnPropertyChanged(nameof(ShowDiscoverNoMatches));
		OnPropertyChanged(nameof(IsEmptyCatalog));
		ClearSelectionIfHidden();
	}

	// Rebuilds the per-catalog-source Discover groups: the File source first, then each P4 catalog, each carrying the
	// search-matching passes it contributes. Empty groups are dropped; expand state is preserved across rebuilds by title.
	void RebuildCatalogGroups(string query)
	{
		Dictionary<string, bool> expanded = CatalogGroups.ToDictionary(g => g.Title, g => g.IsExpanded, StringComparer.OrdinalIgnoreCase);

		List<IGrouping<string, CatalogEntryViewModel>> groups = _all
			.Where(e => MatchesSearch(e, query))
			.GroupBy(CatalogGroupTitle, StringComparer.OrdinalIgnoreCase)
			.OrderBy(g => string.Equals(g.First().SourceTag, "file", StringComparison.OrdinalIgnoreCase) ? 0 : 1)
			.ThenBy(g => g.Key, StringComparer.OrdinalIgnoreCase)
			.ToList();

		CatalogGroups.Clear();
		foreach (IGrouping<string, CatalogEntryViewModel> group in groups)
		{
			CatalogGroupViewModel vm = new CatalogGroupViewModel(group.Key)
			{
				IsExpanded = !expanded.TryGetValue(group.Key, out bool wasExpanded) || wasExpanded,
			};
			foreach (CatalogEntryViewModel entry in group.OrderByDescending(e => e.IsFeatured).ThenBy(e => e.Identifier, StringComparer.OrdinalIgnoreCase))
			{
				vm.Items.Add(entry);
			}
			CatalogGroups.Add(vm);
		}
	}

	// The Discover group an entry belongs to: its P4 catalog (the source-injected Catalog facet) or, lacking one, its
	// source label (the File source). Every pass carries exactly one, so the groups partition the catalog.
	static string CatalogGroupTitle(CatalogEntryViewModel entry)
	{
		Facet? catalog = entry.Facets.FirstOrDefault(f => string.Equals(f.Category, "Catalog", StringComparison.OrdinalIgnoreCase));
		return catalog != null ? catalog.DisplayLabel : SourceLabel(entry.SourceTag);
	}

	void RefilterBrowse()
	{
		if (_suspend)
		{
			return;
		}

		// Selected values per category (only groups with a selection participate; OR within, AND across).
		Dictionary<string, HashSet<string>> selected = FacetGroups
			.Where(g => g.Options.Any(o => o.IsChecked))
			.ToDictionary(
				g => g.Category,
				g => g.Options.Where(o => o.IsChecked).Select(o => o.Value).ToHashSet(StringComparer.OrdinalIgnoreCase),
				StringComparer.OrdinalIgnoreCase);
		string query = (SearchText ?? "").Trim();

		bool Matches(CatalogEntryViewModel e)
		{
			foreach ((string category, HashSet<string> values) in selected)
			{
				bool inGroup = string.Equals(category, SourceCategory, StringComparison.OrdinalIgnoreCase)
					? values.Contains(e.SourceTag)
					: e.Facets.Any(f => string.Equals(f.Category, category, StringComparison.OrdinalIgnoreCase) && values.Contains(f.Value));
				if (!inGroup)
				{
					return false;
				}
			}
			return MatchesSearch(e, query);
		}

		Replace(All, Sort(_all.Where(Matches)));

		OnPropertyChanged(nameof(HasAll));
		OnPropertyChanged(nameof(MatchCount));
		OnPropertyChanged(nameof(ResultSummary));
		OnPropertyChanged(nameof(ShowBrowseNoMatches));
		OnPropertyChanged(nameof(IsEmptyCatalog));
		OnPropertyChanged(nameof(HasActiveFilters));
		ClearSelectionIfHidden();
	}

	internal static bool MatchesSearch(CatalogEntryViewModel e, string query)
	{
		if (query.Length == 0)
		{
			return true;
		}
		return e.Identifier.Contains(query, StringComparison.OrdinalIgnoreCase)
			|| e.Label.Contains(query, StringComparison.OrdinalIgnoreCase)
			|| e.Description.Contains(query, StringComparison.OrdinalIgnoreCase)
			|| e.Facets.Any(f => f.Value.Contains(query, StringComparison.OrdinalIgnoreCase)
				|| f.DisplayLabel.Contains(query, StringComparison.OrdinalIgnoreCase));
	}

	IEnumerable<CatalogEntryViewModel> Sort(IEnumerable<CatalogEntryViewModel> source) =>
		SortIndex switch
		{
			1 => source.OrderBy(e => e.Identifier, StringComparer.OrdinalIgnoreCase),
			2 => source.OrderByDescending(e => e.Identifier, StringComparer.OrdinalIgnoreCase),
			_ => source.OrderByDescending(e => e.IsFeatured).ThenBy(e => e.Identifier, StringComparer.OrdinalIgnoreCase),
		};

	static void Replace(ObservableCollection<CatalogEntryViewModel> target, IEnumerable<CatalogEntryViewModel> items)
	{
		target.Clear();
		foreach (CatalogEntryViewModel item in items)
		{
			target.Add(item);
		}
	}

	// Display label for a source scheme (a catalog-level concept — the catalog aggregates sources). Title-cased
	// generically; the catalog names no specific provider.
	static string SourceLabel(string source) => source.Length == 0 ? source : char.ToUpperInvariant(source[0]) + source.Substring(1);
}

/// <summary>A Discover section for one catalog source — the File source or a P4 catalog — with its cards.</summary>
partial class CatalogGroupViewModel : ObservableObject
{
	public string Title { get; }
	public ObservableCollection<CatalogEntryViewModel> Items { get; } = new ObservableCollection<CatalogEntryViewModel>();

	[ObservableProperty]
	bool _isExpanded = true;

	public CatalogGroupViewModel(string title) => Title = title;
}

/// <summary>A facet sidebar group — a category (e.g. "Source", "Tags") and its selectable values.</summary>
sealed class FacetGroupViewModel
{
	public string Category { get; }
	public ObservableCollection<FilterOptionViewModel> Options { get; } = new ObservableCollection<FilterOptionViewModel>();

	public FacetGroupViewModel(string category) => Category = category;
}

/// <summary>A single checkbox in a filter facet — label, the value it matches, and how many entries carry it.</summary>
partial class FilterOptionViewModel : ObservableObject
{
	readonly Action _onChanged;

	public string Label { get; }
	public string Value { get; }
	public int Count { get; }

	[ObservableProperty]
	bool _isChecked;

	public FilterOptionViewModel(string label, string value, int count, Action onChanged)
	{
		Label = label;
		Value = value;
		Count = count;
		_onChanged = onChanged;
	}

	public string Display => $"{Label} ({Count})";

	partial void OnIsCheckedChanged(bool value) => _onChanged();
}

/// <summary>
/// Catalog card view-model. <c>Onboard</c> begins onboarding — it opens the flight-plan form for this package;
/// it does not mutate the package. Provider-specific display (e.g. a source-control stream) is carried as generic
/// <see cref="Facets"/>; the card shows tag-category facets as chips.
/// </summary>
#pragma warning disable CA1001 // Each async run disposes its cancellation source when it unwinds.
partial class CatalogEntryViewModel : ObservableObject
#pragma warning restore CA1001
{
	readonly UnrealOnboardViewModel _owner;
	readonly Action _onFavoriteToggled;

	// Fetches this card's type-specific detail on demand (D-PCM-7); null for a card that needs no hydration (e.g. the
	// design-time previewer). The per-card cancellation token is cancelled when the card scrolls off / unloads.
	readonly Func<CatalogEntryViewModel, CancellationToken, Task>? _hydrate;
	CancellationTokenSource? _hydrationCts;
	bool _hydrating;
	bool _hydrationRetry;
	bool _hydrationFailed;

	// Fetches this card's hero-art bytes on demand, parallel to hydration; null when the card carries no image ref or in
	// the design-time previewer. Loaded once, cancelled on scroll-off; a failure/cancel leaves HeroImage null (placeholder).
	readonly PackageRef? _image;
	readonly Func<PackageRef, CancellationToken, Task<byte[]?>>? _fetchImage;
	CancellationTokenSource? _imageCts;
	bool _imageLoading;
	bool _imageRetry;
	bool _imageFailed;

	public string Identifier { get; }
	public string Label { get; }
	public string SourceTag { get; }
	public IReadOnlyList<Facet> Facets { get; }

	/// <summary>
	/// The package type's card-detail model, rendered by type via DataTemplate (e.g. a source-control stream).
	/// Null renders the generic card (no per-type chip); observable so a later hydrate re-renders the card (D-PCM-7).
	/// </summary>
	[ObservableProperty]
	PackagePresentation? _presentation;

	/// <summary>
	/// The package type's detail-pane model, rendered by type via DataTemplate; null when the type has none or is not
	/// yet hydrated. Observable so a later hydrate re-renders the detail pane (D-PCM-7).
	/// </summary>
	[ObservableProperty]
	PackageDetail? _detail;

	public string Description { get; }
	public bool IsFeatured { get; }

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(FavoriteMenuText))]
	bool _isFavorite;

	// Row avatar: initials from the identifier over a stable palette color, plus the small top-left source label. The
	// view maps the index to a UcAvatarPalette{index} brush, so the view-model holds semantic state, not an IBrush.
	public string Initials { get; }
	public int AvatarPaletteIndex { get; }
	public string RowSourceLabel { get; }

	// The muted "catalog - id" line shown above the name in a list row.
	public string RowSubheading => $"{RowSourceLabel} - {Identifier}";
	public bool HasDescription => !string.IsNullOrWhiteSpace(Description);

	public string FavoriteMenuText => IsFavorite ? "Remove from favorites" : "Add to favorites";

	public CatalogEntryViewModel(UnrealOnboardViewModel owner, string identifier, string label, string sourceTag, IReadOnlyList<Facet> facets, string description, PackagePresentation? presentation, PackageDetail? detail, Action onFavoriteToggled, Func<CatalogEntryViewModel, CancellationToken, Task>? hydrate = null, bool isFeatured = false, bool isFavorite = false, PackageRef? image = null, Func<PackageRef, CancellationToken, Task<byte[]?>>? fetchImage = null)
	{
		_owner = owner;
		_onFavoriteToggled = onFavoriteToggled;
		_hydrate = hydrate;
		_image = image;
		_fetchImage = fetchImage;
		Identifier = identifier;
		Label = label;
		SourceTag = sourceTag;
		Facets = facets;
		_presentation = presentation;
		_detail = detail;
		IReadOnlyList<string> tags = facets.Where(f => string.Equals(f.Category, "Tag", StringComparison.OrdinalIgnoreCase)).Select(f => f.Value).ToList();
		VisibleTags = tags.Take(2).ToList();
		_tagCount = tags.Count;
		Description = description;
		IsFeatured = isFeatured;
		_isFavorite = isFavorite;
		PackageAvatar avatar = PackageAvatar.For(identifier);
		Initials = avatar.Initials;
		AvatarPaletteIndex = avatar.PaletteIndex;
		Facet? catalog = facets.FirstOrDefault(f => string.Equals(f.Category, "Catalog", StringComparison.OrdinalIgnoreCase));
		RowSourceLabel = catalog != null ? catalog.DisplayLabel
			: sourceTag.Length == 0 ? sourceTag : char.ToUpperInvariant(sourceTag[0]) + sourceTag.Substring(1);
	}

	readonly int _tagCount;

	// At most two tag chips on the card; the rest collapse into a "+N more" chip.
	public IReadOnlyList<string> VisibleTags { get; }
	public bool HasMoreTags => _tagCount > 2;
	public string MoreTagsLabel => HasMoreTags ? $"+{_tagCount - 2} more" : "";

	/// <summary>
	/// Hero art for the card, loaded lazily when the card is displayed (parallel to hydration). Null shows the
	/// placeholder; observable so a completed load swaps the placeholder for the art.
	/// </summary>
	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(HasHeroImage))]
	IImage? _heroImage;

	/// <summary>True once the hero art has loaded — hides the placeholder glyph so it doesn't draw over the image.</summary>
	public bool HasHeroImage => HeroImage != null;

	partial void OnIsFavoriteChanged(bool value) => _onFavoriteToggled();

	/// <summary>
	/// Called when the card enters the viewport (visible-only lazy hydration, D-PCM-7). Fetches its type-specific
	/// detail once; a card that already has a presentation (a source that builds it at ingest) or one already fetching
	/// is skipped. Idempotent — repeated viewport events are cheap.
	/// </summary>
	public void OnDisplayed()
	{
		StartHydrationIfNeeded();
		StartImageIfNeeded();
	}

	void StartHydrationIfNeeded()
	{
		if (_hydrate == null || Presentation != null || _hydrationFailed)
		{
			return;
		}
		if (_hydrating)
		{
			// Restart only when a cancelled hydrate is still unwinding, not for repeated viewport events during a
			// healthy fetch.
			_hydrationRetry = _hydrationCts?.IsCancellationRequested == true;
			return;
		}
		StartHydration();
	}

	// Loads the hero art once (load-once guard: HeroImage stays set), parallel to hydration and with the same CTS
	// discipline — a re-shown card whose prior load is still unwinding restarts once it completes.
	void StartImageIfNeeded()
	{
		if (_fetchImage == null || _image == null || HeroImage != null || _imageFailed)
		{
			return;
		}
		if (_imageLoading)
		{
			_imageRetry = _imageCts?.IsCancellationRequested == true;
			return;
		}
		StartImageLoad();
	}

	void StartHydration()
	{
		_hydrating = true;
		_hydrationRetry = false;
		_hydrationFailed = false;
		_hydrationCts = new CancellationTokenSource();
		_ = RunHydrationAsync(_hydrationCts.Token);
	}

	async Task RunHydrationAsync(CancellationToken ct)
	{
		try
		{
			await _hydrate!(this, ct);
		}
		finally
		{
			// Complete on the UI thread: OnDisplayed/OnHidden run there, so the lifecycle state stays single-threaded.
			await Dispatcher.UIThread.InvokeAsync(CompleteHydration);
		}
	}

	void CompleteHydration()
	{
		bool cancelled = _hydrationCts?.IsCancellationRequested == true;
		_hydrating = false;
		_hydrationCts?.Dispose();
		_hydrationCts = null;
		if (_hydrationRetry && Presentation == null)
		{
			StartHydration();
		}
		else if (!cancelled && Presentation == null)
		{
			_hydrationFailed = true;
		}
	}

	void StartImageLoad()
	{
		_imageLoading = true;
		_imageRetry = false;
		_imageFailed = false;
		_imageCts = new CancellationTokenSource();
		_ = RunImageLoadAsync(_imageCts.Token);
	}

	async Task RunImageLoadAsync(CancellationToken ct)
	{
		try
		{
			byte[]? bytes = await _fetchImage!(_image!, ct);
			if (bytes != null && !ct.IsCancellationRequested)
			{
				// Decode off the UI thread — a full-size PNG decode is CPU work that must not block scrolling.
				Bitmap bitmap = await Task.Run(() => new Bitmap(new MemoryStream(bytes)), ct);
				await Dispatcher.UIThread.InvokeAsync(() =>
				{
					// The decode is not cooperatively cancellable; if the card was hidden while it ran, drop the (never
					// bound) bitmap rather than paint an off-screen card and hold its native memory.
					if (ct.IsCancellationRequested)
					{
						bitmap.Dispose();
					}
					else
					{
						HeroImage = bitmap;
					}
				});
			}
		}
		catch (OperationCanceledException)
		{
		}
		catch (Exception)
		{
			// A malformed/undecodable payload leaves the placeholder showing; best-effort like hydration.
		}
		finally
		{
			// Complete on the UI thread: OnDisplayed/OnHidden run there, so the lifecycle state stays single-threaded.
			await Dispatcher.UIThread.InvokeAsync(CompleteImageLoad);
		}
	}

	void CompleteImageLoad()
	{
		bool cancelled = _imageCts?.IsCancellationRequested == true;
		_imageLoading = false;
		_imageCts?.Dispose();
		_imageCts = null;
		if (_imageRetry && HeroImage == null)
		{
			StartImageLoad();
		}
		else if (!cancelled && HeroImage == null)
		{
			_imageFailed = true;
		}
	}

	/// <summary>
	/// Called when the card leaves the viewport or is unloaded — cancels an in-flight hydrate and hero-image load so
	/// scrolling a large catalog stops fetching off-screen cards. A completed hydration/image is unaffected; a cancelled
	/// one retries when the card is shown again (the source dedupes the fetch, so re-showing issues no duplicate fetch).
	/// The run methods own disposing the cancelled source when they unwind.
	/// </summary>
	public void OnHidden()
	{
		_hydrationCts?.Cancel();
		_hydrationRetry = false;
		_hydrationFailed = false;
		_imageCts?.Cancel();
		_imageRetry = false;
		_imageFailed = false;
	}

	/// <summary>Applies a completed hydration to the observable card detail. Called on the UI thread.</summary>
	public void ApplyHydration(PackagePresentation? presentation, PackageDetail? detail)
	{
		Presentation = presentation;
		Detail = detail;
	}

	public void Onboard() => _owner.OpenFlightPlan(this);

	public void ToggleFavorite() => IsFavorite = !IsFavorite;
}
