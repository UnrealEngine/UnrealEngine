// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;

namespace UnrealBuildBase.DirectoryScanning;

/// <summary>
/// Saves the results of scans of directory trees, so that later processes can reuse them.
/// </summary>
/// <remarks>
/// A scan must depend only on which entries the directories it lists hold, and not on what the files contain, since a
/// saved result is reused while none of those directories has changed. <see cref="DirectoryScanner.Scan"/> runs a scan
/// that isn't saved and saves it. Implementations must allow calls from several threads at once for different base
/// directories.
/// </remarks>
public interface IDirectoryScanner
{
	/// <summary>
	/// Returns what an earlier scan of a directory found, if none of the directories it listed has changed since.
	/// </summary>
	/// <param name="name">Name for what the scan looks for, which must be valid in a file name</param>
	/// <param name="baseDirectory">Directory that the scan searches</param>
	/// <param name="scan">Receives the directories that the scan listed and the files that it found</param>
	/// <returns>True if a saved result can be used, or false if there's none or it's out of date</returns>
	bool TryGetSavedScan(string name, DirectoryReference baseDirectory, [NotNullWhen(true)] out DirectoryScan? scan);

	/// <summary>
	/// Saves what a scan of a directory found, if it's safe to reuse later.
	/// </summary>
	/// <param name="name">Name for what the scan looks for, which must be valid in a file name</param>
	/// <param name="baseDirectory">Directory that the scan searches</param>
	/// <param name="scan">The directories that the scan listed and the files that it found</param>
	void SaveScan(string name, DirectoryReference baseDirectory, DirectoryScan scan);
}
