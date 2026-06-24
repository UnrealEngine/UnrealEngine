// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Immutable;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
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
		foreach (ActionHistoryPartition partition in _partitions)
		{
			if (file.IsUnderDirectory(partition.BaseDir))
			{
				return partition.UpdateProducingAttributes(file, attributes, logger);
			}
		}

		logger.LogWarning("File {File} is not under any action history root directory", file);
		return false;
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
