// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Immutable;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// A collection of ActionHistory layers
/// </summary>
internal class ActionHistory
{
	private ImmutableArray<ActionHistoryPartition> _partitions;

	public ActionHistory()
	{
		_partitions = [new ActionHistoryPartition(Unreal.EngineDirectory)];
	}

	/// <summary>
	/// Adds a partition for the given base directory.
	/// </summary>
	/// <param name="baseDir">Base directory for files that this cache should store data for</param>
	public void Mount(DirectoryReference baseDir)
	{
		ActionHistoryPartition? partition = _partitions.FirstOrDefault(x => x.BaseDir == baseDir);
		if (partition is null)
		{
			partition = new ActionHistoryPartition(baseDir);
			_partitions = _partitions.Add(partition);
		}
	}

	/// <summary>
	/// Updates the producing attributes (typically a versioned command-line) for the given file.
	/// </summary>
	/// <param name="file">The output file to look for</param>
	/// <param name="attributes">The attributes used to produce this file</param>
	/// <param name="logger">Logger for output</param>
	/// <returns>True if the attributes have changed for this file.</returns>
	public bool UpdateProducingAttributes(FileReference file, string attributes, ILogger logger)
	{
		ActionHistoryPartition? partition = FindPartition(file);
		if (partition is null)
		{
			logger.LogWarning("File {File} is not under any action history root directory", file);
			return false;
		}
		return partition.UpdateProducingAttributes(file, attributes, logger);
	}

	/// <summary>
	/// Loads, in parallel, the layers that the given items will be looked up in, so that the outdatedness checks don't wait for them.
	/// </summary>
	/// <param name="items">Items that will be passed to UpdateProducingAttributes</param>
	/// <param name="logger">Logger for output</param>
	public void PreloadLayers(IEnumerable<FileItem> items, ILogger logger)
	{
		// The layer is picked from the file's directory, so one file per directory is enough
		HashSet<(ActionHistoryPartition Partition, FileReference LayerLocation)> layers = [];
		foreach (FileItem item in items.DistinctBy(x => x.Directory))
		{
			ActionHistoryPartition? partition = FindPartition(item.Location);
			if (partition is not null)
			{
				layers.Add((partition, partition.GetLayerLocationForFile(item.Location)));
			}
		}
		Parallel.ForEach(layers, x => x.Partition.LoadLayer(x.LayerLocation, logger));
	}

	private ActionHistoryPartition? FindPartition(FileReference file)
	{
		foreach (ActionHistoryPartition partition in _partitions)
		{
			if (file.IsUnderDirectory(partition.BaseDir))
			{
				return partition;
			}
		}
		return null;
	}

	/// <summary>
	/// Saves all layers of this action history
	/// </summary>
	public Task SaveAsync(CancellationToken cancellationToken = default)
	{
		return Parallel.ForEachAsync([.. _partitions], cancellationToken, async (partition, cancellationToken) =>
		{
			await partition.SaveAsync(cancellationToken);
		});
	}
}
