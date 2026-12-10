// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.ObjectModel;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Base for a catalog source's settings section — one kind of <see cref="SettingsSectionViewModel"/>. Each source
/// type contributes its own section view-model and view; the nav-rail host names no concrete source.
/// </summary>
abstract partial class SourceSettingsViewModel : SettingsSectionViewModel
{
}

/// <summary>
/// The Perforce manifest source's settings — the configured manifest depot paths, each with its load status and the
/// catalog metadata captured on the last successful load, plus add/remove and a manual refresh. The rows track the
/// shared <see cref="P4BoardingPassSource"/>: adds/removes persist through it and a refresh reloads the catalog once
/// via the coordinator; the status column rebuilds on the source's <c>StatusChanged</c> (raised when a load actually
/// finishes). A null source (the design-time previewer) renders an empty, inert section. Unset input is null (the view
/// shows a placeholder hint), never a fabricated default.
/// </summary>
partial class P4SourceSettingsViewModel : SourceSettingsViewModel, IDisposable
{
	readonly IUnrealOnboardCoordinator _coordinator;
	readonly P4BoardingPassSource? _source;
	bool _disposed;

	public override string Title => "Perforce manifests";

	public ObservableCollection<ManifestPathViewModel> Manifests { get; } = new ObservableCollection<ManifestPathViewModel>();
	public bool HasManifests => Manifests.Count > 0;

	/// <summary>The depot path typed into the add box. Unset is null (the view's placeholder hints), never "".</summary>
	[ObservableProperty]
	string? _newManifestPath;

	public P4SourceSettingsViewModel(IUnrealOnboardCoordinator coordinator, P4BoardingPassSource? source)
	{
		_coordinator = coordinator;
		_source = source;
		if (_source != null)
		{
			_source.StatusChanged += OnStatusChanged;
		}
		RebuildRows();
	}

	public void Dispose()
	{
		_disposed = true;
		if (_source != null)
		{
			_source.StatusChanged -= OnStatusChanged;
		}
	}

	/// <summary>Persists a new manifest path (if new), then reloads the catalog once; the status fills in on load.</summary>
	[RelayCommand]
	void Add()
	{
		if (_source == null || string.IsNullOrWhiteSpace(NewManifestPath) || !_source.AddManifestPath(NewManifestPath))
		{
			// Blank or a case-insensitive duplicate: leave the box so the input is visibly not added.
			return;
		}
		NewManifestPath = null;
		_coordinator.RefreshCatalog();
		RebuildRows();
	}

	/// <summary>Re-triggers a load of every configured manifest; the status column fills in on completion.</summary>
	[RelayCommand]
	void Refresh() => _coordinator.RefreshCatalog();

	// Removes a path via the shared source, then reloads the catalog once (status updates on completion).
	void RemovePath(string path)
	{
		if (_source == null || !_source.RemoveManifestPath(path))
		{
			return;
		}
		_coordinator.RefreshCatalog();
		RebuildRows();
	}

	// StatusChanged is raised when a load finishes (possibly off-thread); marshal the rebuild to the UI and skip it if
	// the section has been torn down.
	void OnStatusChanged() => Dispatcher.UIThread.Post(() =>
	{
		if (!_disposed)
		{
			RebuildRows();
		}
	});

	// One row per configured path, joined case-insensitively with its captured status; a path with no status yet
	// shows a neutral "not loaded" state.
	void RebuildRows()
	{
		Manifests.Clear();
		if (_source != null)
		{
			IReadOnlyList<CatalogSourceStatus> statuses = _source.SourceStatuses;
			foreach (string path in _source.ConfiguredPaths)
			{
				CatalogSourceStatus? status = statuses.FirstOrDefault(s => string.Equals(s.DepotPath, path, StringComparison.OrdinalIgnoreCase));
				Manifests.Add(new ManifestPathViewModel(path, status, RemovePath));
			}
		}
		OnPropertyChanged(nameof(HasManifests));
	}
}

