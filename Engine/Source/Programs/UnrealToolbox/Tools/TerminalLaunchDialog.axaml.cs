// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Platform.Storage;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class TerminalLaunchDialog : Window, IDisposable
	{
		readonly TerminalLaunchViewModel _viewModel;
		readonly ILogger? _logger;

		public TerminalLaunchDialog(IToolProfileCatalogItem item, ILogger? logger = null, IToolLaunchSettingsService? launchSettings = null)
		{
			InitializeComponent();
			_logger = logger;
			_viewModel = new TerminalLaunchViewModel(item, logger: logger, launchSettings: launchSettings);
			DataContext = _viewModel;
		}

		async void OnBrowseClickAsync(object? sender, RoutedEventArgs e)
		{
			try
			{
				IReadOnlyList<IStorageFolder> folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
				{
					AllowMultiple = false,
					SuggestedStartLocation = await StorageProvider.TryGetFolderFromPathAsync(_viewModel.WorkingDirectory)
				});
				if (folders.Count > 0)
				{
					_viewModel.WorkingDirectory = folders[0].TryGetLocalPath() ?? throw new InvalidOperationException("The selected folder has no local path.");
				}
			}
			catch (OperationCanceledException)
			{
			}
			catch (Exception exception)
			{
				_logger?.LogWarning(exception, "Unable to select the terminal working directory");
				_viewModel.ReportError("Unable to select that folder. Choose an existing local folder.");
			}
		}

		async void OnRunClickAsync(object? sender, RoutedEventArgs e)
		{
			try
			{
				if (!await _viewModel.TryLaunchAsync())
				{
					return;
				}
			}
			catch (OperationCanceledException)
			{
				_viewModel.ReportError("Terminal launch was canceled.");
				return;
			}
			catch (Exception exception)
			{
				_logger?.LogWarning(exception, "Unable to hand off the terminal launch");
				_viewModel.ReportError("Unable to start the terminal. Check the tool and Toolbox installations.");
				return;
			}

			try
			{
				if (_viewModel.Error != null)
				{
					await new FAContentDialog { Title = "Working directory not saved", Content = _viewModel.Error, CloseButtonText = "Close" }.ShowAsync(this);
				}
			}
			catch (OperationCanceledException)
			{
			}
			catch (Exception exception)
			{
				_logger?.LogWarning(exception, "Unable to show the terminal working-directory save warning");
			}
			finally
			{
				Close();
			}
		}

		void OnCancelClick(object? sender, RoutedEventArgs e)
		{
			if (_viewModel.CanCancel)
			{
				Close();
			}
		}

		public void Dispose() => _viewModel.Dispose();

		protected override void OnClosing(WindowClosingEventArgs e)
		{
			if (!_viewModel.CanCancel)
			{
				e.Cancel = true;
			}
			base.OnClosing(e);
		}

		protected override void OnClosed(EventArgs e)
		{
			Dispose();
			base.OnClosed(e);
		}
	}
}
