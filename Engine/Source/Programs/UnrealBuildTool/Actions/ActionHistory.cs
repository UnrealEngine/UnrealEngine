// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool.Serialization;

namespace UnrealBuildTool
{
	internal record struct ActionHistoryLayerData(ConcurrentDictionary<FileReference, IoHash> OutputToAttributeHash);

	/// <summary>
	/// Caches include dependency information to speed up preprocessing on subsequent runs.
	/// </summary>
	[DebuggerDisplay("{Location}")]
	internal class ActionHistoryLayer
	{
		public const string LayerFilename = "ActionHistory.json";

		/// <summary>
		/// Path to store the cache data to.
		/// </summary>
		public FileReference Location
		{
			get;
		}

		private ConcurrentDictionary<FileReference, IoHash> OutputToAttributeHash = [];

		/// <summary>
		/// Whether the dependency cache is dirty and needs to be saved.
		/// </summary>
		bool Modified;

		public ActionHistoryLayer(FileReference location, ILogger logger)
		{
			Location = location;
			if (FileReference.Exists(location))
			{
				Load(logger);
			}
		}

		/// <summary>
		/// Attempts to load this action history from disk
		/// </summary>
		private void Load(ILogger logger)
		{
			try
			{
				using FileStream fs = FileReference.Open(Location, FileMode.Open, FileAccess.Read, FileShare.Read);
				ActionHistoryLayerData data = JsonSerializer.Deserialize(fs, UnrealBuildToolJsonSerializerContext.Default.ActionHistoryLayerData);
				OutputToAttributeHash = data.OutputToAttributeHash;
			}
			catch (Exception ex)
			{
				logger.LogWarning("Unable to read {Location}. See log for additional information.", Location);
				logger.LogDebug("{Ex}", ExceptionUtils.FormatExceptionDetails(ex));
			}
		}

		/// <summary>
		/// Saves this action history to disk
		/// </summary>
		public async ValueTask SaveAsync(CancellationToken cancellationToken = default)
		{
			if (Modified)
			{
				DirectoryReference.CreateDirectory(Location.Directory);
				using FileStream fs = FileReference.Open(Location, FileMode.Create, FileAccess.Write, FileShare.Read);
				await JsonSerializer.SerializeAsync(fs, new(OutputToAttributeHash), UnrealBuildToolJsonSerializerContext.Default.ActionHistoryLayerData, cancellationToken);
				Modified = false;
			}
		}

		/// <summary>
		/// Updates the producing attributes for the given file
		/// </summary>
		/// <param name="file">The output file to look for</param>
		/// <param name="attributes">Receives the attributes used to produce this file</param>
		/// <returns>True if attributes have changed and is updated, false otherwise</returns>
		public bool UpdateProducingCommandLine(FileReference file, string attributes)
		{
			IoHash newHash = IoHash.Compute(attributes.AsSpan());

			// Nothing should be updating the same key at the same time - we only need to be thread-safe for different keys getting updated.
			if (OutputToAttributeHash.TryGetValue(file, out IoHash oldHash) && oldHash == newHash)
			{
				return false;
			}

			Modified = true;
			OutputToAttributeHash[file] = newHash;
			return true;
		}

		/// <summary>
		/// Gets the location for the engine action history
		/// </summary>
		/// <param name="targetName">Target name being built</param>
		/// <param name="platform">The platform being built</param>
		/// <param name="targetType">Type of the target being built</param>
		/// <param name="architectures">The target architecture(s)</param>
		/// <returns>Path to the engine action history for this target</returns>
		private static FileReference GetEngineLocation(string targetName, UnrealTargetPlatform platform, TargetType targetType, UnrealArchitectures architectures)
		{
			string AppName;
			if (targetType == TargetType.Program)
			{
				AppName = targetName;
			}
			else
			{
				AppName = UEBuildTarget.GetAppNameForTargetType(targetType);
			}

			return FileReference.Combine(Unreal.EngineDirectory, UEBuildTarget.GetPlatformIntermediateFolder(platform, architectures, false), AppName, LayerFilename);
		}

