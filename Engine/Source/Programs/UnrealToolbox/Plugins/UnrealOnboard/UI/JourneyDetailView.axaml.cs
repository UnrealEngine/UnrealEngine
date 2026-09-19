// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel;
using Avalonia;
using Avalonia.Controls;

namespace UnrealToolbox.Plugins.UnrealOnboard
{
	partial class JourneyDetailView : UserControl
	{
		JourneyViewModel? _viewModel;
		bool _attached;
		bool? _wideLayout;

		public JourneyDetailView()
		{
			InitializeComponent();
			SizeChanged += (_, _) => UpdateSummaryLayout();
			_rawOutput.ScrollChanged += OnLogScrollChanged;
		}

		protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
		{
			base.OnAttachedToVisualTree(e);
			_attached = true;
			BindViewModel();
		}

		protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
		{
			_attached = false;
			BindViewModel();
			base.OnDetachedFromVisualTree(e);
		}

		protected override void OnDataContextChanged(EventArgs e)
		{
			base.OnDataContextChanged(e);
			BindViewModel();
		}

		void BindViewModel()
		{
			if (_viewModel != null)
			{
				_viewModel.PropertyChanged -= OnViewModelChanged;
			}
			_viewModel = _attached ? DataContext as JourneyViewModel : null;
			if (_viewModel != null)
			{
				_viewModel.PropertyChanged += OnViewModelChanged;
			}
			UpdateSummaryLayout();
			FollowLog();
		}

		void OnViewModelChanged(object? sender, PropertyChangedEventArgs e)
		{
			if (e.PropertyName == nameof(JourneyViewModel.HasSummaryCards))
			{
				UpdateSummaryLayout();
			}
			if (e.PropertyName == nameof(JourneyViewModel.IsFollowingLog))
			{
				FollowLog();
			}
		}

		void UpdateSummaryLayout()
		{
			bool wide = Bounds.Width >= 860 && _viewModel?.HasSummaryCards == true;
			if (_viewModel != null)
			{
				_viewModel.IsWideProgressLayout = wide;
			}
			if (_wideLayout == wide)
			{
				return;
			}
			_wideLayout = wide;
			_progressColumns.ColumnDefinitions = new ColumnDefinitions(wide ? "1.5*,*" : "*");
			_progressColumns.RowDefinitions = new RowDefinitions(wide ? "Auto" : "Auto,Auto");
			Grid.SetColumn(_summaryCards, wide ? 1 : 0);
			Grid.SetRow(_summaryCards, wide ? 0 : 1);
			_summaryCards.Margin = wide ? new Thickness(16, 0, 0, 0) : new Thickness(0, 12, 0, 0);
		}

		void OnLogScrollChanged(object? sender, ScrollChangedEventArgs e)
		{
			if (_viewModel?.IsFollowingLog != true)
			{
				return;
			}
			if (e.ExtentDelta.Y != 0 || e.ViewportDelta.Y != 0)
			{
				FollowLog();
			}
			else if (e.OffsetDelta.Y < 0)
			{
				_viewModel.IsFollowingLog = false;
			}
		}

		void FollowLog()
		{
			if (_viewModel?.IsFollowingLog == true)
			{
				_rawOutput.ScrollToEnd();
			}
		}
	}
}
