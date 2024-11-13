// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using Avalonia.Interactivity;

namespace UnrealToolbox.Plugins.Artifacts
{
	partial class DownloadOptionsWindow : Window
	{
		readonly DownloadOptionsViewModel _viewModel;
		readonly TaskCompletionSource<DownloadOptions?> _result = new TaskCompletionSource<DownloadOptions?>();

		public Task<DownloadOptions?> Result => _result.Task;

		public DownloadOptionsWindow()
			: this(null, null)
		{ }

		public DownloadOptionsWindow(Uri? artifactUrl, IHordeClientProvider? hordeClientProvider)
		{
			_viewModel = new DownloadOptionsViewModel(this, hordeClientProvider);
			_viewModel.ArtifactUrl = artifactUrl;

			DataContext = _viewModel;

			InitializeComponent();
		}

		protected override void OnOpened(EventArgs e)
		{
			base.OnOpened(e);

			if (_viewModel != null && _viewModel.ArtifactUrl != null)
			{
				_ = _viewModel.RefreshArtifactAsync();
			}
		}

		public async Task SelectInputFileAsync()
		{
			await _viewModel.SelectInputFileAsync();
		}

		void Start_Click(object? sender, RoutedEventArgs args)
		{
			DownloadOptions? options = _viewModel.GetDownloadOptions();
			if (options != null)
			{
				_result.TrySetResult(options);
				Close();
			}
		}

		void Cancel_Click(object? sender, RoutedEventArgs args)
		{
			_result.TrySetResult(null);
			Close();
		}
	}
}