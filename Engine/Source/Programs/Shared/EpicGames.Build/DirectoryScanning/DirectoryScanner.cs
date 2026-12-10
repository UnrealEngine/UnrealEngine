// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildBase.DirectoryScanning;

/// <summary>
/// Creates directory scanners for engine tools, and runs scans through them.
/// </summary>
public static class DirectoryScanner
{
	/// <summary>
	/// Environment variable that turns off saving directory scans when set to 1.
	/// </summary>
	public const string DisableEnvironmentVariable = "UE_NO_CACHED_DIRECTORY_SCANS";

	/// <summary>
	/// Directory that the scanner <see cref="CreateDefault"/> returns saves its results in.
	/// </summary>
	public static DirectoryReference DefaultCacheDirectory
		=> DirectoryReference.Combine(Unreal.WritableEngineDirectory, "Intermediate", "DirectoryScans");

	/// <summary>
	/// Creates the scanner that engine tools use.
	/// </summary>
	/// <param name="logger">Logger for the scanner's diagnostics</param>
	/// <returns>
	/// A scanner that saves results under the engine's Intermediate directory, or one that runs every scan in full if
	/// <see cref="DisableEnvironmentVariable"/> is set to 1
	/// </returns>
	/// <remarks>
	/// The variable is for a tree that holds a file system whose directory write times don't change with their entries,
	/// in a way that <see cref="CachedDirectoryScanner"/> can't detect.
	/// </remarks>
	public static IDirectoryScanner CreateDefault(ILogger logger)
	{
		if (Environment.GetEnvironmentVariable(DisableEnvironmentVariable) == "1")
		{
			logger.LogDebug("Not saving directory scans, since {Variable} is set", DisableEnvironmentVariable);
			return new UncachedDirectoryScanner();
		}
		return new CachedDirectoryScanner(DefaultCacheDirectory, logger);
	}

	/// <summary>
	/// Deletes the results that the scanner <see cref="CreateDefault"/> returns has saved, so that every scan runs in full
	/// again.
	/// </summary>
	/// <exception cref="IOException">
	/// A saved result couldn't be deleted, for example because another process has it open
	/// </exception>
	/// <exception cref="UnauthorizedAccessException">A saved result couldn't be deleted for lack of permission</exception>
	/// <remarks>
	/// For a tree in a state that a saved result can't detect, such as a directory whose listing couldn't be read and
	/// now can. A caller should fail if this throws, since the results left behind may still be used.
	/// </remarks>
	public static void DeleteSavedScans()
	{
		DirectoryReference cacheDirectory = DefaultCacheDirectory;
		if (DirectoryReference.Exists(cacheDirectory))
		{
			DirectoryReference.Delete(cacheDirectory, true);
		}
	}

	/// <summary>
	/// Returns what a scan of a directory finds, reusing a saved result if there's one, and otherwise running the scan
	/// and saving what it finds.
	/// </summary>
	/// <param name="scanner">Scanner that saves the results</param>
	/// <param name="name">Name for what the scan looks for, which must be valid in a file name</param>
	/// <param name="baseDirectory">Directory that the scan searches</param>
	/// <param name="scan">Runs the scan, recording each directory whose listing it reads and each file it finds</param>
	/// <returns>The directories that the scan listed and the files that it found</returns>
	public static DirectoryScan Scan(this IDirectoryScanner scanner, string name, DirectoryReference baseDirectory, Action<DirectoryScan> scan)
	{
		if (!scanner.TryGetSavedScan(name, baseDirectory, out DirectoryScan? result))
		{
			result = new();
			scan(result);
			scanner.SaveScan(name, baseDirectory, result);
		}
		return result;
	}
}
