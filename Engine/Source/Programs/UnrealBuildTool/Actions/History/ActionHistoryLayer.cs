// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool.Serialization;

namespace UnrealBuildTool;

internal record struct ActionHistoryLayerData(ConcurrentDictionary<FileReference, IoHash> OutputToAttributeHash);

/// <summary>
/// Stores the attributes for previous action executions under a given directory,
/// to allow detecting whether actions are stale and need to re-run.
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
	/// <param name="attributes">The attributes used to produce this file</param>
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
