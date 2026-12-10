// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Diagnostics;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool;

/// <summary>
/// Information about actions producing artifacts under a particular directory
/// </summary>
[DebuggerDisplay("{BaseDir}")]
internal class ActionHistoryPartition
{
	/// <summary>
	/// The base directory for this partition
	/// </summary>
	public DirectoryReference BaseDir { get; }

	/// <summary>
	/// Map of layer location to layer. Each layer is loaded once, and only callers that need that layer wait for it.
	/// </summary>
	private readonly ConcurrentDictionary<FileReference, Lazy<ActionHistoryLayer>> _layers = new();

	/// <summary>
	/// Construct a new partition
	/// </summary>
	/// <param name="baseDir">The base directory for this partition</param>
	public ActionHistoryPartition(DirectoryReference baseDir)
	{
		BaseDir = baseDir;
	}

	/// <summary>
	/// Attempt to update the producing command line for the given file
	/// </summary>
	/// <param name="file">The file to update</param>
	/// <param name="attributes">The attributes used to produce this file</param>
	/// <param name="logger">Logger for output</param>
	/// <returns>True if the attributes were updated, false otherwise</returns>
	public bool UpdateProducingAttributes(FileReference file, string attributes, ILogger logger)
	{
		return LoadLayer(GetLayerLocationForFile(file), logger).UpdateProducingCommandLine(file, attributes);
	}

	/// <summary>
	/// Gets the layer at the given location, loading it if this is the first request for it
	/// </summary>
	/// <param name="layerLocation">Location of the layer, from GetLayerLocationForFile</param>
	/// <param name="logger">Logger for output</param>
	/// <returns>The layer</returns>
	public ActionHistoryLayer LoadLayer(FileReference layerLocation, ILogger logger)
	{
		return _layers.GetOrAdd(layerLocation, location => new Lazy<ActionHistoryLayer>(() => new ActionHistoryLayer(location, logger))).Value;
	}

	/// <summary>
	/// Get the path to the action history layer to use for the given file. Files in the same directory always use the same layer.
	/// </summary>
	/// <param name="location">Path to the file to use</param>
	/// <returns>Path to the file</returns>
	public FileReference GetLayerLocationForFile(FileReference location)
	{
		string relativePath = location.MakeRelativeTo(BaseDir);
		// We care about a max of six directories down, have one final segment for accumulating stuff we don't care about.
		Span<Range> relativePathSegments = stackalloc Range[7];
		int segmentCount = relativePath.SplitAny(relativePathSegments, "\\/");

		ReadOnlySpan<char> firstSegment = relativePath.AsSpan()[relativePathSegments[0]];

		// Try to find Binaries/<Platform>
		if (segmentCount > 2 && firstSegment.Equals("Binaries", FileSystemReference.Comparison))
		{
			string platform = relativePath[relativePathSegments[1]];
			return FileReference.Combine(BaseDir, "Intermediate", "Build", platform, ActionHistoryLayer.LayerFilename);
		}

		// Try to find /Intermediate/Build/<Platform>/<Arch>/<Target>/<Configuration>
		if (segmentCount > 6 && firstSegment.Equals("Intermediate", FileSystemReference.Comparison))
		{
			ReadOnlySpan<char> buildSegment = relativePath.AsSpan()[relativePathSegments[1]];
			if (buildSegment.Equals("Build", FileSystemReference.Comparison))
			{
				string relativeLayerPath = relativePath[0..relativePathSegments[5].End];
				return FileReference.Combine(BaseDir, relativeLayerPath, ActionHistoryLayer.LayerFilename);
			}
		}

		return FileReference.Combine(BaseDir, "Intermediate", "Build", ActionHistoryLayer.LayerFilename);
	}

	/// <summary>
	/// Saves the modified layers
	/// </summary>
	public async Task SaveAsync(CancellationToken cancellationToken = default)
	{
		await Parallel.ForEachAsync(_layers.Values.Where(x => x.IsValueCreated).Select(x => x.Value), cancellationToken, async (layer, cancellationToken) =>
		{
			await layer.SaveAsync(cancellationToken);
		});
	}
}
