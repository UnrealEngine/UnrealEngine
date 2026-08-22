// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.ObjectModel;
using System.ComponentModel;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	class SourceOptionItem
	{
		public string Label { get; }
		public IBrush? Brush { get; }
		public bool ShowBadge { get; }

		public SourceOptionItem(string label, IBrush? brush)
		{
			Label = label;
			Brush = brush;
			ShowBadge = brush != null;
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
		record class SourceFilterEntry(string Label, ToolSourceKind? Kind, string? Detail, IBrush? Brush);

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
		readonly Dictionary<IToolCatalogItem, ToolsWindowItemViewModel> _items = new Dictionary<IToolCatalogItem, ToolsWindowItemViewModel>();
		readonly Dictionary<string, ToolExtensionItemViewModel> _toolExtensionRows = new Dictionary<string, ToolExtensionItemViewModel>(StringComparer.OrdinalIgnoreCase);
		readonly HashSet<IToolCatalogItem> _subscribedItems = new HashSet<IToolCatalogItem>();
		readonly List<SourceFilterEntry> _sourceFilters = new List<SourceFilterEntry>();
		bool _hasCompletedInitialRefresh = true;
		bool _hasCompletedInitialToolExtensionRefresh = true;
		bool _toolExtensionStateRefreshQueued;
		bool _isUpdatingToolExtensionHostFilters;
		bool _disposed;

		public ObservableCollection<ToolsWindowItemViewModel> FilteredItems { get; } = new ObservableCollection<ToolsWindowItemViewModel>();
		public ObservableCollection<object> FlattenedGridItems { get; } = new ObservableCollection<object>();
		public ObservableCollection<SourceOptionItem> SourceOptions { get; } = new ObservableCollection<SourceOptionItem>();
		public ObservableCollection<ToolExtensionItemViewModel> FilteredToolExtensions { get; } = new ObservableCollection<ToolExtensionItemViewModel>();
		public ObservableCollection<ToolExtensionHostFilterItem> ToolExtensionHostFilters { get; } = new ObservableCollection<ToolExtensionHostFilterItem>();

		[ObservableProperty]
		string _searchText = String.Empty;

		[ObservableProperty]
		bool _showInstalledOnly;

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

		partial void OnIsGridViewChanged(bool value)
		{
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

		public ToolsWindowViewModel(IToolCatalog catalog, IToolExtensionManager toolExtensionManager, IToolExtensionCatalog? toolExtensionCatalog, IToolboxTelemetry? telemetry = null, ToolboxTelemetryEventBuilder? telemetryEventBuilder = null, JsonConfig<ToolsSettings>? settings = null, ILogger<ToolsWindowViewModel>? logger = null, ManagedToolInstallDialogDelegate? showInstallDialog = null)
		{
			_catalog = catalog;
			_toolExtensionManager = toolExtensionManager;
			_toolExtensionCatalog = toolExtensionCatalog;
			_settings = settings;
			_logger = logger;
			_telemetry = telemetry;
			_telemetryEventBuilder = telemetryEventBuilder;
			_showInstallDialog = showInstallDialog;
			_showInstalledOnly = settings?.Current.ShowInstalledOnly ?? false;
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
			RefreshItems();
		}

		partial void OnSearchTextChanged(string value)
		{
			ApplyFilter();
		}

		partial void OnShowInstalledOnlyChanged(bool value)
		{
			if (_settings != null)
			{
				bool previousValue = _settings.Current.ShowInstalledOnly;
				try
				{
					_settings.UpdateSettings(new ToolsSettings { ShowInstalledOnly = value });
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidOperationException)
				{
					_logger?.LogWarning(ex, "Unable to persist the Installed filter setting. Restoring the previous value.");
					_showInstalledOnly = previousValue;
					OnPropertyChanged(nameof(ShowInstalledOnly));
				}
			}
			ApplyFilter();
		}

		partial void OnShowToolExtensionsChanged(bool value)
		{
			if (!value)
			{
				ClearSelectedToolExtensionHostFilters();
			}
			UpdateViewModeState();
			ApplyFilter();
		}

		partial void OnSelectedSourceIndexChanged(int value)
		{
			ApplyFilter();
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
			DisposeToolExtensionHostFilters();
			DisposeToolExtensionRows();
			foreach (ToolsWindowItemViewModel item in _items.Values)
			{
				item.OnProfileExpansionChanged -= RebuildFlattenedGridItems;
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
						itemViewModel.OnProfileExpansionChanged -= RebuildFlattenedGridItems;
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
						ToolsWindowItemViewModel itemViewModel = new ToolsWindowItemViewModel(item, _catalog, _showInstallDialog);
						itemViewModel.OnProfileExpansionChanged += RebuildFlattenedGridItems;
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
			ApplyFilter();
		}

		void OnItemSourceMayHaveChanged()
		{
			RebuildToolExtensionRows();
			RebuildSourceOptions();
			RebuildToolExtensionHostFilters();
			ApplyFilter();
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
			RebuildToolExtensionHostFilters();
			ApplyFilter();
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
			if (ShowToolExtensions && e.PropertyName == nameof(ToolExtensionItemViewModel.MatchesInstalledFilter))
			{
				ApplyFilter();
			}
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

			// Remember current selection label so we can restore it after rebuild
			string? previousLabel = (SelectedSourceIndex >= 0 && SelectedSourceIndex < _sourceFilters.Count)
				? _sourceFilters[SelectedSourceIndex].Label
				: null;

			bool hasHorde = false;
			SortedSet<string> githubDetails = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);
			SortedSet<string> ugsDetails = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);
			SortedSet<string> externalDetails = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);

			foreach (IToolCatalogItem item in _catalog.Items)
			{
				ToolSourceInfo? source = item.Source;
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

			_sourceFilters.Clear();
			SourceOptions.Clear();

			_sourceFilters.Add(new SourceFilterEntry(AllSourcesLabel, null, null, null));
			SourceOptions.Add(new SourceOptionItem(AllSourcesLabel, null));

			if (hasHorde)
			{
				_sourceFilters.Add(new SourceFilterEntry("Horde", ToolSourceKind.Horde, null, s_hordeSourceBrush));
				SourceOptions.Add(new SourceOptionItem("Horde", s_hordeSourceBrush));
			}

			foreach (string detail in githubDetails)
			{
				_sourceFilters.Add(new SourceFilterEntry(detail, ToolSourceKind.GitHub, detail, s_githubSourceBrush));
				SourceOptions.Add(new SourceOptionItem(detail, s_githubSourceBrush));
			}

			if (ugsDetails.Count > 0)
			{
				_sourceFilters.Add(new SourceFilterEntry("UnrealGameSync", ToolSourceKind.UnrealGameSync, null, s_ugsSourceBrush));
				SourceOptions.Add(new SourceOptionItem("UnrealGameSync", s_ugsSourceBrush));
			}

			foreach (string detail in externalDetails)
			{
				_sourceFilters.Add(new SourceFilterEntry(detail, ToolSourceKind.External, detail, s_externalSourceBrush));
				SourceOptions.Add(new SourceOptionItem(detail, s_externalSourceBrush));
			}

			UpdateFilterVisibility();

			// Restore previous selection if it still exists
			int restoredIndex = 0;
			if (previousLabel != null)
			{
				for (int idx = 0; idx < _sourceFilters.Count; idx++)
				{
					if (String.Equals(_sourceFilters[idx].Label, previousLabel, StringComparison.Ordinal))
					{
						restoredIndex = idx;
						break;
					}
				}
			}
			SelectedSourceIndex = restoredIndex;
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
			FilteredItems.Clear();
			FilteredToolExtensions.Clear();

			if (_catalog == null && _toolExtensionCatalog == null)
			{
				return;
			}

			List<ToolsWindowItemViewModel> matched = new List<ToolsWindowItemViewModel>();
			List<ToolExtensionItemViewModel> matchedToolExtensions = new List<ToolExtensionItemViewModel>();
			List<ToolExtensionItemViewModel> toolExtensionStateRefreshCandidates = new List<ToolExtensionItemViewModel>();
			int toolExtensionCount = 0;

			if (_catalog != null)
			{
				foreach (IToolCatalogItem item in _catalog.Items)
				{
					if (_items.TryGetValue(item, out ToolsWindowItemViewModel? itemViewModel))
					{
						if (MatchesSearch(itemViewModel) && MatchesSource(item) && MatchesInstalledMode(itemViewModel))
						{
							matched.Add(itemViewModel);
						}
					}
				}
			}

			foreach (ToolExtensionItemViewModel extensionViewModel in _toolExtensionRows.Values)
			{
				if (MatchesToolExtensionSearch(extensionViewModel) && MatchesToolExtensionHost(extensionViewModel))
				{
					toolExtensionCount++;
					toolExtensionStateRefreshCandidates.Add(extensionViewModel);
					if (ShowToolExtensions)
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

				int nameCompare = StringComparer.OrdinalIgnoreCase.Compare(a.Name, b.Name);
				if (nameCompare != 0)
				{
					return nameCompare;
				}

				return StringComparer.OrdinalIgnoreCase.Compare(a.Item.Id.ToString(), b.Item.Id.ToString());
			});

			foreach (ToolsWindowItemViewModel itemViewModel in matched)
			{
				FilteredItems.Add(itemViewModel);
			}

			matchedToolExtensions.Sort((a, b) =>
			{
				int installedCompare = b.MatchesInstalledFilter.CompareTo(a.MatchesInstalledFilter);
				if (installedCompare != 0)
				{
					return installedCompare;
				}

				int nameCompare = StringComparer.OrdinalIgnoreCase.Compare(a.ExtensionName, b.ExtensionName);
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

			foreach (ToolExtensionItemViewModel extensionViewModel in matchedToolExtensions)
			{
				FilteredToolExtensions.Add(extensionViewModel);
			}

			ToolExtensionCount = toolExtensionCount;
			ShowResults = ShowToolList && FilteredItems.Count > 0;
			ShowNoResults = ShowToolList && FilteredItems.Count == 0;
			ShowToolExtensionResults = ShowToolExtensions && FilteredToolExtensions.Count > 0;
			ShowNoToolExtensions = ShowToolExtensions && _hasCompletedInitialToolExtensionRefresh && FilteredToolExtensions.Count == 0;
			ScheduleToolExtensionStateRefresh(toolExtensionStateRefreshCandidates);
			RebuildFlattenedGridItems();
		}

		void RebuildFlattenedGridItems()
		{
			FlattenedGridItems.Clear();
			foreach (ToolsWindowItemViewModel item in FilteredItems)
			{
				FlattenedGridItems.Add(item);
				if (item.ShowProfiles)
				{
					foreach (ProfileItemViewModel profile in item.Profiles)
					{
						FlattenedGridItems.Add(profile);
					}
				}
			}
		}

		void ScheduleToolExtensionStateRefresh(IReadOnlyList<ToolExtensionItemViewModel> candidates)
		{
			if (!ShowToolExtensions || candidates.Count == 0 || _toolExtensionStateRefreshQueued)
			{
				return;
			}

			List<ToolExtensionItemViewModel> candidatesSnapshot = candidates.ToList();
			_toolExtensionStateRefreshQueued = true;
			Dispatcher.UIThread.Post(() =>
			{
				_toolExtensionStateRefreshQueued = false;
				if (_disposed || !ShowToolExtensions)
				{
					return;
				}

				foreach (ToolExtensionItemViewModel extensionViewModel in candidatesSnapshot)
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
			return false;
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
				|| item.Keywords.Any(keyword => MatchesToolExtensionSearchText(keyword, normalizedSearch));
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
			if (SelectedSourceIndex <= 0 || SelectedSourceIndex >= _sourceFilters.Count)
			{
				return true;
			}

			SourceFilterEntry filter = _sourceFilters[SelectedSourceIndex];
			ToolSourceInfo? source = item.Source;
			if (source == null)
			{
				return false;
			}
			if (source.Kind != filter.Kind)
			{
				return false;
			}
			if (filter.Detail != null && !String.Equals(source.Detail, filter.Detail, StringComparison.OrdinalIgnoreCase))
			{
				return false;
			}
			return true;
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
			=> !ShowInstalledOnly || item.MatchesInstalledFilter;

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
			return _hasCompletedInitialRefresh || !isInstalled || item.Item.Current != null;
		}

		int GetSortGroup(ToolsWindowItemViewModel item)
		{
			if (ShowInstalledOnly)
			{
				return 0;
			}
			return MatchesInstalledFilter(item) ? 0 : 1;
		}
	}
}