/// <summary>
/// A configured Perforce manifest shown in settings: its depot path, a <see cref="Heading"/> (the manifest's label when
/// the last load captured one, else the depot path), and a display status derived from the captured
/// <see cref="CatalogSourceStatus"/>. Remove drops the path from the config.
/// </summary>
sealed class ManifestPathViewModel
{
	readonly Action<string> _remove;

	public string DepotPath { get; }
	public string Heading { get; }
	public string Status { get; }

	public ManifestPathViewModel(string depotPath, CatalogSourceStatus? status, Action<string> remove)
	{
		DepotPath = depotPath;
		_remove = remove;
		Heading = status?.Label is { Length: > 0 } label ? label : depotPath;
		Status = DescribeStatus(status);
	}

	public void Remove() => _remove(DepotPath);

	// A path with no status yet has never been through a load pass.
	static string DescribeStatus(CatalogSourceStatus? status) => status?.State switch
	{
		CatalogSourceState.Loaded => status.Label is { Length: > 0 } label ? $"Loaded — {label}" : "Loaded",
		CatalogSourceState.Degraded => "Stale (using last good load)",
		CatalogSourceState.Failed => "Unavailable",
		CatalogSourceState.Empty => "No packages",
		_ => "Not loaded",
	};
}

/// <summary>
/// The file source's settings — file-backed passes added at runtime (drop or "Add file…"), each removable from
/// the catalog. Adds route through the coordinator's ingest path; the list tracks the coordinator's catalog.
/// </summary>
partial class FileSourceSettingsViewModel : SourceSettingsViewModel, IDisposable
{
	readonly IUnrealOnboardCoordinator _coordinator;
	readonly ILogger<FileSourceSettingsViewModel>? _logger;
	volatile bool _disposed;

	public override string Title => "File boarding passes";

	public ObservableCollection<AddedFileViewModel> AddedFiles { get; } = new ObservableCollection<AddedFileViewModel>();
	public bool HasAddedFiles => AddedFiles.Count > 0;

	public FileSourceSettingsViewModel(IUnrealOnboardCoordinator coordinator, ILogger<FileSourceSettingsViewModel>? logger = null)
	{
		_coordinator = coordinator;
		_logger = logger;
		_coordinator.CatalogChanged += OnCatalogChanged;
		RefreshAddedFiles();
	}

	public void Dispose()
	{
		_disposed = true;
		_coordinator.CatalogChanged -= OnCatalogChanged;
	}

	/// <summary>Ingests files chosen via "Add file…" (the picker lives in the view). <c>.json</c> only.</summary>
	public void AddFiles(IEnumerable<string> paths)
	{
		foreach (string path in paths)
		{
			if (path.EndsWith(".json", StringComparison.OrdinalIgnoreCase))
			{
				_coordinator.IngestFile(path);
			}
		}
	}

	internal void LogAddFilesFailure(Exception ex)
		=> _logger?.LogWarning(ex, "Unable to add file boarding passes.");

	void OnCatalogChanged() => Dispatcher.UIThread.Post(() =>
	{
		if (!_disposed)
		{
			RefreshAddedFiles();
		}
	});

	void RefreshAddedFiles()
	{
		AddedFiles.Clear();
		foreach (CatalogEntry entry in _coordinator.AddedFilePasses)
		{
			AddedFiles.Add(new AddedFileViewModel(entry.Identifier, Path.GetFileName(entry.Ref.Locator), _coordinator.RemoveFile));
		}
		OnPropertyChanged(nameof(HasAddedFiles));
	}
}

/// <summary>A file-added boarding pass shown in settings; Remove deletes it from the catalog.</summary>
sealed class AddedFileViewModel
{
	readonly Action<string> _remove;

	public string Identifier { get; }
	public string FileName { get; }

	public AddedFileViewModel(string identifier, string fileName, Action<string> remove)
	{
		Identifier = identifier;
		FileName = fileName;
		_remove = remove;
	}

	public void Remove() => _remove(Identifier);
}
