// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.ObjectModel;
using System.ComponentModel;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Root view-model for the Unreal Onboard settings page. It consumes the <see cref="IUnrealOnboardCoordinator"/>
/// for all data — the catalog (aggregated across sources) and the journeys (with live output) — rather than
/// holding sample data itself. The design-time previewer uses a no-op <see cref="NullUnrealOnboardCoordinator"/>, so
/// the surfaces render empty. Disposing this releases the child view-models' coordinator subscriptions.
/// </summary>
partial class UnrealOnboardViewModel : ObservableObject, IDisposable
{
	readonly IUnrealOnboardCoordinator _coordinator;
	readonly FlightLauncher? _launcher;

	/// <summary>The selected surface: 0 = Catalog, 1 = Journeys, 2 = Settings. Drives the sidebar selection + the
	/// transitioning content host so switching surfaces animates.</summary>
	[ObservableProperty]
	int _surfaceIndex;

	// The Journeys surface index; opening it scans the on-disk journey history (deferred off startup, D-A-24).
	const int JourneysSurfaceIndex = 1;

	/// <summary>True while a valid (.json) boarding-pass file is dragged over the page — shows the drop overlay.</summary>
	[ObservableProperty]
	bool _isDropTargetActive;

	public CatalogViewModel Catalog { get; }
	public JourneysViewModel Journeys { get; }
	public SettingsPageViewModel Settings { get; }

	/// <summary>The breadcrumb for the active surface — a single leaf for Catalog/Journeys, or the Settings path
	/// (Settings › Category) when drilled. Persistent across pages; labels the current location.</summary>
	public ObservableCollection<BreadcrumbViewModel> Breadcrumbs { get; } = new ObservableCollection<BreadcrumbViewModel>();

	// Design-time / previewer ctor — a no-op coordinator (and no launcher), so the surfaces render empty and the
	// window-opening actions are inert.
	public UnrealOnboardViewModel()
		: this(new NullUnrealOnboardCoordinator())
	{
	}

	public UnrealOnboardViewModel(IUnrealOnboardCoordinator coordinator, FlightLauncher? launcher = null, P4BoardingPassSource? p4Source = null, ILogger<JourneysViewModel>? journeysLogger = null, ILogger<CatalogViewModel>? catalogLogger = null, ILogger<FileSourceSettingsViewModel>? fileSourceLogger = null)
	{
		_coordinator = coordinator;
		_launcher = launcher;
		Catalog = new CatalogViewModel(this, coordinator, catalogLogger);
		Journeys = new JourneysViewModel(this, coordinator, journeysLogger, launcher == null ? null : launcher.RetryJourneyAsync,
			launcher == null ? null : launcher.OpenJourneyLogLocation);
		Settings = new SettingsPageViewModel(coordinator, p4Source, fileSourceLogger);
		if (_launcher != null)
		{
			_launcher.JourneyNavigationRequested += ShowJourney;
		}

		// The breadcrumb follows the active surface and the Settings drill level.
		Journeys.PropertyChanged += OnJourneysChanged;
		Settings.NavigationChanged += RebuildBreadcrumbs;
		RebuildBreadcrumbs();

		_ = Catalog.LoadAsync(CancellationToken.None);
	}

	partial void OnSurfaceIndexChanged(int value)
	{
		NotifyNavigation();
		RebuildBreadcrumbs();
		if (value == JourneysSurfaceIndex)
		{
			// Scan the on-disk journey history when the Journeys surface opens — deferred off startup so launch stays
			// fast (D-A-24). Overlapping scans coalesce in the coordinator; the shimmer shows while it runs.
			_ = Journeys.OnActivatedAsync();
		}
	}

