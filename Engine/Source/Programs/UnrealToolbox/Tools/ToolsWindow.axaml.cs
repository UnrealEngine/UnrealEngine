// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Microsoft.Extensions.DependencyInjection;

namespace UnrealToolbox
{
	partial class ToolsWindow : Window, IDisposable
	{
		readonly IToolCatalog? _catalog;
		readonly ToolsWindowViewModel? _viewModel;

		public ToolsWindow()
			: this(null!)
		{ }

		public ToolsWindow(IServiceProvider serviceProvider)
		{
			InitializeComponent();

			if (serviceProvider != null)
			{
				_catalog = serviceProvider.GetRequiredService<IToolCatalog>();
				_viewModel = new ToolsWindowViewModel(_catalog);
				DataContext = _viewModel;
			}
		}

		protected override void OnOpened(EventArgs e)
		{
			base.OnOpened(e);
			_searchBox.Focus();
			_catalog?.RequestUpdate();
		}

		void OnGridTileTapped(object? sender, TappedEventArgs e)
		{
			if (sender is Border border && border.DataContext is ToolsWindowItemViewModel item)
			{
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
