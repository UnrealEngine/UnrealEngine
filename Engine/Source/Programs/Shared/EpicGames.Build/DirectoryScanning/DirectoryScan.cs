// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Collections.Immutable;
using EpicGames.Core;

namespace UnrealBuildBase.DirectoryScanning;

/// <summary>
/// Collects the files that a directory scan finds and the directories whose listings it reads.
/// </summary>
/// <remarks>
/// Every method is thread-safe, so that a scan can list directories in parallel.
/// </remarks>
public sealed class DirectoryScan
{
	/// <summary>
	/// Records that the scan read a directory's listing, or found that the directory doesn't exist.
	/// </summary>
	/// <param name="directory">The directory</param>
	public void AddListedDirectory(DirectoryReference directory)
	{
		lock (_listedDirectories)
		{
			_listedDirectories.Add(directory);
		}
	}

	/// <summary>
	/// Records a file that the scan found.
	/// </summary>
	/// <param name="file">The file</param>
	public void AddFile(FileReference file)
	{
		lock (_files)
		{
			_files.Add(file);
		}
	}

	/// <summary>
	/// Returns the directories whose listings the scan read.
	/// </summary>
	/// <returns>The directories, in no particular order</returns>
	public ImmutableArray<DirectoryReference> GetListedDirectories()
	{
		lock (_listedDirectories)
		{
			return [.. _listedDirectories];
		}
	}

	/// <summary>
	/// Returns the files that the scan found, sorted by path.
	/// </summary>
	/// <returns>The files</returns>
	/// <remarks>
	/// Sorting makes the order independent of how a parallel scan ran.
	/// </remarks>
	public ImmutableArray<FileReference> GetSortedFiles()
	{
		ImmutableArray<FileReference> files;
		lock (_files)
		{
			files = [.. _files];
		}
		return files.Sort();
	}

	/// <summary>
	/// Directories whose listings the scan read
	/// </summary>
	private readonly HashSet<DirectoryReference> _listedDirectories = [];

	/// <summary>
	/// Files that the scan found
	/// </summary>
	private readonly List<FileReference> _files = [];
}
