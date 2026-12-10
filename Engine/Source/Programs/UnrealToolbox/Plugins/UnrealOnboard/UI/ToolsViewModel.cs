// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.ObjectModel;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// The Tools tab — the sub-tool cache management surface (REQ-STM-6). Lists cached tool versions grouped by tool id
/// with on-disk sizes, an aggregate disk-usage figure, per-version reclaim, and a refresh that re-scans the cache
/// directory (never Horde). Consumes the coordinator facade; names no Horde type. Kept self-contained and MVVM so the
/// surface can be relocated later if the UX changes.
/// </summary>
partial class ToolsViewModel : ObservableObject
{
	readonly IUnrealOnboardCoordinator _coordinator;

	/// <summary>Cached tools grouped by tool id; each group lists its versions.</summary>
	public ObservableCollection<CachedToolGroupViewModel> Groups { get; } = new ObservableCollection<CachedToolGroupViewModel>();

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(IsEmpty))]
	bool _isLoading;

	[ObservableProperty]
	string _totalSize = "0 B";

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(IsEmpty))]
	int _versionCount;

	/// <summary>True once a scan has completed and found nothing cached — drives the empty-state copy.</summary>
	public bool IsEmpty => !IsLoading && VersionCount == 0;

	public ToolsViewModel(IUnrealOnboardCoordinator coordinator)
	{
		_coordinator = coordinator;
		_ = RefreshAsync();
	}

	/// <summary>Re-scans the cache directory and rebuilds the listing (manual; never queries Horde — REQ-STM-6).</summary>
	[RelayCommand]
	void Refresh() => _ = RefreshAsync();

	async Task RefreshAsync()
	{
		IsLoading = true;
		try
		{
			IReadOnlyList<CachedTool> cached = await _coordinator.ListCachedToolsAsync(CancellationToken.None);
			Groups.Clear();
			long total = 0;
			int versions = 0;
			foreach (IGrouping<string, CachedTool> group in cached.GroupBy(t => t.ToolId).OrderBy(g => g.Key, StringComparer.OrdinalIgnoreCase))
			{
				CachedToolGroupViewModel groupVm = new CachedToolGroupViewModel(group.Key);
				foreach (CachedTool tool in group.OrderBy(t => t.Version, StringComparer.OrdinalIgnoreCase))
				{
					groupVm.Versions.Add(new CachedToolVersionViewModel(tool, DeleteAsync));
					total += tool.SizeBytes;
					versions++;
				}
				Groups.Add(groupVm);
			}
			TotalSize = ByteSize.Format(total);
			VersionCount = versions;
		}
		finally
		{
			IsLoading = false;
		}
	}

	// Reclaim a version, then re-scan so the listing reflects reality. A failure is swallowed — the cache is left intact
	// and the refreshed list shows it is still there.
	async Task DeleteAsync(CachedToolVersionViewModel version)
	{
		try
		{
			await _coordinator.DeleteCachedToolAsync(version.ToolId, version.DeploymentId, CancellationToken.None);
		}
		catch (HordeToolException)
		{
		}
		await RefreshAsync();
	}
}

/// <summary>One tool id in the Tools tab, with its cached versions.</summary>
sealed class CachedToolGroupViewModel
{
	public string ToolId { get; }
	public ObservableCollection<CachedToolVersionViewModel> Versions { get; } = new ObservableCollection<CachedToolVersionViewModel>();

	public CachedToolGroupViewModel(string toolId) => ToolId = toolId;
}

/// <summary>One cached tool version row: its version/deployment, size, and a reclaim command.</summary>
partial class CachedToolVersionViewModel : ObservableObject
{
	readonly Func<CachedToolVersionViewModel, Task> _delete;

	public CachedToolVersionViewModel(CachedTool tool, Func<CachedToolVersionViewModel, Task> delete)
	{
		ToolId = tool.ToolId;
		DeploymentId = tool.DeploymentId;
		Version = tool.Version;
		Size = ByteSize.Format(tool.SizeBytes);
		_delete = delete;
	}

	public string ToolId { get; }
	public string DeploymentId { get; }
	public string Version { get; }
	public string Size { get; }

	[RelayCommand]
	Task Delete() => _delete(this);
}