	// Catalog/Journeys are single-leaf pages; Settings shows [Settings] at its root and [Settings(link) › Category]
	// when drilled. The leaf is never a link; an ancestor crumb links back up.
	void RebuildBreadcrumbs()
	{
		Breadcrumbs.Clear();
		switch (SurfaceIndex)
		{
			case 0:
				Breadcrumbs.Add(new BreadcrumbViewModel("Catalog", isFirst: true, null, null));
				break;
			case 1:
				Breadcrumbs.Add(new BreadcrumbViewModel("Journeys", isFirst: true, null, null));
				break;
			default:
				SettingsCategoryViewModel? category = Settings.ActiveCategory;
				Breadcrumbs.Add(new BreadcrumbViewModel("Settings", isFirst: true, category != null ? NavigateToSettingsRootCommand : null, null));
				if (category != null)
				{
					Breadcrumbs.Add(new BreadcrumbViewModel(category.Title, isFirst: false, null, null));
				}
				break;
		}
	}

	/// <summary>The "Settings" breadcrumb link — returns the Settings surface to its category list.</summary>
	[RelayCommand]
	void NavigateToSettingsRoot() => Settings.NavigateToRoot();

	public void Dispose()
	{
		if (_launcher != null)
		{
			_launcher.JourneyNavigationRequested -= ShowJourney;
		}
		Journeys.PropertyChanged -= OnJourneysChanged;
		Settings.NavigationChanged -= RebuildBreadcrumbs;
		Catalog.Dispose();
		Journeys.Dispose();
		Settings.Dispose();
	}

	public bool IsCatalogSelected => SurfaceIndex == 0;
	public bool IsJourneysExpanded => SurfaceIndex == JourneysSurfaceIndex;
	public bool IsJourneysSelected => SurfaceIndex == 1 && Journeys.IsHistoryVisible;
	public bool IsSettingsSelected => SurfaceIndex == 2;

	public JourneyRowViewModel? SidebarSelection
	{
		get => SurfaceIndex == 1 && !Journeys.IsHistoryVisible ? Journeys.SelectedJourney : null;
		set
		{
			if (value != null)
			{
				SurfaceIndex = 1;
				Journeys.SelectJourney(value);
			}
		}
	}

	[RelayCommand]
	void NavigateToCatalog() => SurfaceIndex = 0;

	[RelayCommand]
	void NavigateToJourneys()
	{
		Journeys.IsHistoryVisible = true;
		SurfaceIndex = 1;
	}

	[RelayCommand]
	void NavigateToSettings() => SurfaceIndex = 2;

	void OnJourneysChanged(object? sender, PropertyChangedEventArgs args)
	{
		if (args.PropertyName is nameof(JourneysViewModel.SelectedJourney) or nameof(JourneysViewModel.IsHistoryVisible) or nameof(JourneysViewModel.SidebarItems))
		{
			NotifyNavigation();
		}
	}

	[RelayCommand]
	void SelectSidebarJourney(JourneyRowViewModel row) => SidebarSelection = row;

	void NotifyNavigation()
	{
		OnPropertyChanged(nameof(IsCatalogSelected));
		OnPropertyChanged(nameof(IsJourneysExpanded));
		OnPropertyChanged(nameof(IsJourneysSelected));
		OnPropertyChanged(nameof(IsSettingsSelected));
		OnPropertyChanged(nameof(SidebarSelection));
		foreach (JourneyRowViewModel row in Journeys.Items)
		{
			row.IsNavigationSelected = ReferenceEquals(row, SidebarSelection);
		}
	}

	void ShowJourney(string journeyId)
	{
		SurfaceIndex = JourneysSurfaceIndex;
		if (Journeys.Find(journeyId) is JourneyRowViewModel row)
		{
			Journeys.SelectJourney(row);
		}
	}

	/// <summary>Opens the flight-plan window pre-filled for a catalog entry (via the host-shown launcher).</summary>
	public void OpenFlightPlan(CatalogEntryViewModel entry) => OpenFlightPlan(entry.Identifier);

	/// <summary>Opens the flight-plan window for a package by identifier — the launcher resolves + composes it.</summary>
	public void OpenFlightPlan(string identifier) => _launcher?.OpenFlightPlanAsync(identifier);

	/// <summary>Opens a journey in its own window (via the host-shown launcher) — an independent clone over the same
	/// source (live <see cref="Journey"/> or reconstructed past one), built off the UI thread, so closing the window
	/// never disturbs the list row and a large log read never freezes the click.</summary>
	public void OpenJourneyWindow(JourneyViewModel journey) => _launcher?.OpenJourneyWindowAsync(journey);

