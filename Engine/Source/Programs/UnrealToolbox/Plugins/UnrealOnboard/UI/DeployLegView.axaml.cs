// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Platform.Storage;

namespace UnrealToolbox.Plugins.UnrealOnboard;

partial class DeployLegView : UserControl
{
	public DeployLegView()
	{
		InitializeComponent();
	}

	// "Browse…" for the workspace root — the folder picker is a view concern (needs the TopLevel's
	// StorageProvider); the chosen path is written back to the leg's Root.
	async void OnBrowseRootAsync(object? sender, RoutedEventArgs e)
	{
		if (TopLevel.GetTopLevel(this) is not TopLevel topLevel || DataContext is not DeployLegViewModel leg)
		{
			return;
		}

		string? path = await PickRootAsync(
			() => topLevel.StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
			{
				Title = "Choose the workspace root",
				AllowMultiple = false,
			}),
			leg.LogFolderPickerFailure);

		if (path != null)
		{
			leg.Root = path;
		}
	}

	internal static async Task<string?> PickRootAsync(
		Func<Task<IReadOnlyList<IStorageFolder>>> openFolderPicker,
		Action<Exception> reportFailure)
	{
		try
		{
			IReadOnlyList<IStorageFolder> folders = await openFolderPicker();
			return folders.Count > 0 ? folders[0].TryGetLocalPath() : null;
		}
		catch (Exception ex)
		{
			reportFailure(ex);
			return null;
		}
	}
}
