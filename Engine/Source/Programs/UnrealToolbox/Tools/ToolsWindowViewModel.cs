// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.ObjectModel;
using System.ComponentModel;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class SourceOptionItem : ObservableObject
	{
		public string Label { get; }
		public string DisplayLabel { get; }
		public IBrush? Brush { get; }
		public bool ShowBadge { get; }
		public event Action<SourceOptionItem>? SelectionChanged;

		[ObservableProperty]
		bool _isSelected;

		public SourceOptionItem(string label, IBrush? brush, bool isSelected = false)
		{
			Label = label;
			DisplayLabel = label.Split(" (", 2, StringSplitOptions.None)[0];
			Brush = brush;
			ShowBadge = brush != null;
			_isSelected = isSelected;
		}

		partial void OnIsSelectedChanged(bool value)
		{
			SelectionChanged?.Invoke(this);
		}
	}

	class ToolSearchSuggestion
	{
		public string Label { get; }
		public string Category { get; }
		public string Detail { get; }
		public bool IsToolExtension { get; }
		public Bitmap? HostIconImage { get; }
		public ToolsWindowItemViewModel? ToolItem { get; }
		public ToolExtensionItemViewModel? ExtensionItem { get; }
		public bool ShowDetailText => !IsToolExtension;
		public bool ShowHostIcon => IsToolExtension && HostIconImage != null;
		public bool ShowFallbackHostIcon => IsToolExtension && HostIconImage == null;

		public ToolSearchSuggestion(string label, string category, string detail, bool isToolExtension, Bitmap? hostIconImage = null, ToolsWindowItemViewModel? toolItem = null, ToolExtensionItemViewModel? extensionItem = null)
		{
			Label = label;
			Category = category;
			Detail = detail;
			IsToolExtension = isToolExtension;
			HostIconImage = hostIconImage;
			ToolItem = toolItem;
			ExtensionItem = extensionItem;
		}
	}

	class ActiveToolFilter
	{
		public string Label { get; }
		public string Kind { get; }
		public string Value { get; }

		public ActiveToolFilter(string label, string kind, string value)
		{
			Label = label;
			Kind = kind;
			Value = value;
		}
	}

	partial class ToolExtensionHostFilterItem : ObservableObject, IDisposable
	{
		static readonly Color s_normalIconColor = Color.Parse("#C8C8C8");
		static readonly Color s_selectedIconColor = Color.Parse("#000000");

		readonly Bitmap? _normalIconImage;
		readonly Bitmap? _selectedIconImage;

		public ToolExtensionHostFilterItem(string label, string host, ToolExtensionHostInfo? hostInfo, bool isSelected)
		{
			Label = label;
			Host = host;
			_normalIconImage = ToolExtensionIconResolver.TryCreateHostFilterIcon(hostInfo, s_normalIconColor);
			_selectedIconImage = ToolExtensionIconResolver.TryCreateHostFilterIcon(hostInfo, s_selectedIconColor);
			ShowIcon = _normalIconImage != null && _selectedIconImage != null;
			ShowFallbackIcon = !ShowIcon;
			_isSelected = isSelected;
			UpdateIconImage();
		}

		public string Label { get; }
		public string Host { get; }
		public bool ShowIcon { get; }
		public bool ShowFallbackIcon { get; }

		public event Action? SelectionChanged;

		[ObservableProperty]
		Bitmap? _iconImage;

		[ObservableProperty]
		bool _isSelected;

		public void Dispose()
		{
			IconImage = null;
			_normalIconImage?.Dispose();
			_selectedIconImage?.Dispose();
		}

		partial void OnIsSelectedChanged(bool value)
		{
			UpdateIconImage();
			SelectionChanged?.Invoke();
		}

		void UpdateIconImage()
		{
			IconImage = IsSelected ? _selectedIconImage : _normalIconImage;
		}
	}

	partial class ToolsWindowViewModel : ObservableObject, IDisposable
	{
		record class SourceFilterEntry(string Label, ToolSourceKind? Kind, string? Detail, IBrush? Brush, bool IsMetadataSource = false);

		const string AllSourcesLabel = "All";

		static readonly SolidColorBrush s_hordeSourceBrush = new SolidColorBrush(Color.Parse("#2DD4BF"));
		static readonly SolidColorBrush s_ugsSourceBrush = new SolidColorBrush(Color.Parse("#A78BFA"));
		static readonly SolidColorBrush s_githubSourceBrush = new SolidColorBrush(Color.Parse("#FBBF24"));
		static readonly SolidColorBrush s_externalSourceBrush = new SolidColorBrush(Color.Parse("#60A5FA"));

		readonly IToolCatalog? _catalog;
		readonly IToolExtensionManager _toolExtensionManager;
		readonly IToolExtensionCatalog? _toolExtensionCatalog;
		readonly JsonConfig<ToolsSettings>? _settings;
		readonly ILogger<ToolsWindowViewModel>? _logger;
		readonly IToolboxTelemetry? _telemetry;
		readonly ToolboxTelemetryEventBuilder? _telemetryEventBuilder;
		readonly ManagedToolInstallDialogDelegate? _showInstallDialog;
		readonly HostInstallDialogDelegate? _showHostInstallDialog;
		readonly Func<IToolCatalogItem, Task<bool>>? _showCloseDialog;
		readonly TerminalLaunchDialogDelegate? _showTerminalDialog;
		readonly IHordeClientProvider? _hordeClientProvider;
		readonly ToolNoticeService? _notices;
		readonly ToolMigrationCoordinator? _migrations;
		readonly Dictionary<IToolCatalogItem, ToolsWindowItemViewModel> _items = new Dictionary<IToolCatalogItem, ToolsWindowItemViewModel>();
		readonly Dictionary<string, ToolExtensionItemViewModel> _toolExtensionRows = new Dictionary<string, ToolExtensionItemViewModel>(StringComparer.OrdinalIgnoreCase);
		readonly HashSet<IToolCatalogItem> _subscribedItems = new HashSet<IToolCatalogItem>();
		readonly List<SourceFilterEntry> _sourceFilters = new List<SourceFilterEntry>();
		bool _hasCompletedInitialRefresh = true;
		bool _hasCompletedInitialToolExtensionRefresh = true;
		bool _toolExtensionsPrepared;
		bool _toolExtensionStateRefreshQueued;
		bool _toolExtensionFilterRefreshQueued;
		bool _itemSourceRefreshQueued;
		bool _isUpdatingSourceFilters;
		bool _isUpdatingToolExtensionHostFilters;
		bool _disposed;

		public ObservableCollection<ToolsWindowItemViewModel> FilteredItems { get; } = new ObservableCollection<ToolsWindowItemViewModel>();

		internal ToolsWindowItemViewModel? FindTool(EpicGames.Horde.Tools.ToolId id)
			=> _items.Values.FirstOrDefault(item => item.Item.Id == id);
		public ObservableCollection<SourceOptionItem> SourceOptions { get; } = new ObservableCollection<SourceOptionItem>();
		public ObservableCollection<ToolExtensionItemViewModel> FilteredToolExtensions { get; } = new ObservableCollection<ToolExtensionItemViewModel>();
		public ObservableCollection<ToolExtensionHostFilterItem> ToolExtensionHostFilters { get; } = new ObservableCollection<ToolExtensionHostFilterItem>();
		public ObservableCollection<ToolSearchSuggestion> SearchSuggestions { get; } = new ObservableCollection<ToolSearchSuggestion>();
		public ObservableCollection<ActiveToolFilter> ActiveFilters { get; } = new ObservableCollection<ActiveToolFilter>();
		public bool HasSearchText => !String.IsNullOrWhiteSpace(SearchText);
		public int SelectedSourceCount => SourceOptions.Skip(1).Count(option => option.IsSelected);
		public bool HasSelectedSources => SelectedSourceCount > 0;
		public IReadOnlyList<string> StatusOptions { get; } = new[] { "All", "Installed", "Not installed" };
		public IReadOnlyList<string> SortOptions { get; } = new[] { "A to Z", "Z to A" };
		public string SortButtonLabel => $"Sort by: {SortOptions[SelectedSortIndex]}";

		enum BulkToolAction
		{
			Install,
			Update,
			Remove
		}

		public int SelectedToolCount => FilteredItems.Count(item => !item.IsMetadataOnly && item.IsSelected);
		public bool HasSelectedTools => SelectedToolCount > 0;
		public string ToolSelectionText => $"{SelectedToolCount} selected";
		public int BulkInstallCount => CountBulkAction(BulkToolAction.Install);
		public int BulkUpdateCount => CountBulkAction(BulkToolAction.Update);
		public int BulkRemoveCount => CountBulkAction(BulkToolAction.Remove);
		public bool CanInstallSelected => !IsApplyingBulkAction && BulkInstallCount > 0;
		public bool CanUpdateSelected => !IsApplyingBulkAction && BulkUpdateCount > 0;
		public bool CanRemoveSelected => !IsApplyingBulkAction && BulkRemoveCount > 0;

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(CanInstallSelected), nameof(CanUpdateSelected), nameof(CanRemoveSelected))]
		bool _isApplyingBulkAction;

		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(ShowBulkActionStatus))]
		string _bulkActionStatus = String.Empty;

		public bool ShowBulkActionStatus => !String.IsNullOrEmpty(BulkActionStatus);

		int CountBulkAction(BulkToolAction action)
			=> FilteredItems.Count(item => item.IsSelected && CanApplyBulkAction(item, action));

		static bool CanApplyBulkAction(ToolsWindowItemViewModel item, BulkToolAction action)
			=> !item.IsMetadataOnly && !item.IsBusy && action switch
			{
				// Owner installers are interactive and may elevate, so each one needs its own explicit request.
				BulkToolAction.Install => item.ShowAdd && item.CanInstall && item.Item.ToolOwned == null,
				BulkToolAction.Update => item.ShowUpdate && item.CanInstall,
				BulkToolAction.Remove => item.ShowRemove && item.CanRemove,
				_ => false
			};

		void OnToolRowPropertyChanged(object? sender, PropertyChangedEventArgs e)
		{
			if (e.PropertyName == nameof(ToolsWindowItemViewModel.IsSelected))
			{
				NotifyToolSelectionChanged();
			}
		}

		void NotifyToolSelectionChanged()
		{
			OnPropertyChanged(nameof(SelectedToolCount));
			OnPropertyChanged(nameof(HasSelectedTools));
			OnPropertyChanged(nameof(ToolSelectionText));
			OnPropertyChanged(nameof(BulkInstallCount));
			OnPropertyChanged(nameof(BulkUpdateCount));
			OnPropertyChanged(nameof(BulkRemoveCount));
			OnPropertyChanged(nameof(CanInstallSelected));
			OnPropertyChanged(nameof(CanUpdateSelected));
			OnPropertyChanged(nameof(CanRemoveSelected));
		}

		public void ClearToolSelection()
		{
			foreach (ToolsWindowItemViewModel item in FilteredItems)
			{
				item.IsSelected = false;
			}
		}

		public Task InstallSelectedAsync() => ApplyBulkActionAsync(BulkToolAction.Install);
		public Task UpdateSelectedAsync() => ApplyBulkActionAsync(BulkToolAction.Update);
		public Task RemoveSelectedAsync() => ApplyBulkActionAsync(BulkToolAction.Remove);

		async Task ApplyBulkActionAsync(BulkToolAction action)
		{
			if (IsApplyingBulkAction || !ShowToolList || _disposed)
			{
				return;
			}

			ToolsWindowItemViewModel[] selected = FilteredItems
				.Where(item => item.IsSelected && CanApplyBulkAction(item, action)).ToArray();
			IsApplyingBulkAction = true;
			int requested = 0;
			try
			{
				foreach (ToolsWindowItemViewModel item in selected)
				{
					if (_disposed)
					{
						return;
					}
					if (!ShowToolList || !FilteredItems.Contains(item) || !item.IsSelected || !CanApplyBulkAction(item, action))
					{
						continue;
					}
					BulkActionStatus = $"{action}: {item.Name}";
					try
					{
						switch (action)
						{
							case BulkToolAction.Install:
								if (!await item.TryAddAsync())
								{
									BulkActionStatus = $"Install cancelled. {requested} request(s) sent. Remaining tools are still selected.";
									return;
								}
								break;
							case BulkToolAction.Update:
								if (!await item.UpdateAsync())
								{
									BulkActionStatus = $"Update cancelled or unverified. {requested} request(s) sent. Remaining tools are still selected.";
									return;
								}
								break;
							case BulkToolAction.Remove:
								item.Remove();
								break;
						}
						requested++;
						item.IsSelected = false;
					}
					catch (OperationCanceledException ex)
					{
						_logger?.LogDebug(ex, "Bulk {Action} cancelled for tool {ToolId}", action, item.Item.Id);
						BulkActionStatus = $"{action} cancelled. {requested} request(s) sent. Remaining tools are still selected.";
						return;
					}
					catch (Exception ex)
					{
						_logger?.LogError(ex, "Bulk {Action} failed for tool {ToolId}", action, item.Item.Id);
						BulkActionStatus = $"{action} stopped at {item.Name}. {requested} request(s) sent. Check the tool status or log. Remaining tools are still selected.";
						return;
					}
				}
				BulkActionStatus = $"{action} requested for {requested} tool(s). Check each tool for deployment progress.";
			}
			finally
			{
				IsApplyingBulkAction = false;
				NotifyToolSelectionChanged();
			}
		}

		[ObservableProperty]
		string _searchText = String.Empty;

		[ObservableProperty]
		bool _showSearchSuggestions;

		[ObservableProperty]
		bool _hasActiveFilters;

		[ObservableProperty]
		bool _showInstalledOnly;

		[ObservableProperty]
		int _selectedStatusIndex;

		[ObservableProperty]
		int _selectedSortIndex;

		[ObservableProperty]
		bool _groupInstalledFirst = true;

		[ObservableProperty]
		int _toolExtensionCount;

		[ObservableProperty]
		bool _showNoResults;

		[ObservableProperty]
		bool _showResults = true;

		[ObservableProperty]
		int _selectedSourceIndex;

		[ObservableProperty]
		bool _showSourceFilter;

		[ObservableProperty]
		bool _showToolExtensionHostButtons;

		[ObservableProperty]
		bool _isGridView;

		[ObservableProperty]
		bool _isListView = true;

		[ObservableProperty]
		bool _showToolList = true;

		[ObservableProperty]
		bool _showToolExtensions;

		[ObservableProperty]
		bool _showToolExtensionResults;

		[ObservableProperty]
		bool _showNoToolExtensions;

		[ObservableProperty]
		bool _isRefreshing;

		partial void OnIsGridViewChanged(bool value)
		{
			bool previousValue = _settings?.Current.IsGridView ?? false;
			if (!TryPersistDisplaySettings("view"))
			{
				_isGridView = previousValue;
				OnPropertyChanged(nameof(IsGridView));
				value = previousValue;
			}
			IsListView = !value;
		}

		public ToolsWindowViewModel()
			: this(null!)
		{ }

		public ToolsWindowViewModel(IToolCatalog catalog)
			: this(catalog, NullToolExtensionManager.Instance)
		{ }

		public ToolsWindowViewModel(IToolCatalog catalog, IToolExtensionManager toolExtensionManager, IToolboxTelemetry? telemetry = null, ToolboxTelemetryEventBuilder? telemetryEventBuilder = null)
			: this(catalog, toolExtensionManager, null, telemetry, telemetryEventBuilder)
		{ }

		public ToolsWindowViewModel(IToolCatalog catalog, IToolExtensionManager toolExtensionManager, IToolExtensionCatalog? toolExtensionCatalog, IToolboxTelemetry? telemetry = null, ToolboxTelemetryEventBuilder? telemetryEventBuilder = null, JsonConfig<ToolsSettings>? settings = null, ILogger<ToolsWindowViewModel>? logger = null, ManagedToolInstallDialogDelegate? showInstallDialog = null, IHordeClientProvider? hordeClientProvider = null, ToolNoticeService? notices = null, TerminalLaunchDialogDelegate? showTerminalDialog = null, ToolMigrationCoordinator? migrations = null, HostInstallDialogDelegate? showHostInstallDialog = null, Func<IToolCatalogItem, Task<bool>>? showCloseDialog = null)
		{
			_catalog = catalog;
			_toolExtensionManager = toolExtensionManager;
			_toolExtensionCatalog = toolExtensionCatalog;
			_settings = settings;
			_logger = logger;
			_telemetry = telemetry;
			_telemetryEventBuilder = telemetryEventBuilder;
			_showInstallDialog = showInstallDialog;
			_showHostInstallDialog = showHostInstallDialog;
			_showCloseDialog = showCloseDialog;
			_showTerminalDialog = showTerminalDialog;
			_hordeClientProvider = hordeClientProvider;
			_notices = notices;
			_migrations = migrations;
			_showInstalledOnly = settings?.Current.ShowInstalledOnly ?? false;
			int savedStatusIndex = settings?.Current.SelectedStatusIndex ?? 0;
			_selectedStatusIndex = savedStatusIndex >= 0 && savedStatusIndex < StatusOptions.Count ? savedStatusIndex : 0;
			if (_showInstalledOnly)
			{
				_selectedStatusIndex = 1;
			}
			_showInstalledOnly = _selectedStatusIndex == 1;
			int savedSortIndex = settings?.Current.SelectedSortIndex ?? 0;
			_selectedSortIndex = savedSortIndex >= 0 && savedSortIndex < SortOptions.Count ? savedSortIndex : 0;
			_groupInstalledFirst = settings?.Current.GroupInstalledFirst ?? true;
			_isGridView = settings?.Current.IsGridView ?? false;
			_isListView = !_isGridView;
			UpdateViewModeState();
			if (_catalog != null)
			{
				_hasCompletedInitialRefresh = _catalog.InitialRefreshCompletedTask.IsCompleted;
				if (!_hasCompletedInitialRefresh)
				{
					_ = _catalog.InitialRefreshCompletedTask.ContinueWith(_ => Dispatcher.UIThread.Post(MarkInitialRefreshComplete), TaskScheduler.Default);
				}
				_catalog.OnItemsChanged += RefreshItems;
			}
			if (_toolExtensionCatalog != null)
			{
				_hasCompletedInitialToolExtensionRefresh = _toolExtensionCatalog.InitialRefreshCompletedTask.IsCompleted;
				if (!_hasCompletedInitialToolExtensionRefresh)
				{
					_ = _toolExtensionCatalog.InitialRefreshCompletedTask.ContinueWith(_ => Dispatcher.UIThread.Post(MarkInitialToolExtensionRefreshComplete), TaskScheduler.Default);
				}
				_toolExtensionCatalog.OnItemsChanged += OnToolExtensionCatalogItemsChanged;
			}
			if (_migrations != null)
			{
				_migrations.OnChanged += OnMigrationsChanged;
			}
			RefreshItems();
			UpdateActiveFilters();
			InitializeCatalogRefreshState();
		}

		void OnMigrationsChanged()
		{
			if (!Dispatcher.UIThread.CheckAccess())
			{
				Dispatcher.UIThread.Post(OnMigrationsChanged);
				return;
			}
			if (_disposed)
			{
				return;
			}
			foreach (ToolsWindowItemViewModel itemViewModel in _items.Values)
			{
				itemViewModel.RefreshMigration();
			}
			ApplyFilter();
		}

		partial void OnSearchTextChanged(string value)
		{
			OnPropertyChanged(nameof(HasSearchText));
			ApplyFilter();
			UpdateSearchSuggestions(openSuggestions: true);
		}

		partial void OnShowInstalledOnlyChanged(bool value)
		{
			bool previousValue = _settings?.Current.ShowInstalledOnly ?? false;
			int previousStatusIndex = _selectedStatusIndex;
			_selectedStatusIndex = value ? 1 : 0;
			OnPropertyChanged(nameof(SelectedStatusIndex));
			if (!TryPersistDisplaySettings("Installed filter"))
			{
				_showInstalledOnly = previousValue;
				OnPropertyChanged(nameof(ShowInstalledOnly));
				_selectedStatusIndex = previousStatusIndex;
				OnPropertyChanged(nameof(SelectedStatusIndex));
			}
			UpdateActiveFilters();
			ApplyFilter();
		}

		partial void OnSelectedStatusIndexChanged(int value)
		{
			int previousValue = _settings?.Current.SelectedStatusIndex ?? (_showInstalledOnly ? 1 : 0);
			bool previousInstalledOnly = _showInstalledOnly;
			_showInstalledOnly = value == 1;
			OnPropertyChanged(nameof(ShowInstalledOnly));
			if (value < 0 || value >= StatusOptions.Count || !TryPersistDisplaySettings("status"))
			{
				_selectedStatusIndex = previousValue >= 0 && previousValue < StatusOptions.Count ? previousValue : 0;
				OnPropertyChanged(nameof(SelectedStatusIndex));
				_showInstalledOnly = previousInstalledOnly;
				OnPropertyChanged(nameof(ShowInstalledOnly));
			}
			UpdateActiveFilters();
			ApplyFilter();
		}

		partial void OnSelectedSortIndexChanged(int value)
		{
			int previousValue = _settings?.Current.SelectedSortIndex ?? 0;
			if (value < 0 || value >= SortOptions.Count || !TryPersistDisplaySettings("sort"))
			{
				_selectedSortIndex = previousValue >= 0 && previousValue < SortOptions.Count ? previousValue : 0;
				OnPropertyChanged(nameof(SelectedSortIndex));
			}
			OnPropertyChanged(nameof(SortButtonLabel));
			ApplyFilter();
		}

		partial void OnGroupInstalledFirstChanged(bool value)
		{
			bool previousValue = _settings?.Current.GroupInstalledFirst ?? true;
			if (!TryPersistDisplaySettings("Installed first"))
			{
				_groupInstalledFirst = previousValue;
				OnPropertyChanged(nameof(GroupInstalledFirst));
			}
			ApplyFilter();
		}

		bool TryPersistDisplaySettings(string settingName)
		{
			if (_settings == null)
			{
				return true;
			}

			try
			{
				_settings.UpdateSettings(new ToolsSettings
				{
					ShowInstalledOnly = ShowInstalledOnly,
					SelectedStatusIndex = SelectedStatusIndex,
					SelectedSortIndex = SelectedSortIndex,
					GroupInstalledFirst = GroupInstalledFirst,
					IsGridView = IsGridView,
				});
				return true;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidOperationException)
			{
				_logger?.LogWarning(ex, "Unable to persist the {SettingName} setting. Restoring the previous value.", settingName);
				return false;
			}
		}

		partial void OnShowToolExtensionsChanged(bool value)
		{
			if (!value)
			{
				ClearSelectedToolExtensionHostFilters();
			}
			UpdateViewModeState();
			UpdateActiveFilters();
			ApplyFilter();
			if (_catalog is IToolCatalogRefreshState)
			{
				IsRefreshing = value ? !_hasCompletedInitialToolExtensionRefresh : IsToolCatalogRefreshing;
			}
		}

		partial void OnSelectedSourceIndexChanged(int value)
		{
			if (_isUpdatingSourceFilters)
			{
				return;
			}

			_isUpdatingSourceFilters = true;
			try
			{
				for (int idx = 0; idx < SourceOptions.Count; idx++)
				{
					SourceOptions[idx].IsSelected = idx == value;
				}
			}
			finally
			{
				_isUpdatingSourceFilters = false;
			}
			NotifySourceSelectionChanged();
			UpdateActiveFilters();
			ApplyFilter();
		}

		public void ClearFilters()
		{
			SelectedStatusIndex = 0;
			SelectedSourceIndex = 0;
			if (ShowToolExtensions)
			{
				ShowToolExtensions = false;
			}
			else
			{
				ClearSelectedToolExtensionHostFilters();
			}
			UpdateActiveFilters();
			ApplyFilter();
		}

		public void RemoveFilter(ActiveToolFilter filter)
		{
			if (filter.Kind == "Status")
			{
				SelectedStatusIndex = 0;
			}
			else if (filter.Kind == "Source")
			{
				if (Int32.TryParse(filter.Value, out int sourceIndex) && sourceIndex > 0 && sourceIndex < SourceOptions.Count)
				{
					SourceOptions[sourceIndex].IsSelected = false;
				}
			}
			else if (filter.Kind == "Host")
			{
				ToolExtensionHostFilterItem? hostFilter = ToolExtensionHostFilters.FirstOrDefault(x => String.Equals(x.Host, filter.Value, StringComparison.OrdinalIgnoreCase));
				if (hostFilter != null)
				{
					hostFilter.IsSelected = false;
				}
			}
		}

		public void ApplySearchSuggestion(ToolSearchSuggestion suggestion)
		{
			if (ShowToolExtensions != suggestion.IsToolExtension)
			{
				ShowToolExtensions = suggestion.IsToolExtension;
			}
			if (suggestion.ToolItem is ToolsWindowItemViewModel toolItem)
			{
				bool isInstalled = MatchesInstalledFilter(toolItem);
				if (toolItem.IsMetadataOnly)
				{
					SelectedStatusIndex = 0;
				}
				else if (SelectedStatusIndex != 0 && isInstalled != (SelectedStatusIndex == 1))
				{
					SelectedStatusIndex = isInstalled ? 1 : 2;
				}
				if (!MatchesSource(toolItem.Item))
				{
					ToolSourceInfo? source = ToolsWindowItemViewModel.GetDisplaySource(toolItem.Item);
					int sourceIndex = toolItem.IsMetadataOnly ? _sourceFilters.FindIndex(filter => filter.IsMetadataSource)
						: source == null ? 0 : _sourceFilters.FindIndex(filter => !filter.IsMetadataSource && filter.Kind == source.Kind
							&& (filter.Detail == null || String.Equals(filter.Detail, source.Detail, StringComparison.OrdinalIgnoreCase)));
					if (sourceIndex > 0 && sourceIndex < SourceOptions.Count)
					{
						SourceOptions[sourceIndex].IsSelected = true;
					}
					else
					{
						SelectedSourceIndex = 0;
					}
				}
			}
			else if (suggestion.ExtensionItem is ToolExtensionItemViewModel extensionItem)
			{
				if (!MatchesToolExtensionInstalledMode(extensionItem))
				{
					SelectedStatusIndex = extensionItem.MatchesInstalledFilter ? 1 : 2;
				}
				ToolExtensionHostFilterItem? hostFilter = ToolExtensionHostFilters.FirstOrDefault(x => String.Equals(x.Host, extensionItem.HostKey, StringComparison.OrdinalIgnoreCase));
				if (hostFilter != null)
				{
					hostFilter.IsSelected = true;
				}
				else if (!MatchesToolExtensionHost(extensionItem))
				{
					ClearSelectedToolExtensionHostFilters();
					UpdateActiveFilters();
					ApplyFilter();
				}
			}
			ShowSearchSuggestions = false;
		}

		// Clears anything that could hide the tool, then narrows the list to it by name. A replacement hidden by its
		// installed UGS copy is shown as that UGS card, which offers Migrate.
		public void ShowTool(IToolCatalogItem item)
		{
			ToolMigrationEntry? hiding = _migrations?.FindHidingEntry(item);
			IToolCatalogItem shown = hiding == null ? item
				: _catalog?.Items.FirstOrDefault(candidate => candidate.Id == hiding.UgsToolId && candidate.Source?.Kind == ToolSourceKind.UnrealGameSync) ?? item;
			ClearFilters();
			// The search matches card display names, which differ from raw names (hyphens become non-breaking).
			SearchText = _items.TryGetValue(shown, out ToolsWindowItemViewModel? card) ? card.Name : shown.Name;
			ShowSearchSuggestions = false;
		}

		public void SelectSourceFilter(ToolSourceKind kind)
		{
			for (int idx = 0; idx < _sourceFilters.Count; idx++)
			{
				if (_sourceFilters[idx].Kind == kind)
				{
					SelectedSourceIndex = idx;
					return;
				}
			}
		}

		public void Refresh()
		{
			RefreshMetadata();
			if (ShowToolExtensions)
			{
				IsRefreshing = true;
				RefreshToolExtensions();
				if (_toolExtensionCatalog == null)
				{
					IsRefreshing = false;
				}
			}
			else if (_catalog != null)
			{
				IsRefreshing = true;
				_hordeClientProvider?.ResetIfSessionExpired();
				_catalog.RequestUpdate();
			}
		}

		public void RefreshToolExtensions()
		{
			_toolExtensionCatalog?.RequestUpdate();
			_toolExtensionManager.InvalidateStateCache();
			foreach (ToolExtensionItemViewModel extensionViewModel in _toolExtensionRows.Values.ToArray())
			{
				extensionViewModel.RefreshStatusFromSharedCache();
			}
		}

		public void Dispose()
		{
			_disposed = true;
			DisposeCatalogRefreshState();
			DisposeMetadata();
			if (_migrations != null)
			{
				_migrations.OnChanged -= OnMigrationsChanged;
			}
			foreach (SourceOptionItem option in SourceOptions)
			{
				option.SelectionChanged -= OnSourceOptionSelectionChanged;
			}
			DisposeToolExtensionHostFilters();
			DisposeToolExtensionRows();
			foreach (ToolsWindowItemViewModel item in _items.Values)
			{
				item.PropertyChanged -= OnToolRowPropertyChanged;
				item.Dispose();
			}
			foreach (IToolCatalogItem item in _subscribedItems)
			{
				item.OnItemChanged -= OnItemSourceMayHaveChanged;
			}
			_subscribedItems.Clear();
			if (_catalog != null)
			{
				_catalog.OnItemsChanged -= RefreshItems;
			}
			if (_toolExtensionCatalog != null)
			{
				_toolExtensionCatalog.OnItemsChanged -= OnToolExtensionCatalogItemsChanged;
			}
		}

		void MarkInitialRefreshComplete()
		{
			if (_disposed)
			{
				return;
			}
			_hasCompletedInitialRefresh = true;
			ApplyFilter();
		}

		void MarkInitialToolExtensionRefreshComplete()
		{
			if (_disposed)
			{
				return;
			}
			_hasCompletedInitialToolExtensionRefresh = true;
			ApplyFilter();
		}

		void RefreshItems()
		{
			if (_catalog != null)
			{
				HashSet<IToolCatalogItem> newItemSet = new HashSet<IToolCatalogItem>(_catalog.Items);
				foreach ((IToolCatalogItem item, ToolsWindowItemViewModel itemViewModel) in _items.ToArray())
				{
					if (!newItemSet.Contains(item))
					{
						_items.Remove(item);
						itemViewModel.PropertyChanged -= OnToolRowPropertyChanged;
						itemViewModel.Dispose();
						if (_subscribedItems.Remove(item))
						{
							item.OnItemChanged -= OnItemSourceMayHaveChanged;
						}
					}
				}

				foreach (IToolCatalogItem item in _catalog.Items)
				{
					if (!_items.ContainsKey(item))
					{
						ToolsWindowItemViewModel itemViewModel = new ToolsWindowItemViewModel(item, _catalog, _showInstallDialog, _notices, _showTerminalDialog, _migrations, _showHostInstallDialog, _showCloseDialog);
						itemViewModel.PropertyChanged += OnToolRowPropertyChanged;
						_items.Add(item, itemViewModel);
					}
					if (_subscribedItems.Add(item))
					{
						item.OnItemChanged += OnItemSourceMayHaveChanged;
					}
				}

				RebuildSourceOptions();
			}
			RebuildToolExtensionRows();
			RebuildToolExtensionHostFilters();
			UpdateAdditionalItems();
			ApplyFilter();
			UpdateSearchSuggestions();
			if (_catalog is not IToolCatalogRefreshState)
			{
				IsRefreshing = false;
			}
		}

		// One catalog update notifies each changed item in turn. Rebuilding the view once per item
		// blocked the UI thread during refresh, so queue one rebuild after every item has updated.
		void OnItemSourceMayHaveChanged()
		{
			if (_itemSourceRefreshQueued || _disposed)
			{
				return;
			}

			_itemSourceRefreshQueued = true;
			Dispatcher.UIThread.Post(() =>
			{
				_itemSourceRefreshQueued = false;
				if (!_disposed)
				{
					RebuildToolExtensionRows();
					UpdateAdditionalItems();
					RebuildSourceOptions();
					RebuildToolExtensionHostFilters();
					ApplyFilter();
					UpdateSearchSuggestions();
				}
			}, DispatcherPriority.Background);
		}

		void OnToolExtensionCatalogItemsChanged()
		{
			if (Dispatcher.UIThread.CheckAccess())
			{
				RefreshToolExtensionRows();
			}
			else
			{
				Dispatcher.UIThread.Post(RefreshToolExtensionRows);
			}
		}

		void RefreshToolExtensionRows()
		{
			if (_disposed)
			{
				return;
			}
			RebuildToolExtensionRows();
			UpdateAdditionalItems();
			RebuildToolExtensionHostFilters();
			ApplyFilter();
			UpdateSearchSuggestions();
			IsRefreshing = !ShowToolExtensions && _catalog is IToolCatalogRefreshState && IsToolCatalogRefreshing;
		}

		void RebuildToolExtensionRows()
		{
			HashSet<string> currentKeys = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			if (_catalog != null)
			{
				foreach (IToolCatalogItem item in _catalog.Items)
				{
					foreach (ToolExtensionInfo extension in item.ToolExtensions)
					{
						AddToolExtensionRow(extension, currentKeys);
					}
				}
			}
			if (_toolExtensionCatalog != null)
			{
				foreach (ToolExtensionInfo extension in _toolExtensionCatalog.Items)
				{
					AddToolExtensionRow(extension, currentKeys);
				}
			}

			foreach ((string key, ToolExtensionItemViewModel row) in _toolExtensionRows.ToArray())
			{
				if (!currentKeys.Contains(key))
				{
					RemoveToolExtensionRow(key, row);
				}
			}
		}

		void AddToolExtensionRow(ToolExtensionInfo extension, HashSet<string> currentKeys)
		{
			string key = CreateToolExtensionRowKey(extension);
			currentKeys.Add(key);
			if (_toolExtensionRows.TryGetValue(key, out ToolExtensionItemViewModel? existingRow))
			{
				if (existingRow.MatchesDefinition(extension))
				{
					return;
				}
				RemoveToolExtensionRow(key, existingRow);
			}

			ToolExtensionItemViewModel row = new ToolExtensionItemViewModel(extension, _toolExtensionManager, _telemetry, _telemetryEventBuilder);
			row.PropertyChanged += OnToolExtensionRowPropertyChanged;
			_toolExtensionRows.Add(key, row);
		}

		void RemoveToolExtensionRow(string key, ToolExtensionItemViewModel row)
		{
			_toolExtensionRows.Remove(key);
			row.PropertyChanged -= OnToolExtensionRowPropertyChanged;
			row.Dispose();
		}

		void OnToolExtensionRowPropertyChanged(object? sender, PropertyChangedEventArgs e)
		{
			if (e.PropertyName != nameof(ToolExtensionItemViewModel.MatchesInstalledFilter) || _toolExtensionFilterRefreshQueued || _disposed)
			{
				return;
			}

			_toolExtensionFilterRefreshQueued = true;
			Dispatcher.UIThread.Post(() =>
			{
				_toolExtensionFilterRefreshQueued = false;
				if (!_disposed)
				{
					ApplyFilter();
				}
			}, DispatcherPriority.Background);
		}

		void UpdateViewModeState()
		{
			ShowToolList = !ShowToolExtensions;
			UpdateFilterVisibility();
		}

		void UpdateFilterVisibility()
		{
			ShowSourceFilter = ShowToolList && _sourceFilters.Count > 1;
			ShowToolExtensionHostButtons = ToolExtensionHostFilters.Count > 0;
		}

		void RebuildSourceOptions()
		{
			if (_catalog == null)
			{
				return;
			}

			List<SourceFilterEntry> selectedSources = SourceOptions
				.Select((option, index) => (option, index))
				.Where(entry => entry.index > 0 && entry.option.IsSelected)
				.Select(entry => _sourceFilters[entry.index])
				.ToList();

			bool hasHorde = false;
			SortedSet<string> githubDetails = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);
			SortedSet<string> ugsDetails = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);
			SortedSet<string> externalDetails = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);

			foreach (IToolCatalogItem item in _catalog.Items)
			{
				ToolSourceInfo? source = ToolsWindowItemViewModel.GetDisplaySource(item);
				if (source != null)
				{
					if (source.Kind == ToolSourceKind.Horde)
					{
						hasHorde = true;
					}
					else if (source.Kind == ToolSourceKind.GitHub)
					{
						githubDetails.Add(source.Detail);
					}
					else if (source.Kind == ToolSourceKind.UnrealGameSync)
					{
						ugsDetails.Add(source.Detail);
					}
					else if (source.Kind == ToolSourceKind.External)
					{
						externalDetails.Add(source.Detail);
					}
				}
			}

			_isUpdatingSourceFilters = true;
			try
			{
				foreach (SourceOptionItem option in SourceOptions)
				{
					option.SelectionChanged -= OnSourceOptionSelectionChanged;
				}
				_sourceFilters.Clear();
				SourceOptions.Clear();

				AddSourceOption(AllSourcesLabel, null, null, null, false);

				if (hasHorde)
				{
					AddSourceOption("Horde", ToolSourceKind.Horde, null, s_hordeSourceBrush, selectedSources.Any(source => source.Kind == ToolSourceKind.Horde));
				}

				foreach (string detail in githubDetails)
				{
					AddSourceOption(detail, ToolSourceKind.GitHub, detail, s_githubSourceBrush,
						selectedSources.Any(source => source.Kind == ToolSourceKind.GitHub && String.Equals(source.Detail, detail, StringComparison.OrdinalIgnoreCase)));
				}

				if (ugsDetails.Count > 0)
				{
					AddSourceOption("UnrealGameSync", ToolSourceKind.UnrealGameSync, null, s_ugsSourceBrush,
						selectedSources.Any(source => source.Kind == ToolSourceKind.UnrealGameSync));
				}

				foreach (string detail in externalDetails)
				{
					AddSourceOption(detail, ToolSourceKind.External, detail, s_externalSourceBrush,
						selectedSources.Any(source => source.Kind == ToolSourceKind.External && String.Equals(source.Detail, detail, StringComparison.OrdinalIgnoreCase)));
				}
				AddAdditionalSources(selectedSources);

				int restoredIndex = SourceOptions.ToList().FindIndex(option => option.IsSelected);
				SourceOptions[0].IsSelected = restoredIndex < 0;
				SelectedSourceIndex = restoredIndex > 0 ? restoredIndex : 0;
			}
			finally
			{
				_isUpdatingSourceFilters = false;
			}
			NotifySourceSelectionChanged();
			UpdateFilterVisibility();
			UpdateActiveFilters();
		}

		void AddSourceOption(string label, ToolSourceKind? kind, string? detail, IBrush? brush, bool isSelected, bool isMetadataSource = false)
		{
			_sourceFilters.Add(new SourceFilterEntry(label, kind, detail, brush, isMetadataSource));
			SourceOptionItem option = new SourceOptionItem(label, brush, isSelected);
			option.SelectionChanged += OnSourceOptionSelectionChanged;
			SourceOptions.Add(option);
		}

		void OnSourceOptionSelectionChanged(SourceOptionItem changedOption)
		{
			if (_isUpdatingSourceFilters || SourceOptions.Count == 0)
			{
				return;
			}

			_isUpdatingSourceFilters = true;
			try
			{
				if (ReferenceEquals(changedOption, SourceOptions[0]))
				{
					if (changedOption.IsSelected)
					{
						for (int idx = 1; idx < SourceOptions.Count; idx++)
						{
							SourceOptions[idx].IsSelected = false;
						}
					}
					else if (!SourceOptions.Skip(1).Any(option => option.IsSelected))
					{
						changedOption.IsSelected = true;
					}
				}

				int firstSelectedIndex = 0;
				for (int idx = 1; idx < SourceOptions.Count; idx++)
				{
					if (SourceOptions[idx].IsSelected)
					{
						firstSelectedIndex = idx;
						break;
					}
				}
				SourceOptions[0].IsSelected = firstSelectedIndex == 0;
				SelectedSourceIndex = firstSelectedIndex;
			}
			finally
			{
				_isUpdatingSourceFilters = false;
			}
			NotifySourceSelectionChanged();
			UpdateActiveFilters();
			ApplyFilter();
		}

		void NotifySourceSelectionChanged()
		{
			OnPropertyChanged(nameof(SelectedSourceCount));
			OnPropertyChanged(nameof(HasSelectedSources));
		}

		void RebuildToolExtensionHostFilters()
		{
			HashSet<string> selectedHosts = ToolExtensionHostFilters
				.Where(x => x.IsSelected)
				.Select(x => x.Host)
				.ToHashSet(StringComparer.OrdinalIgnoreCase);

			SortedDictionary<string, ToolExtensionItemViewModel> hosts = new SortedDictionary<string, ToolExtensionItemViewModel>(StringComparer.OrdinalIgnoreCase);
			foreach (ToolExtensionItemViewModel row in _toolExtensionRows.Values)
			{
				if (!String.IsNullOrWhiteSpace(row.HostKey) && !hosts.ContainsKey(row.HostKey))
				{
					hosts[row.HostKey] = row;
				}
			}

			DisposeToolExtensionHostFilters();

			_isUpdatingToolExtensionHostFilters = true;
			foreach ((string host, ToolExtensionItemViewModel row) in hosts)
			{
				ToolExtensionHostFilterItem filterItem = new ToolExtensionHostFilterItem(row.HostLabel, host, row.HostInfo, selectedHosts.Contains(host));
				filterItem.SelectionChanged += OnToolExtensionHostFilterSelectionChanged;
				ToolExtensionHostFilters.Add(filterItem);
			}
			_isUpdatingToolExtensionHostFilters = false;

			UpdateFilterVisibility();
		}

		void DisposeToolExtensionHostFilters()
		{
			foreach (ToolExtensionHostFilterItem filterItem in ToolExtensionHostFilters)
			{
				filterItem.SelectionChanged -= OnToolExtensionHostFilterSelectionChanged;
				filterItem.Dispose();
			}
			ToolExtensionHostFilters.Clear();
		}

		void OnToolExtensionHostFilterSelectionChanged()
		{
			if (_isUpdatingToolExtensionHostFilters)
			{
				return;
			}

			bool hasSelectedHost = ToolExtensionHostFilters.Any(x => x.IsSelected);
			if (ShowToolExtensions != hasSelectedHost)
			{
				ShowToolExtensions = hasSelectedHost;
			}
			else
			{
				ApplyFilter();
			}
			UpdateActiveFilters();
		}

		void UpdateActiveFilters()
		{
			ActiveFilters.Clear();
			if (SelectedStatusIndex == 1)
			{
				ActiveFilters.Add(new ActiveToolFilter("Installed", "Status", "1"));
			}
			else if (SelectedStatusIndex == 2)
			{
				ActiveFilters.Add(new ActiveToolFilter("Not installed", "Status", "2"));
			}
			if (ShowToolList)
			{
				for (int idx = 1; idx < SourceOptions.Count; idx++)
				{
					if (SourceOptions[idx].IsSelected)
					{
						ActiveFilters.Add(new ActiveToolFilter(SourceOptions[idx].Label, "Source", idx.ToString()));
					}
				}
			}
			if (ShowToolExtensions)
			{
				foreach (ToolExtensionHostFilterItem host in ToolExtensionHostFilters.Where(x => x.IsSelected))
				{
					ActiveFilters.Add(new ActiveToolFilter(host.Label, "Host", host.Host));
				}
			}
			HasActiveFilters = ActiveFilters.Count > 0;
		}

		void UpdateSearchSuggestions(bool openSuggestions = false)
		{
			SearchSuggestions.Clear();
			string search = SearchText.Trim();
			if (search.Length < 2)
			{
				ShowSearchSuggestions = false;
				return;
			}

			// Like the list, a hidden replacement is represented by its UGS card rather than offered as not installed
			foreach (ToolsWindowItemViewModel item in _items.Values.Concat(AdditionalItems)
				.Where(x => x.Name.Contains(search, StringComparison.OrdinalIgnoreCase) && !(_migrations?.IsHiddenReplacement(x.Item) ?? false))
				.OrderBy(x => x.IsMetadataOnly).ThenBy(x => x.Name, StringComparer.OrdinalIgnoreCase)
				.Take(4))
			{
				string detail = MatchesInstalledFilter(item) ? "Installed" : "Not installed";
				GetAdditionalItemDescription(item, ref detail);
				SearchSuggestions.Add(new ToolSearchSuggestion(item.Name, "TOOLS", detail, false, toolItem: item));
			}

			foreach (ToolExtensionItemViewModel item in _toolExtensionRows.Values
				.Where(x => x.ExtensionName.Contains(search, StringComparison.OrdinalIgnoreCase)
					|| x.Keywords.Any(keyword => keyword.Contains(search, StringComparison.OrdinalIgnoreCase)))
				.OrderBy(x => x.ExtensionName, StringComparer.OrdinalIgnoreCase)
				.Take(4))
			{
				SearchSuggestions.Add(new ToolSearchSuggestion(item.ExtensionName, "EXTENSIONS", item.HostLabel, true, item.HostIconImage, extensionItem: item));
			}
			ShowSearchSuggestions = SearchSuggestions.Count > 0 && (openSuggestions || ShowSearchSuggestions);
		}

		void ClearSelectedToolExtensionHostFilters()
		{
			if (!ToolExtensionHostFilters.Any(x => x.IsSelected))
			{
				return;
			}

			_isUpdatingToolExtensionHostFilters = true;
			foreach (ToolExtensionHostFilterItem filterItem in ToolExtensionHostFilters)
			{
				filterItem.IsSelected = false;
			}
			_isUpdatingToolExtensionHostFilters = false;
		}

		void ApplyFilter()
		{
			if (_catalog == null && _toolExtensionCatalog == null)
			{
				return;
			}

			List<ToolsWindowItemViewModel> matched = new List<ToolsWindowItemViewModel>();
			List<ToolExtensionItemViewModel> matchedToolExtensions = new List<ToolExtensionItemViewModel>();
			int toolExtensionCount = 0;

			if (_catalog != null)
			{
				HashSet<ToolsWindowItemViewModel> standIns = new HashSet<ToolsWindowItemViewModel>();
				foreach (IToolCatalogItem item in _catalog.Items)
				{
					if (_items.TryGetValue(item, out ToolsWindowItemViewModel? itemViewModel) && MatchesSearch(itemViewModel) && MatchesSource(item) && MatchesInstalledMode(itemViewModel))
					{
						// A replacement stays hidden while UGS still has the tool installed, so each tool shows one card. When the replacement
						// is what matches the filters, its UGS card stands in for it rather than both disappearing.
						if (_migrations?.FindHidingEntry(item) is ToolMigrationEntry hiding)
						{
							IToolCatalogItem? ugsItem = _catalog.Items.FirstOrDefault(candidate => candidate.Id == hiding.UgsToolId && candidate.Source?.Kind == ToolSourceKind.UnrealGameSync);
							if (ugsItem != null && _items.TryGetValue(ugsItem, out ToolsWindowItemViewModel? ugsViewModel))
							{
								standIns.Add(ugsViewModel);
							}
						}
						else
						{
							matched.Add(itemViewModel);
						}
					}
				}
				matched.AddRange(standIns.Where(standIn => !matched.Contains(standIn)));
			}
			AddAdditionalItems(matched);

			foreach (ToolExtensionItemViewModel extensionViewModel in _toolExtensionRows.Values)
			{
				if (MatchesToolExtensionSearch(extensionViewModel) && MatchesToolExtensionHost(extensionViewModel))
				{
					toolExtensionCount++;
					if (ShowToolExtensions || _toolExtensionsPrepared)
					{
						if (MatchesToolExtensionInstalledMode(extensionViewModel))
						{
							matchedToolExtensions.Add(extensionViewModel);
						}
					}
				}
			}

			matched.Sort((a, b) =>
			{
				int groupCompare = GetSortGroup(a).CompareTo(GetSortGroup(b));
				if (groupCompare != 0)
				{
					return groupCompare;
				}

				int nameCompare = CompareDisplayNames(a.Name, b.Name);
				if (nameCompare != 0)
				{
					return nameCompare;
				}

				return StringComparer.OrdinalIgnoreCase.Compare(a.Item.Id.ToString(), b.Item.Id.ToString());
			});

			HashSet<ToolsWindowItemViewModel> visibleItems = new HashSet<ToolsWindowItemViewModel>(matched);
			foreach (ToolsWindowItemViewModel itemViewModel in _items.Values)
			{
				if (!ShowToolList || !visibleItems.Contains(itemViewModel))
				{
					itemViewModel.IsSelected = false;
				}
			}

			if (!FilteredItems.SequenceEqual(matched))
			{
				FilteredItems.Clear();
				foreach (ToolsWindowItemViewModel itemViewModel in matched)
				{
					FilteredItems.Add(itemViewModel);
				}
			}

			matchedToolExtensions.Sort((a, b) =>
			{
				if (GroupInstalledFirst && SelectedStatusIndex == 0)
				{
					int installedCompare = b.MatchesInstalledFilter.CompareTo(a.MatchesInstalledFilter);
					if (installedCompare != 0)
					{
						return installedCompare;
					}
				}

				int nameCompare = CompareDisplayNames(a.ExtensionName, b.ExtensionName);
				if (nameCompare != 0)
				{
					return nameCompare;
				}

				int idCompare = StringComparer.OrdinalIgnoreCase.Compare(a.ExtensionIdText, b.ExtensionIdText);
				if (idCompare != 0)
				{
					return idCompare;
				}

				int hostCompare = StringComparer.OrdinalIgnoreCase.Compare(a.HostKey, b.HostKey);
				if (hostCompare != 0)
				{
					return hostCompare;
				}

				return StringComparer.OrdinalIgnoreCase.Compare(a.ToolName, b.ToolName);
			});

			if (!FilteredToolExtensions.SequenceEqual(matchedToolExtensions))
			{
				FilteredToolExtensions.Clear();
				foreach (ToolExtensionItemViewModel extensionViewModel in matchedToolExtensions)
				{
					FilteredToolExtensions.Add(extensionViewModel);
				}
			}

			NotifyToolSelectionChanged();
			ToolExtensionCount = toolExtensionCount;
			ShowResults = ShowToolList && FilteredItems.Count > 0;
			ShowNoResults = ShowToolList && FilteredItems.Count == 0 && !IsCatalogLoading && !ShowCatalogStatus;
			ShowToolExtensionResults = ShowToolExtensions && FilteredToolExtensions.Count > 0;
			ShowNoToolExtensions = ShowToolExtensions && _hasCompletedInitialToolExtensionRefresh && FilteredToolExtensions.Count == 0;
			ScheduleToolExtensionStateRefresh();
			NotifyCatalogRefreshPresentation();
		}

		void ScheduleToolExtensionStateRefresh()
		{
			if (_toolExtensionRows.Count == 0 || _toolExtensionStateRefreshQueued)
			{
				return;
			}

			_toolExtensionStateRefreshQueued = true;
			Dispatcher.UIThread.Post(() =>
			{
				if (_disposed)
				{
					_toolExtensionStateRefreshQueued = false;
					return;
				}

				if (!_toolExtensionsPrepared)
				{
					_toolExtensionsPrepared = true;
					ApplyFilter();
				}
				_toolExtensionStateRefreshQueued = false;
				foreach (ToolExtensionItemViewModel extensionViewModel in _toolExtensionRows.Values.ToArray())
				{
					extensionViewModel.EnsureStateRefreshStarted();
				}
			}, DispatcherPriority.Background);
		}

		void DisposeToolExtensionRows()
		{
			foreach (ToolExtensionItemViewModel extensionViewModel in _toolExtensionRows.Values)
			{
				extensionViewModel.PropertyChanged -= OnToolExtensionRowPropertyChanged;
				extensionViewModel.Dispose();
			}
			_toolExtensionRows.Clear();
			FilteredToolExtensions.Clear();
		}

		static string CreateToolExtensionRowKey(ToolExtensionInfo extension)
		{
			if (extension.ToolDir == null)
			{
				return String.Join(
					"\u001f",
					"remote",
					extension.SourceName ?? extension.ToolName,
					extension.Host,
					extension.Kind,
					extension.Id,
					extension.Profile ?? String.Empty,
					GetParameterValue(extension.Parameters, "marketplaceName"));
			}

			return String.Join(
				"\u001f",
				extension.ToolId.ToString(),
				extension.ToolDir.FullName,
				extension.Host,
				extension.Kind,
				extension.Id,
				extension.DisplayName,
				extension.Description ?? String.Empty,
				extension.Icon ?? String.Empty,
				extension.Policy,
				extension.Management,
				extension.Version ?? String.Empty,
				extension.Profile ?? String.Empty,
				extension.SourcePath ?? String.Empty,
				extension.SetupUrl ?? String.Empty,
				extension.SupportUrl ?? String.Empty,
				CreateParametersKey(extension.Parameters));
		}

		static string GetParameterValue(IReadOnlyDictionary<string, string> parameters, string key)
			=> parameters.TryGetValue(key, out string? value) ? value : String.Empty;

		static string CreateParametersKey(IReadOnlyDictionary<string, string> parameters)
			=> String.Join(
				"\u001e",
				parameters
					.OrderBy(x => x.Key, StringComparer.OrdinalIgnoreCase)
					.Select(x => $"{x.Key}\u001d{x.Value}"));

		bool MatchesSearch(ToolsWindowItemViewModel item)
		{
			if (String.IsNullOrWhiteSpace(SearchText))
			{
				return true;
			}
			if (item.Name.Contains(SearchText, StringComparison.OrdinalIgnoreCase))
			{
				return true;
			}
			if (item.Name.Replace(" ", "", StringComparison.Ordinal).Contains(SearchText.Replace(" ", "", StringComparison.Ordinal), StringComparison.OrdinalIgnoreCase))
			{
				return true;
			}
			if (item.Description.Contains(SearchText, StringComparison.OrdinalIgnoreCase))
			{
				return true;
			}
			return MatchesMetadataSearch(item);
		}

		bool MatchesToolExtensionSearch(ToolExtensionItemViewModel item)
		{
			if (String.IsNullOrWhiteSpace(SearchText))
			{
				return true;
			}

			string normalizedSearch = SearchText.Replace(" ", "", StringComparison.Ordinal);
			return MatchesToolExtensionSearchText(item.ExtensionName, normalizedSearch)
				|| MatchesToolExtensionSearchText(item.ToolName, normalizedSearch)
				|| MatchesToolExtensionSearchText(item.HostLabel, normalizedSearch)
				|| MatchesToolExtensionSearchText(item.KindLabel, normalizedSearch)
				|| item.Keywords.Any(keyword => MatchesToolExtensionSearchText(keyword, normalizedSearch))
				|| MatchesMetadataSearch(item);
		}

		static bool MatchesToolExtensionSearchText(string text, string normalizedSearch)
		{
			if (text.Contains(normalizedSearch, StringComparison.OrdinalIgnoreCase))
			{
				return true;
			}
			return text.Replace(" ", "", StringComparison.Ordinal).Contains(normalizedSearch, StringComparison.OrdinalIgnoreCase);
		}

		bool MatchesSource(IToolCatalogItem item)
		{
			ToolSourceInfo? source = ToolsWindowItemViewModel.GetDisplaySource(item);
			bool hasSelectedSource = false;
			for (int idx = 1; idx < SourceOptions.Count && idx < _sourceFilters.Count; idx++)
			{
				if (SourceOptions[idx].IsSelected)
				{
					hasSelectedSource = true;
					SourceFilterEntry filter = _sourceFilters[idx];
					if (filter.IsMetadataSource)
					{
						if (MatchesMetadataSource(item))
						{
							return true;
						}
						continue;
					}
					if (source != null && source.Kind == filter.Kind
						&& (filter.Detail == null || String.Equals(source.Detail, filter.Detail, StringComparison.OrdinalIgnoreCase)))
					{
						return true;
					}
				}
			}
			return !hasSelectedSource;
		}

		bool MatchesToolExtensionHost(ToolExtensionItemViewModel item)
		{
			bool hasSelectedFilter = false;
			foreach (ToolExtensionHostFilterItem filterItem in ToolExtensionHostFilters)
			{
				if (filterItem.IsSelected)
				{
					hasSelectedFilter = true;
					if (String.Equals(item.HostKey, filterItem.Host, StringComparison.OrdinalIgnoreCase))
					{
						return true;
					}
				}
			}
			return !hasSelectedFilter;
		}

		bool MatchesToolExtensionInstalledMode(ToolExtensionItemViewModel item)
			=> SelectedStatusIndex == 0 || item.MatchesInstalledFilter == (SelectedStatusIndex == 1);

		static bool MatchesInstalledFilter(ToolsWindowItemViewModel item)
		{
			return item.Category == ToolItemCategory.Installed || item.Category == ToolItemCategory.UpdateAvailable;
		}

		bool MatchesInstalledMode(ToolsWindowItemViewModel item)
		{
			bool isInstalled = MatchesInstalledFilter(item);
			if (ShowInstalledOnly)
			{
				return isInstalled;
			}
			if (SelectedStatusIndex == 2)
			{
				return !isInstalled;
			}
			return _hasCompletedInitialRefresh || !isInstalled || item.Item.Current != null;
		}

		int CompareDisplayNames(string first, string second)
		{
			return SelectedSortIndex == 1
				? StringComparer.OrdinalIgnoreCase.Compare(second, first)
				: StringComparer.OrdinalIgnoreCase.Compare(first, second);
		}

		int GetSortGroup(ToolsWindowItemViewModel item)
		{
			if (SelectedStatusIndex != 0 || !GroupInstalledFirst)
			{
				return 0;
			}
			return MatchesInstalledFilter(item) ? 0 : 1;
		}
	}
}
