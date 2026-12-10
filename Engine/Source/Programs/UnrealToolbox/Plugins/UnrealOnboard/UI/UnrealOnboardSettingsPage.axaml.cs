// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Platform.Storage;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

partial class UnrealOnboardSettingsPage : UserControl, IDisposable
{
	readonly UnrealOnboardViewModel _viewModel;

	// Parameterless ctor for the XAML previewer / design-time (no coordinator → empty surfaces).
	public UnrealOnboardSettingsPage()
		: this(SettingsContext.Default, null, null, null)
	{
	}

	public UnrealOnboardSettingsPage(SettingsContext context, UnrealOnboardCoordinator? coordinator, FlightLauncher? launcher, P4BoardingPassSource? p4Source)
	{
		InitializeComponent();

		// The view-model consumes the coordinator for catalog + journeys and the launcher to open flight-plan/journey
		// windows; the previewer gets the inert stand-in, no launcher, and no P4 source (the P4 section renders inert).
		ILogger<JourneysViewModel>? journeysLogger = context.ServiceProvider.GetService<ILogger<JourneysViewModel>>();
		ILogger<CatalogViewModel>? catalogLogger = context.ServiceProvider.GetService<ILogger<CatalogViewModel>>();
		ILogger<FileSourceSettingsViewModel>? fileSourceLogger = context.ServiceProvider.GetService<ILogger<FileSourceSettingsViewModel>>();
		_viewModel = new UnrealOnboardViewModel(
			(IUnrealOnboardCoordinator?)coordinator ?? new NullUnrealOnboardCoordinator(),
			launcher,
			p4Source,
			journeysLogger,
			catalogLogger,
			fileSourceLogger);
		DataContext = _viewModel;

		// Drag-and-drop a boarding-pass file anywhere on the page (handled on the root so every tab accepts it).
		AddHandler(DragDrop.DragEnterEvent, OnDragOver);
		AddHandler(DragDrop.DragOverEvent, OnDragOver);
		AddHandler(DragDrop.DragLeaveEvent, OnDragLeave);
		AddHandler(DragDrop.DropEvent, OnDrop);
	}

	// The host disposes cached plugin pages on window close (SettingsWindow.OnClosed); release the view-model's
	// coordinator subscriptions so they don't outlive the window.
	public void Dispose()
	{
		_viewModel.Dispose();
	}

	void OnDragOver(object? sender, DragEventArgs e)
	{
		// Accept only when at least one dragged file is a .json; otherwise reject (no overlay, no-op drop).
		bool accept = JsonPaths(e).Count > 0;
		e.DragEffects = accept ? DragDropEffects.Copy : DragDropEffects.None;
		_viewModel.IsDropTargetActive = accept;
		e.Handled = true;
	}

	void OnDragLeave(object? sender, DragEventArgs e) => _viewModel.IsDropTargetActive = false;

	void OnDrop(object? sender, DragEventArgs e)
	{
		_viewModel.IsDropTargetActive = false;
		List<string> paths = JsonPaths(e);
		if (paths.Count > 0)
		{
			// A drop is an immediate "run this" gesture — ingest and open the run flow for the dropped pass.
			_viewModel.IngestFiles(paths, openRunFlow: true);
		}
		e.Handled = true;
	}

	// The local .json file paths in a drag payload (empty when the payload has no .json files).
	static List<string> JsonPaths(DragEventArgs e)
	{
		List<string> paths = new List<string>();
		if (e.DataTransfer.TryGetFiles() is IEnumerable<IStorageItem> files)
		{
			foreach (IStorageItem item in files)
			{
				string? path = item.TryGetLocalPath();
				if (path != null && path.EndsWith(".json", StringComparison.OrdinalIgnoreCase))
				{
					paths.Add(path);
				}
			}
		}
		return paths;
	}
}
