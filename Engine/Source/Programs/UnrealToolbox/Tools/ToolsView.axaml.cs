// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using Avalonia.Controls.Presenters;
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
		readonly ToolsWindowViewModel? _viewModel;
		readonly ILogger<ToolsView>? _logger;
		bool _hasRequestedInitialUpdate;

		public ToolsView()
			: this(null!)
		{ }

		public ToolsView(IServiceProvider serviceProvider)
		{
			InitializeComponent();

			if (serviceProvider != null)
			{
				_catalog = serviceProvider.GetRequiredService<IToolCatalog>();
				IToolExtensionManager toolExtensionManager = serviceProvider.GetRequiredService<IToolExtensionManager>();
				IToolExtensionCatalog? toolExtensionCatalog = serviceProvider.GetService<IToolExtensionCatalog>();
				IToolboxTelemetry telemetry = serviceProvider.GetRequiredService<IToolboxTelemetry>();
				ToolboxTelemetryEventBuilder telemetryEventBuilder = serviceProvider.GetRequiredService<ToolboxTelemetryEventBuilder>();
				_logger = serviceProvider.GetService<ILogger<ToolsView>>();
				_viewModel = new ToolsWindowViewModel(_catalog, toolExtensionManager, toolExtensionCatalog, telemetry, telemetryEventBuilder);
				DataContext = _viewModel;
			}

			AttachedToVisualTree += OnAttachedToVisualTree;
		}

		void OnAttachedToVisualTree(object? sender, Avalonia.VisualTreeAttachmentEventArgs e)
		{
			// Only request an update on first attach. Re-attaching (e.g. switching back to the
			// Tools tab) would otherwise cancel any in-flight marketplace poll via ToolCatalog's
			// update-event watcher, producing an exception storm and a UI hitch.
			if (!_hasRequestedInitialUpdate)
			{
				_hasRequestedInitialUpdate = true;
				_catalog?.RequestUpdate();
			}
		}

		public void FocusSearch()
		{
			_searchBox.Focus();
		}

		void OnGridTileTapped(object? sender, TappedEventArgs e)
		{
			if (sender is Border border && border.DataContext is ToolsWindowItemViewModel item)
			{
				// Ignore taps that originated from a child Button (e.g. pin or status badge)
				for (Control? v = e.Source as Control; v != null && v != border; v = v.Parent as Control)
				{
					if (v is Button)
					{
						return;
					}
				}

				if (item.ShowSecondaryBadge)
				{
					border.Opacity = 0.4;
					item.SecondaryBadgeCommand();
					DispatcherTimer.RunOnce(() => border.Opacity = 1.0, TimeSpan.FromMilliseconds(600));
				}
				else
				{
					item.StatusBadgeCommand();
				}
			}
		}

		void OnTilePointerEntered(object? sender, PointerEventArgs e)
		{
			if (sender is Control control)
			{
				for (Control? parent = control.Parent as Control; parent != null; parent = parent.Parent as Control)
				{
					if (parent is ContentPresenter cp)
					{
						cp.ZIndex = 100;
						break;
					}
				}
			}
		}

		void OnTilePointerExited(object? sender, PointerEventArgs e)
		{
			if (sender is Control control)
			{
				for (Control? parent = control.Parent as Control; parent != null; parent = parent.Parent as Control)
				{
					if (parent is ContentPresenter cp)
					{
						cp.ZIndex = 0;
						break;
					}
				}
			}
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

		void OnRefreshToolExtensionsClick(object? sender, RoutedEventArgs e)
		{
			_viewModel?.RefreshToolExtensions();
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