		/// <summary>
		/// Gets the location of the project action history
		/// </summary>
		/// <param name="projectFile">Path to the project file</param>
		/// <param name="platform">Platform being built</param>
		/// <param name="targetName">Name of the target being built</param>
		/// <param name="architectures">The target architecture(s)</param>
		/// <returns>Path to the project action history</returns>
		public static FileReference GetProjectLocation(FileReference projectFile, string targetName, UnrealTargetPlatform platform, UnrealArchitectures architectures)
		{
			return FileReference.Combine(projectFile.Directory, UEBuildTarget.GetPlatformIntermediateFolder(platform, architectures, false), targetName, LayerFilename);
		}

		/// <summary>
		/// Enumerates all the locations of action history files for the given target
		/// </summary>
		/// <param name="projectFile">Project file for the target being built</param>
		/// <param name="targetName">Name of the target</param>
		/// <param name="platform">Platform being built</param>
		/// <param name="targetType">The target type</param>
		/// <param name="architectures">The target architecture(s)</param>
		/// <returns>Dependency cache hierarchy for the given project</returns>
		public static IEnumerable<FileReference> GetFilesToClean(FileReference projectFile, string targetName, UnrealTargetPlatform platform, TargetType targetType, UnrealArchitectures architectures)
		{
			if (projectFile == null || !Unreal.IsEngineInstalled())
			{
				yield return GetEngineLocation(targetName, platform, targetType, architectures);
			}
			if (projectFile != null)
			{
				yield return GetProjectLocation(projectFile, targetName, platform, architectures);
			}
		}
	}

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
		/// Used to ensure exclusive access to the layers list
		/// </summary>
		private readonly Lock _lockObject = new();

		/// <summary>
		/// Map of filename to layer
		/// </summary>
		private ImmutableArray<ActionHistoryLayer> _layers = [];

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
		/// <param name="attributes">The new attributes</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if the attributes were updated, false otherwise</returns>
		public bool UpdateProducingAttributes(FileReference file, string attributes, ILogger logger)
		{
			FileReference layerLocation = GetLayerLocationForFile(file);

			ActionHistoryLayer? layer = _layers.FirstOrDefault(x => x.Location == layerLocation);
			if (layer == null)
			{
				lock (_lockObject)
				{
					layer = _layers.FirstOrDefault(x => x.Location == layerLocation);
					if (layer == null)
					{
						layer = new ActionHistoryLayer(layerLocation, logger);
						_layers = _layers.Add(layer);
					}
				}
			}
			return layer.UpdateProducingCommandLine(file, attributes);
		}

		/// <summary>
		/// Get the path to the action history layer to use for the given file
		/// </summary>
		/// <param name="location">Path to the file to use</param>
		/// <returns>Path to the file</returns>
		private FileReference GetLayerLocationForFile(FileReference location)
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
		/// Attempts to match a substring of a path with the given fragment
		/// </summary>
		/// <param name="location">Path to match against</param>
		/// <param name="offset">Offset of the substring to match</param>
		/// <param name="length">Length of the substring to match</param>
		/// <param name="fragment">The path fragment</param>
		/// <returns>True if the substring matches</returns>
		static bool MatchPathFragment(FileReference location, int offset, int length, string fragment)
		{
			return length == fragment.Length && String.Compare(location.FullName, offset, fragment, 0, fragment.Length, FileReference.Comparison) == 0;
		}

		/// <summary>
		/// Saves the modified layers
		/// </summary>
		public async Task SaveAsync(CancellationToken cancellationToken = default)
		{
			await Parallel.ForEachAsync(_layers, cancellationToken, async (layer, cancellationToken) =>
			{
				await layer.SaveAsync(cancellationToken);
			});
		}
	}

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
		/// Reads a cache from the given location, or creates it with the given settings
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
		/// Gets the producing command line for the given file
		/// </summary>
		/// <param name="file">The output file to look for</param>
		/// <param name="attributes">Receives the Attributes used to produce this file</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if the output item exists</returns>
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
}
