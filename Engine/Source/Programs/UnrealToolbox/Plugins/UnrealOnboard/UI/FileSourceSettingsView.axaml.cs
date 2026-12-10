// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Platform.Storage;

namespace UnrealToolbox.Plugins.UnrealOnboard;

partial class FileSourceSettingsView : UserControl
{
	public FileSourceSettingsView()
	{
		InitializeComponent();
	}

	// "Add file…" — the file picker is a view concern (needs the TopLevel's StorageProvider); the chosen paths
	// are handed to the view-model, which routes them through the same ingest path as drag-and-drop.
	async void OnAddFileAsync(object? sender, RoutedEventArgs e)
	{
		if (TopLevel.GetTopLevel(this) is not TopLevel topLevel || DataContext is not FileSourceSettingsViewModel viewModel)
		{
			return;
		}

		await PickAndAddFilesAsync(
			() => topLevel.StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
			{
				Title = "Add boarding pass",
				AllowMultiple = true,
				FileTypeFilter = [new FilePickerFileType("Boarding pass (*.json)") { Patterns = ["*.json"] }],
			}),
			files =>
			{
				string[] paths = files
					.Select(file => file.TryGetLocalPath())
					.Where(path => path != null)
					.Select(path => path!)
					.ToArray();

				if (paths.Length > 0)
				{
					viewModel.AddFiles(paths);
				}
			},
			viewModel.LogAddFilesFailure);
	}

	internal static async Task PickAndAddFilesAsync(
		Func<Task<IReadOnlyList<IStorageFile>>> openFilePicker,
		Action<IReadOnlyList<IStorageFile>> addFiles,
		Action<Exception> reportFailure)
	{
		try
		{
			addFiles(await openFilePicker());
		}
		catch (Exception ex)
		{
			reportFailure(ex);
		}
	}
}
