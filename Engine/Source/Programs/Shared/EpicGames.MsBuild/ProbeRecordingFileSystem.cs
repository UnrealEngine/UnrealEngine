// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using Microsoft.Build.FileSystem;

namespace EpicGames.MsBuild;

/// <summary>
/// The file system for evaluating a project, which records the files and directories evaluation tests for, such as with
/// Exists() or in a search of the parent directories, and what it found.
/// </summary>
/// <remarks>
/// Not every check reaches it: MSBuild answers Exists() in an import's condition from the files the project collection
/// has loaded, when the file is among them, and property functions such as $([System.IO.File]::Exists()) don't use it.
/// </remarks>
internal sealed class ProbeRecordingFileSystem : MSBuildFileSystemBase
{
	/// <summary>
	/// Paths tested with FileExists, which only a file satisfies, with whether each existed.
	/// </summary>
	public ConcurrentDictionary<string, bool> Files { get; } = new(StringComparer.Ordinal);

	/// <summary>
	/// Paths tested with FileOrDirectoryExists, as Exists() does, with whether each existed.
	/// </summary>
	public ConcurrentDictionary<string, bool> Paths { get; } = new(StringComparer.Ordinal);

	/// <inheritdoc/>
	public override bool FileExists(string path)
	{
		bool exists = base.FileExists(path);
		Files[path] = exists;
		return exists;
	}

	/// <inheritdoc/>
	public override bool FileOrDirectoryExists(string path)
	{
		bool exists = base.FileOrDirectoryExists(path);
		Paths[path] = exists;
		return exists;
	}
}
