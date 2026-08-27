// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Input.Platform;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolsView : UserControl, IDisposable
	{
		readonly IToolCatalog? _catalog;
		readonly IToolLaunchSettingsService? _launchSettingsService;
		readonly ToolsWindowViewModel? _viewModel;
		readonly ILogger<ToolsView>? _logger;
		readonly JsonConfig<GeneralSettings>? _generalSettings;
		Window? _ownerWindow;
		bool _hasRequestedInitialUpdate;

		public ToolsView()
			: this(null!)
		{ }

		public ToolsView(IServiceProvider serviceProvider)
		{
			InitializeComponent();
			ConfigureRestrictedIcons();

			if (serviceProvider != null)
			{
				_catalog = serviceProvider.GetRequiredService<IToolCatalog>();
				_launchSettingsService = serviceProvider.GetRequiredService<IToolLaunchSettingsService>();
				IToolExtensionManager toolExtensionManager = serviceProvider.GetRequiredService<IToolExtensionManager>();
				IToolExtensionCatalog? toolExtensionCatalog = serviceProvider.GetService<IToolExtensionCatalog>();
				IToolboxTelemetry telemetry = serviceProvider.GetRequiredService<IToolboxTelemetry>();
				ToolboxTelemetryEventBuilder telemetryEventBuilder = serviceProvider.GetRequiredService<ToolboxTelemetryEventBuilder>();
				JsonConfig<ToolsSettings> settings = serviceProvider.GetRequiredService<JsonConfig<ToolsSettings>>();
				_generalSettings = serviceProvider.GetService<JsonConfig<GeneralSettings>>();
				_logger = serviceProvider.GetService<ILogger<ToolsView>>();
				ILogger<ToolsWindowViewModel> viewModelLogger = serviceProvider.GetRequiredService<ILogger<ToolsWindowViewModel>>();
				IHordeClientProvider? hordeClientProvider = serviceProvider.GetService<IHordeClientProvider>();
				ToolNoticeService? notices = serviceProvider.GetService<ToolNoticeService>();
				_viewModel = new ToolsWindowViewModel(_catalog, toolExtensionManager, toolExtensionCatalog, telemetry, telemetryEventBuilder, settings, viewModelLogger, ShowManagedToolInstallDialogAsync, hordeClientProvider, notices);
				DataContext = _viewModel;
			}

			AttachedToVisualTree += OnAttachedToVisualTree;
			DetachedFromVisualTree += OnDetachedFromVisualTree;
		}

		partial void ConfigureRestrictedIcons();

		void OnAttachedToVisualTree(object? sender, Avalonia.VisualTreeAttachmentEventArgs e)
		{
			if (_ownerWindow != null)
			{
				_ownerWindow.Deactivated -= OnOwnerWindowDeactivated;
			}
			_ownerWindow = TopLevel.GetTopLevel(this) as Window;
			if (_ownerWindow != null)
			{
				_ownerWindow.Deactivated += OnOwnerWindowDeactivated;
			}

			// Only request an update on first attach. Re-attaching (e.g. switching back to the
			// Tools tab) would otherwise cancel any in-flight marketplace poll via ToolCatalog's
			// update-event watcher, producing an exception storm and a UI hitch.
			if (!_hasRequestedInitialUpdate)
			{
				_hasRequestedInitialUpdate = true;
				_catalog?.RequestUpdate();
			}
		}

		void OnDetachedFromVisualTree(object? sender, Avalonia.VisualTreeAttachmentEventArgs e)
		{
			if (_ownerWindow != null)
			{
				_ownerWindow.Deactivated -= OnOwnerWindowDeactivated;
				_ownerWindow = null;
			}
		}

		void OnOwnerWindowDeactivated(object? sender, EventArgs e)
		{
			if (DataContext is ToolsWindowViewModel viewModel)
			{
				viewModel.ShowSearchSuggestions = false;
			}
		}

		public void FocusSearch()
		{
			_searchBox.Focus();
		}

		void OnClearSearchClick(object? sender, RoutedEventArgs e)
		{
			if (DataContext is ToolsWindowViewModel viewModel)
			{
				viewModel.SearchText = String.Empty;
				_searchBox.Focus();
			}
		}

		void OnSearchSuggestionClick(object? sender, RoutedEventArgs e)
		{
			if (sender is Control control && control.DataContext is ToolSearchSuggestion suggestion && DataContext is ToolsWindowViewModel viewModel)
			{
				viewModel.ApplySearchSuggestion(suggestion);
			}
		}

		void OnRemoveFilterClick(object? sender, RoutedEventArgs e)
		{
			if (sender is Control control && control.DataContext is ActiveToolFilter filter && DataContext is ToolsWindowViewModel viewModel)
			{
				viewModel.RemoveFilter(filter);
			}
		}

		void OnClearFiltersClick(object? sender, RoutedEventArgs e)
		{
			if (DataContext is ToolsWindowViewModel viewModel)
			{
				viewModel.ClearFilters();
			}
		}

		async void OnGridTileTappedAsync(object? sender, TappedEventArgs e)
		{
			if (sender is not Border border || border.DataContext is not ToolsWindowItemViewModel item)
			{
				return;
			}

			// Ignore taps that originated from a child Button (e.g. pin or status badge)
			for (Control? v = e.Source as Control; v != null && v != border; v = v.Parent as Control)
			{
				if (v is Button)
				{
					return;
				}
			}

			try
			{
				if (item.ShowSecondaryBadge)
				{
					border.Opacity = 0.4;
					try
					{
						item.SecondaryBadgeCommand();
					}
					finally
					{
						DispatcherTimer.RunOnce(() => border.Opacity = 1.0, TimeSpan.FromMilliseconds(600));
					}
				}
				else
				{
					border.IsHitTestVisible = false;
					try
					{
						await item.StatusBadgeCommandAsync();
					}
					finally
					{
						border.IsHitTestVisible = true;
					}
				}
			}
			catch (OperationCanceledException ex)
			{
				_logger?.LogDebug(ex, "Tool status action was cancelled for {ToolId}", item.Item.Id);
			}
			catch (Exception ex)
			{
				_logger?.LogError(ex, "Failed to run tool status action for {ToolId}", item.Item.Id);
			}
		}

		internal async Task<ManagedToolInstallRequest?> ShowManagedToolInstallDialogAsync(IToolCatalogItem item)
		{
			string? globalRoot = _generalSettings?.Current.ManagedToolsRoot;
			if (String.IsNullOrWhiteSpace(globalRoot))
			{
				globalRoot = ToolCatalog.GetToolsDir().FullName;
			}

			string? initialRoot = item.ManagedToolsRoot;
			if (String.IsNullOrWhiteSpace(initialRoot))
			{
				initialRoot = globalRoot;
			}
			if (_generalSettings?.Current.AlwaysUseGlobalManagedToolsRoot == true)
			{
				return new ManagedToolInstallRequest(initialRoot);
			}

			Window? owner = TopLevel.GetTopLevel(this) as Window;
			if (owner == null)
			{
				_logger?.LogWarning("Cannot show the managed tool install dialog because the tools view has no window owner.");
				return null;
			}

			return await ManagedToolInstallDialog.ShowAsync(owner, item, initialRoot, globalRoot: globalRoot, logger: _logger);
		}

		void OnListViewClick(object? sender, RoutedEventArgs e)
		{
			if (_viewModel != null)
			{
				_viewModel.IsGridView = false;
			}
		}

		void OnGridViewClick(object? sender, RoutedEventArgs e)
		{
			if (_viewModel != null)
			{
				_viewModel.IsGridView = true;
			}
		}

		void OnRefreshClick(object? sender, RoutedEventArgs e)
		{
			if (DataContext is ToolsWindowViewModel viewModel)
			{
				viewModel.Refresh();
			}
		}

		void OnExpandCollapseClick(object? sender, RoutedEventArgs e)
		{
			if (sender is Control control && control.DataContext is ToolsWindowItemViewModel item)
			{
				item.ToggleProfileExpansion();
			}
		}

		void OnProfileRunClick(object? sender, RoutedEventArgs e)
		{
			if (sender is Control control && control.DataContext is ProfileItemViewModel profile)
			{
				profile.Run();
			}
		}

		void OnProfileTileTapped(object? sender, TappedEventArgs e)
		{
			if (sender is Border border && border.DataContext is ProfileItemViewModel profile)
			{
				// Ignore taps that originated from a child Button (e.g. Run button)
				for (Control? v = e.Source as Control; v != null && v != border; v = v.Parent as Control)
				{
					if (v is Button)
					{
						return;
					}
				}

				profile.Run();
			}
		}

		async void OnToolNoticeClickAsync(object? sender, RoutedEventArgs e)
		{
			e.Handled = true;
			if (TryGetToolItem(sender, out ToolsWindowItemViewModel item) && item.Notice is ToolNotice notice && TopLevel.GetTopLevel(this) is Window owner)
			{
				try
				{
					await ToolNoticeDialog.ShowAsync(owner, item.Name, notice);
				}
				catch (Exception ex)
				{
					_logger?.LogWarning(ex, "Unable to show the notice for tool {ToolId}", item.Item.Id);
				}
			}
		}

		async void OnAdditionalArgumentsClickAsync(object? sender, RoutedEventArgs e)
		{
			await RunAdditionalArgumentsEditorAsync(async () =>
			{
				if (TryGetToolItem(sender, out ToolsWindowItemViewModel item) && _launchSettingsService != null)
				{
					AdditionalArgumentsWindow editor = new AdditionalArgumentsWindow(_launchSettingsService, item.Item.Id, item.Name, _logger);

					Window? parentWindow = TopLevel.GetTopLevel(this) as Window;
					if (parentWindow != null)
					{
						await editor.ShowDialog(parentWindow);
					}
					else
					{
						editor.Show();
					}
				}
			});
		}

		internal async Task RunAdditionalArgumentsEditorAsync(Func<Task> showEditorAsync)
		{
			try
			{
				await showEditorAsync();
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Failed to show the additional arguments editor: {Message}", ex.Message);
			}
		}

		static bool TryGetToolItem(object? sender, out ToolsWindowItemViewModel item)
		{
			item = null!;
			for (Control? control = sender as Control; control != null; control = control.Parent as Control)
			{
				if (control.DataContext is ToolsWindowItemViewModel toolItem)
				{
					item = toolItem;
					return true;
				}
			}
			return false;
		}

		async void OnCopyToolExtensionIdClickAsync(object? sender, RoutedEventArgs e)
		{
			if (TryGetToolExtensionItem(sender, out ToolExtensionItemViewModel item))
			{
				await CopyToClipboardAsync(item.ExtensionIdText);
			}
		}

		async void OnCopyToolExtensionLinkClickAsync(object? sender, RoutedEventArgs e)
		{
			if (TryGetToolExtensionItem(sender, out ToolExtensionItemViewModel item))
			{
				await CopyToClipboardAsync(item.CopyLinkText);
			}
		}

		static bool TryGetToolExtensionItem(object? sender, out ToolExtensionItemViewModel item)
		{
			item = null!;
			for (Control? control = sender as Control; control != null; control = control.Parent as Control)
			{
				if (control.DataContext is ToolExtensionItemViewModel toolExtensionItem)
				{
					item = toolExtensionItem;
					return true;
				}
			}
			return false;
		}

		async Task CopyToClipboardAsync(string? text)
		{
			if (String.IsNullOrWhiteSpace(text))
			{
				return;
			}

			TopLevel? topLevel = TopLevel.GetTopLevel(this);
			if (topLevel?.Clipboard != null)
			{
				try
				{
					await topLevel.Clipboard.SetTextAsync(text);
				}
				catch (Exception ex)
				{
					_logger?.LogWarning(ex, "Failed to copy tool extension text to clipboard: {Message}", ex.Message);
				}
			}
		}

		public void SelectSourceFilter(ToolSourceKind kind)
		{
			_viewModel?.SelectSourceFilter(kind);
		}

		public void Dispose()
		{
			_viewModel?.Dispose();
		}
	}
}
