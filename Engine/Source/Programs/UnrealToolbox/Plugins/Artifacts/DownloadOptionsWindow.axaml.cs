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

		public DownloadOptionsWindow(string? artifactFile, IHordeClientProvider? hordeClientProvider)
		{
			InitializeComponent();

			_viewModel = new DownloadOptionsViewModel(this, hordeClientProvider);
			_viewModel.InputFile = artifactFile;

			DataContext = _viewModel;
		}

		public async Task SelectInputFileAsync()
		{
			await _viewModel.SelectInputFileAsync();
		}

		void Start_Click(object? sender, RoutedEventArgs args)
		{
			DownloadOptions? options;
			try
			{
				options = _viewModel.GetDownloadOptions();
			}
			catch (Exception ex)
			{
				_viewModel.ErrorMessage = $"Unable to read artifact descriptor from {_viewModel.InputFile}: {ex.Message}";
				return;
			}

			if (options == null)
			{
				_viewModel.ErrorMessage = $"Unable to read artifact descriptor from {_viewModel.InputFile}";
				return;
			}

			_result.TrySetResult(options);
			Close();
		}

		void Cancel_Click(object? sender, RoutedEventArgs args)
		{
			_result.TrySetResult(null);
			Close();
		}
	}
}