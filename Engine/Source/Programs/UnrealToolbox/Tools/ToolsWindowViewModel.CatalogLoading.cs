// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Threading;

namespace UnrealToolbox
{
	partial class ToolsWindowViewModel
	{
		ToolCatalogRefreshState? CatalogRefreshState => (_catalog as IToolCatalogRefreshState)?.RefreshState;
		bool IsToolCatalogRefreshing => CatalogRefreshState is ToolCatalogRefreshState state
			? state.IsRefreshing || (state.Result == null && !state.IsCancelled && !_hasCompletedInitialRefresh)
			: _catalog != null && (IsRefreshing || !_hasCompletedInitialRefresh);

		public bool IsCatalogRefreshing => IsToolCatalogRefreshing || IsMetadataRefreshing;
		public bool IsCatalogLoading => ShowToolList && IsCatalogRefreshing && (_catalog?.Items.Count ?? 0) == 0 && FilteredItems.Count == 0;
		public bool ShowCatalogStatus => !IsCatalogRefreshing && (CatalogRefreshState?.IsCancelled == true
			|| CatalogRefreshState?.Result is ToolCatalogRefreshResult.AuthenticationRequired or ToolCatalogRefreshResult.Failed or ToolCatalogRefreshResult.Unavailable
			|| !String.IsNullOrWhiteSpace(_catalog?.RefreshError));

		public string CatalogStatusTitle => CatalogRefreshState?.IsCancelled == true ? "Catalog refresh cancelled"
			: CatalogRefreshState?.Result switch
			{
				ToolCatalogRefreshResult.AuthenticationRequired => "Sign in to load tools",
				ToolCatalogRefreshResult.Unavailable => "Connect a marketplace",
				_ => "Some sources could not be refreshed",
			};

		public string CatalogStatusMessage => !String.IsNullOrWhiteSpace(_catalog?.RefreshError) ? _catalog.RefreshError
			: CatalogRefreshState?.IsCancelled == true ? "Refresh the catalog to try again."
			: CatalogRefreshState?.Result switch
			{
				ToolCatalogRefreshResult.AuthenticationRequired => "Open Settings and sign in to the tool source. Then refresh the catalog.",
				ToolCatalogRefreshResult.Unavailable => "Open Settings to connect a tool marketplace.",
				_ => (_catalog?.Items.Count ?? 0) > 0
					? "Your existing tools are available. Refresh the catalog to try again."
					: "Check the tool source connection in Settings. Then refresh the catalog.",
			};

		public string CatalogEmptyTitle => HasSearchText || HasActiveFilters ? "No tools match." : "No tools yet.";
		public string CatalogEmptyMessage => HasSearchText || HasActiveFilters ? "Try another search or clear your filters."
			: AdditionalItems.Count > 0 ? AdditionalItemsHint
			: CatalogRefreshState?.Result == ToolCatalogRefreshResult.Success ? "Your connected sources returned no tools."
			: "Connect a tool marketplace in Settings.";

		void InitializeCatalogRefreshState()
		{
			if (_catalog is IToolCatalogRefreshState refreshState)
			{
				refreshState.OnRefreshStateChanged += OnCatalogRefreshStateChanged;
			}
			OnCatalogRefreshStateChanged();
		}

		void DisposeCatalogRefreshState()
		{
			if (_catalog is IToolCatalogRefreshState refreshState)
			{
				refreshState.OnRefreshStateChanged -= OnCatalogRefreshStateChanged;
			}
		}

		void OnCatalogRefreshStateChanged()
		{
			if (!Dispatcher.UIThread.CheckAccess())
			{
				Dispatcher.UIThread.Post(OnCatalogRefreshStateChanged);
				return;
			}
			if (_disposed)
			{
				return;
			}
			if (_catalog is IToolCatalogRefreshState && !ShowToolExtensions)
			{
				IsRefreshing = IsToolCatalogRefreshing;
			}
			ApplyFilter();
			NotifyCatalogRefreshPresentation();
		}

		partial void OnIsRefreshingChanged(bool value) => NotifyCatalogRefreshPresentation();

		void NotifyCatalogRefreshPresentation()
		{
			OnPropertyChanged(nameof(IsCatalogRefreshing));
			OnPropertyChanged(nameof(IsCatalogLoading));
			OnPropertyChanged(nameof(ShowCatalogStatus));
			OnPropertyChanged(nameof(CatalogStatusTitle));
			OnPropertyChanged(nameof(CatalogStatusMessage));
			OnPropertyChanged(nameof(CatalogEmptyTitle));
			OnPropertyChanged(nameof(CatalogEmptyMessage));
		}
	}
}
