// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Platform.Storage;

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

		async void OnSaveReadableLogAsync(object? sender, RoutedEventArgs e)
		{
			if (DataContext is not JourneyViewModel journey || TopLevel.GetTopLevel(this) is not TopLevel topLevel)
			{
				return;
			}
			await journey.SaveReadableLogAsync(async () =>
			{
				using IStorageFile? file = await topLevel.StorageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
				{
					Title = "Save readable journey log",
					SuggestedFileName = "onboard-log.txt",
					DefaultExtension = "txt",
					ShowOverwritePrompt = true,
					FileTypeChoices = new[] { new FilePickerFileType("Text log") { Patterns = new[] { "*.txt" } } },
				});
				return file == null ? null : await file.OpenWriteAsync();
			});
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