	internal void OpenJourneysRootLocation() => _launcher?.OpenJourneysRootLocation();

	/// <summary>
	/// Ingests dropped or picked files as boarding passes — <c>.json</c> only; anything else is ignored. When
	/// <paramref name="openRunFlow"/> is set (a drop), the first ingested pass opens its flight-plan run flow.
	/// </summary>
	public void IngestFiles(IEnumerable<string> paths, bool openRunFlow = false)
	{
		CatalogEntry? firstAdded = null;
		foreach (string path in paths)
		{
			if (path.EndsWith(".json", StringComparison.OrdinalIgnoreCase))
			{
				CatalogEntry? added = _coordinator.IngestFile(path);
				firstAdded ??= added;
			}
		}

		if (openRunFlow && firstAdded != null)
		{
			OpenFlightPlan(firstAdded.Identifier);
		}
	}
}

/// <summary>
/// The Settings surface — a Win11-style drill-down. The landing lists categories (icon + title + description);
/// opening one shows a single page that stacks that category's sections. The breadcrumb (owned by the page host)
/// tracks the level — Settings › Category — so the hierarchy never needs more than two stacked tab rows (the sidebar
/// + the current settings level). Categories and their sections are plain view-models resolved to views by type;
/// adding a section is a DataTemplate + a list entry (REQ-STM-8). The deploy tool's identity setting and the sub-tool
/// cache management both live here, each in its own category.
/// </summary>
partial class SettingsPageViewModel : ObservableObject, IDisposable
{
	readonly IReadOnlyList<object> _sections;

	/// <summary>The categories shown on the landing page.</summary>
	public IReadOnlyList<SettingsCategoryViewModel> Categories { get; }

	/// <summary>The opened category, or null at the landing list. Drives the body swap and the breadcrumb level.</summary>
	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(IsAtRoot))]
	SettingsCategoryViewModel? _activeCategory;

	/// <summary>True at the landing level: the body shows the category list rather than a category's sections.</summary>
	public bool IsAtRoot => ActiveCategory == null;

	/// <summary>Raised when the drill level changes, so the host rebuilds the breadcrumb.</summary>
	public event Action? NavigationChanged;

	public SettingsPageViewModel(IUnrealOnboardCoordinator coordinator, P4BoardingPassSource? p4Source = null, ILogger<FileSourceSettingsViewModel>? fileSourceLogger = null)
	{
		FileSourceSettingsViewModel file = new FileSourceSettingsViewModel(coordinator, fileSourceLogger);
		P4SourceSettingsViewModel p4 = new P4SourceSettingsViewModel(coordinator, p4Source);
		DeployToolSettingsViewModel deployTool = new DeployToolSettingsViewModel(coordinator);
		ToolsViewModel tools = new ToolsViewModel(coordinator);
		_sections = new object[] { file, p4, deployTool, tools };

		Categories = new[]
		{
			new SettingsCategoryViewModel(FASymbol.Folder, "Catalog sources",
				"Where travel packages are listed from.", new object[] { file, p4 }),
			new SettingsCategoryViewModel(FASymbol.Edit, "Leg Configuration",
				"Configuration settings for travel-package legs.", new object[] { deployTool }),
			new SettingsCategoryViewModel(FASymbol.Save, "Tools",
				"Manage and review tools used by travel-package legs.", new object[] { tools }),
		};
	}

	/// <summary>Opens a category's page from the landing list.</summary>
	[RelayCommand]
	void OpenCategory(SettingsCategoryViewModel category) => ActiveCategory = category;

	/// <summary>Returns to the landing category list (the "Settings" breadcrumb link).</summary>
	public void NavigateToRoot() => ActiveCategory = null;

	partial void OnActiveCategoryChanged(SettingsCategoryViewModel? value) => NavigationChanged?.Invoke();

	public void Dispose()
	{
		foreach (object section in _sections)
		{
			(section as IDisposable)?.Dispose();
		}
	}
}
