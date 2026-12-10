// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Serialization;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool.Serialization;

namespace UnrealBuildTool;

internal record struct ActionHistoryLayerData([property: JsonConverter(typeof(PortableOutputHashesConverter))] ConcurrentDictionary<FileReference, IoHash> OutputToAttributeHash);

/// <summary>
/// Saves outputs under the portable root, so a copy of the tree keeps its history, and maps them back on load
/// </summary>
internal sealed class PortableOutputHashesConverter : JsonConverter<ConcurrentDictionary<FileReference, IoHash>>
{
	static readonly IoHashJsonConverter s_hashConverter = new();

	/// <inheritdoc/>
	public override ConcurrentDictionary<FileReference, IoHash> Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
	{
		if (reader.TokenType != JsonTokenType.StartObject)
		{
			throw new JsonException("Expected an object of outputs");
		}

		ConcurrentDictionary<FileReference, IoHash> outputToAttributeHash = [];
		char[] buffer = new char[256];
		while (reader.Read() && reader.TokenType == JsonTokenType.PropertyName)
		{
			// An unescaped name has no more chars than UTF-8 bytes
			int maxLength = reader.HasValueSequence ? checked((int)reader.ValueSequence.Length) : reader.ValueSpan.Length;
			if (buffer.Length < maxLength)
			{
				buffer = new char[Math.Max(maxLength, 2 * buffer.Length)];
			}
			int length = reader.CopyString(buffer);

			// Written from full names, so no sanitizing needed
			FileReference output = new(PortableRoot.LocalizePath(buffer.AsSpan(0, length)), FileReference.Sanitize.None);
			reader.Read();
			outputToAttributeHash[output] = s_hashConverter.Read(ref reader, typeof(IoHash), options);
		}
		if (reader.TokenType != JsonTokenType.EndObject)
		{
			throw new JsonException("Expected the end of the outputs");
		}
		return outputToAttributeHash;
	}

	/// <inheritdoc/>
	public override void Write(Utf8JsonWriter writer, ConcurrentDictionary<FileReference, IoHash> value, JsonSerializerOptions options)
	{
		writer.WriteStartObject();
		char[] buffer = new char[256];
		foreach (KeyValuePair<FileReference, IoHash> pair in value)
		{
			writer.WritePropertyName(PortableRoot.NormalizePath(pair.Key.FullName, ref buffer));
			s_hashConverter.Write(writer, pair.Value, options);
		}
		writer.WriteEndObject();
	}
}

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

	private ConcurrentDictionary<FileReference, IoHash> _outputToAttributeHash = [];

	/// <summary>
	/// Whether the dependency cache is dirty and needs to be saved.
	/// </summary>
	bool _modified;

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
			_outputToAttributeHash = data.OutputToAttributeHash;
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
		if (_modified)
		{
			DirectoryReference.CreateDirectory(Location.Directory);
			using FileStream fs = FileReference.Open(Location, FileMode.Create, FileAccess.Write, FileShare.Read);
			await JsonSerializer.SerializeAsync(fs, new(_outputToAttributeHash), UnrealBuildToolJsonSerializerContext.Default.ActionHistoryLayerData, cancellationToken);
			_modified = false;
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
		if (_outputToAttributeHash.TryGetValue(file, out IoHash oldHash) && oldHash == newHash)
		{
			return false;
		}

		_modified = true;
		_outputToAttributeHash[file] = newHash;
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
		string appName;
		if (targetType == TargetType.Program)
		{
			appName = targetName;
		}
		else
		{
			appName = UEBuildTarget.GetAppNameForTargetType(targetType);
		}

		return FileReference.Combine(Unreal.EngineDirectory, UEBuildTarget.GetPlatformIntermediateFolder(platform, architectures, false), appName, LayerFilename);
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
