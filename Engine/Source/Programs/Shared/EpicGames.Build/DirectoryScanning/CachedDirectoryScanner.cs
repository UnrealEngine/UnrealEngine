// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.ComponentModel;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.IO.Hashing;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildBase.DirectoryScanning;

/// <summary>
/// Saves what each directory scan finds, and reuses it until a directory that the scan listed changes.
/// </summary>
/// <remarks>
/// With the files, it saves the write time of each directory whose listing the scan read. Adding, removing or renaming
/// an entry changes the write time of the directory that holds it. Where that can't be relied on, such as on a Windows
/// FAT or exFAT volume, it runs every scan in full. A scan that lists a directory or finds a file outside its base
/// directory isn't saved.
/// </remarks>
public sealed class CachedDirectoryScanner : IDirectoryScanner
{
	/// <summary>
	/// Initializes a new instance of the <see cref="CachedDirectoryScanner"/> class, which saves results in the given
	/// directory.
	/// </summary>
	/// <param name="cacheDirectory">Directory to save results in</param>
	/// <param name="logger">Logger for why a saved result wasn't used, or a new one wasn't saved</param>
	public CachedDirectoryScanner(DirectoryReference cacheDirectory, ILogger logger)
		: this(cacheDirectory, logger, GetLatestTimeBeforeProcessStart())
	{
	}

	/// <summary>
	/// Initializes a new instance of the <see cref="CachedDirectoryScanner"/> class, which saves results in the given
	/// directory unless a directory the scan listed changed after the given time.
	/// </summary>
	/// <param name="cacheDirectory">Directory to save results in</param>
	/// <param name="logger">Logger for why a saved result wasn't used, or a new one wasn't saved</param>
	/// <param name="latestTimeBeforeProcessStart">
	/// The latest write time that is certainly from before this process started
	/// </param>
	internal CachedDirectoryScanner(DirectoryReference cacheDirectory, ILogger logger, DateTime latestTimeBeforeProcessStart)
	{
		_cacheDirectory = cacheDirectory;
		_logger = logger;
		_latestTimeBeforeProcessStart = latestTimeBeforeProcessStart.Ticks;
	}

	/// <inheritdoc/>
	public bool TryGetSavedScan(string name, DirectoryReference baseDirectory, [NotNullWhen(true)] out DirectoryScan? scan)
	{
		scan = null;
		return HasReliableWriteTimes(baseDirectory) && TryRead(GetCacheFile(name, baseDirectory), baseDirectory, out scan);
	}

	/// <inheritdoc/>
	public void SaveScan(string name, DirectoryReference baseDirectory, DirectoryScan scan)
	{
		if (HasReliableWriteTimes(baseDirectory))
		{
			WriteIfSafe(GetCacheFile(name, baseDirectory), baseDirectory, scan);
		}
	}

	/// <summary>
	/// Version of the saved file's layout
	/// </summary>
	private const int CurrentVersion = 1;

	/// <summary>
	/// Saved in place of a write time for a directory that doesn't exist
	/// </summary>
	private const long MissingTime = -1;

	/// <summary>
	/// The latest write time, in ticks, that is certainly from before this process started
	/// </summary>
	private readonly long _latestTimeBeforeProcessStart;

	/// <summary>
	/// Directory that results are saved in
	/// </summary>
	private readonly DirectoryReference _cacheDirectory;

	private readonly ILogger _logger;

	/// <summary>
	/// The mounted file systems, listed once for every scan's check on macOS and Linux
	/// </summary>
	private readonly Lazy<DriveInfo[]> _mounts = new(DriveInfo.GetDrives);

	/// <summary>
	/// Checks that the file systems holding a directory's tree update a directory's write time when its entries change,
	/// and are local.
	/// </summary>
	/// <param name="directory">The directory</param>
	/// <returns>True if the write times can be relied on, or false if not or the file system can't be identified</returns>
	/// <remarks>
	/// The Windows FAT and exFAT drivers never update a directory's write time. A network drive's times come from another
	/// machine's clock, not the one this process's start time comes from. On Windows, a directory reached through a
	/// junction or mount point can be on a different volume from its path's root, so this returns false for one, and a
	/// volume mounted inside the tree is a link that a scan isn't saved through. On macOS and Linux a file system mounted
	/// inside the tree isn't a link, so this looks for a network one.
	/// </remarks>
	private bool HasReliableWriteTimes(DirectoryReference directory)
	{
		try
		{
			if (OperatingSystem.IsWindows())
			{
				for (DirectoryReference? current = directory; current is not null; current = current.ParentDirectory)
				{
					if (DirectoryEnumerator.TryGetDirectoryFromPath(current.FullName, out DirectoryEnumerator.Entry entry)
						&& (entry.Attributes & FileAttributes.ReparsePoint) != 0)
					{
						return false;
					}
				}
			}

			DriveInfo drive = new(OperatingSystem.IsWindows() ? Path.GetPathRoot(directory.FullName) ?? "" : directory.FullName);
			if (drive.DriveType == DriveType.Network)
			{
				return false;
			}
			if (OperatingSystem.IsWindows())
			{
				return String.Equals(drive.DriveFormat, "NTFS", StringComparison.OrdinalIgnoreCase)
					|| String.Equals(drive.DriveFormat, "ReFS", StringComparison.OrdinalIgnoreCase);
			}

			string prefix = $"{directory.FullName.TrimEnd(Path.DirectorySeparatorChar)}{Path.DirectorySeparatorChar}";
			return !_mounts.Value.Any(x => x.Name.StartsWith(prefix, StringComparison.Ordinal) && x.DriveType == DriveType.Network);
		}
		catch (Exception ex) when (ex is ArgumentException or IOException or UnauthorizedAccessException)
		{
			return false;
		}
	}

	/// <summary>
	/// Returns the file that saves the result of a scan.
	/// </summary>
	/// <param name="name">Name for what the scan looks for</param>
	/// <param name="baseDirectory">Directory that the scan searches</param>
	/// <returns>Path to the file</returns>
	/// <remarks>
	/// The file is named after a hash of the base directory's path in upper case, so that a path's spellings in any
	/// case share one file on a file system that ignores case. The base directory saved inside it tells apart the
	/// results for paths that share a name.
	/// </remarks>
	private FileReference GetCacheFile(string name, DirectoryReference baseDirectory)
	{
		ulong hash = XxHash3.HashToUInt64(Encoding.UTF8.GetBytes(baseDirectory.FullName.ToUpperInvariant()));
		return FileReference.Combine(_cacheDirectory, $"{name}-{hash:x16}.json");
	}

	/// <summary>
	/// Reads what a scan found, if the listing of every directory it read is still the same.
	/// </summary>
	/// <param name="cacheFile">File the result was saved in</param>
	/// <param name="baseDirectory">Directory that the saved paths are relative to</param>
	/// <param name="result">Receives the directories the scan listed and the files it found</param>
	/// <returns>True if the saved result can be used, or false if there's none or it's out of date</returns>
	private bool TryRead(FileReference cacheFile, DirectoryReference baseDirectory, [NotNullWhen(true)] out DirectoryScan? result)
	{
		result = null;
		byte[] data;
		try
		{
			data = FileReference.ReadAllBytes(cacheFile);
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			return false;
		}

		SavedDirectoryScan? saved;
		try
		{
			saved = JsonSerializer.Deserialize(data, DirectoryScanningJsonSerializerContext.Default.SavedDirectoryScan);
		}
		catch (JsonException)
		{
			saved = null;
		}

		// Nullable annotations aren't enforced on the elements of a list, path APIs throw for a null character, and a path
		// outside the base directory is never saved
		if (saved is null
			|| saved.Files.Any(x => x is null || x.Contains('\0', StringComparison.Ordinal) || IsOutsideBaseDirectory(x))
			|| saved.DirectoryWriteTimes.Keys.Any(x => x.Contains('\0', StringComparison.Ordinal) || IsOutsideBaseDirectory(x)))
		{
			_logger.LogDebug("Ignoring {File}, which is corrupt", cacheFile);
			return false;
		}
		if (saved.Version != CurrentVersion || !String.Equals(saved.BaseDirectory, baseDirectory.FullName, FileSystemReference.Comparison))
		{
			return false;
		}

		KeyValuePair<string, long>[] directories = [.. saved.DirectoryWriteTimes];
		string? changedDirectory = null;
		Parallel2.For(0, directories.Length, idx =>
		{
			if (Volatile.Read(ref changedDirectory) is null)
			{
				string directory = Path.Join(baseDirectory.FullName, directories[idx].Key);
				if (GetWriteTime(directory, out _) != directories[idx].Value)
				{
					Interlocked.CompareExchange(ref changedDirectory, directory, null);
				}
			}
		});
		if (changedDirectory is not null)
		{
			_logger.LogDebug("Not using {File}, since {Directory} has changed", cacheFile, changedDirectory);
			return false;
		}

		result = new();
		foreach (string directory in saved.DirectoryWriteTimes.Keys)
		{
			result.AddListedDirectory(DirectoryReference.Combine(baseDirectory, directory));
		}
		foreach (string file in saved.Files)
		{
			result.AddFile(FileReference.Combine(baseDirectory, file));
		}
		return true;
	}

	/// <summary>
	/// Saves the files the scan found with the write times of the directories it listed, unless a change could have
	/// happened during the scan without changing a write time from the one saved, or the scan went outside the base
	/// directory.
	/// </summary>
	/// <param name="cacheFile">File to save the result in</param>
	/// <param name="baseDirectory">Directory that the saved paths are relative to</param>
	/// <param name="result">The directories the scan listed and the files it found</param>
	private void WriteIfSafe(FileReference cacheFile, DirectoryReference baseDirectory, DirectoryScan result)
	{
		ImmutableArray<DirectoryReference> listedDirectories = result.GetListedDirectories();
		long[] listedTimes = new long[listedDirectories.Length];
		int linkCount = 0;
		Parallel2.For(0, listedDirectories.Length, idx =>
		{
			listedTimes[idx] = GetWriteTime(listedDirectories[idx].FullName, out FileAttributes attributes);
			if ((attributes & FileAttributes.ReparsePoint) != 0)
			{
				Interlocked.Increment(ref linkCount);
			}
		});

		// A listed directory that was removed during the scan is missing now, and removing it changed the write time of the
		// nearest parent that still exists, so that parent is checked as well. A missing directory's own saved time is
		// enough for later processes, since creating it changes that.
		List<(DirectoryReference Directory, long Time)> checkedTimes = [.. listedDirectories.Zip(listedTimes)];
		HashSet<DirectoryReference> checkedDirectories = [.. listedDirectories];
		for (int idx = 0; idx < listedDirectories.Length; idx++)
		{
			if (listedTimes[idx] == MissingTime)
			{
				DirectoryReference? parent = listedDirectories[idx].ParentDirectory;
				for (; parent is not null && checkedDirectories.Add(parent); parent = parent.ParentDirectory)
				{
					long time = GetWriteTime(parent.FullName, out FileAttributes attributes);
					checkedTimes.Add((parent, time));
					if (time != MissingTime)
					{
						linkCount += ((attributes & FileAttributes.ReparsePoint) != 0) ? 1 : 0;
						break;
					}
				}
			}
		}

		if (linkCount > 0)
		{
			// A link's write time doesn't change with the entries of the directory it points to
			_logger.LogDebug("Not saving {File}, since the scan went through a link", cacheFile);
			return;
		}

		// DirectoryItem may have listed a directory before the scan ran, so a change after the process started may be
		// missing from the scan's result
		foreach ((DirectoryReference directory, long time) in checkedTimes)
		{
			if (time > _latestTimeBeforeProcessStart)
			{
				_logger.LogDebug("Not saving {File}, since {Directory} changed too recently", cacheFile, directory);
				return;
			}
		}

		// A path outside the base directory can be on a volume whose write times haven't been checked, and one that climbs to
		// the root of the file system isn't rebuilt correctly
		Dictionary<string, long> directoryWriteTimes = GetSavedWriteTimes(listedDirectories, listedTimes, baseDirectory);
		List<string> files = [.. result.GetSortedFiles().Select(x => GetSavedPath(x, baseDirectory))];
		string? outsidePath = directoryWriteTimes.Keys.Concat(files).FirstOrDefault(IsOutsideBaseDirectory);
		if (outsidePath is not null)
		{
			_logger.LogDebug("Not saving {File}, since the scan listed {Path}, outside {Directory}", cacheFile, outsidePath, baseDirectory);
			return;
		}

		SavedDirectoryScan saved = new(CurrentVersion, baseDirectory.FullName, directoryWriteTimes, files);

		FileReference tempFile = cacheFile + $".{Guid.NewGuid():N}.tmp";
		try
		{
			DirectoryReference.CreateDirectory(cacheFile.Directory);
			using (FileStream stream = FileReference.Open(tempFile, FileMode.CreateNew, FileAccess.Write, FileShare.None))
			{
				JsonSerializer.Serialize(stream, saved, DirectoryScanningJsonSerializerContext.Default.SavedDirectoryScan);
			}

			// Fails if another process is reading the file, which can save it next time
			FileReference.Move(tempFile, cacheFile, true);
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			_logger.LogDebug("Unable to save {File}: {Message}", cacheFile, ex.Message);
			try
			{
				FileReference.Delete(tempFile);
			}
			catch (Exception deleteEx) when (deleteEx is IOException or UnauthorizedAccessException)
			{
				// Only a stray temporary file is left
			}
		}
	}

	/// <summary>
	/// Returns the saved form of the write times of some directories.
	/// </summary>
	/// <param name="directories">The directories</param>
	/// <param name="times">The write time of each directory</param>
	/// <param name="baseDirectory">Directory that the saved paths are relative to</param>
	/// <returns>
	/// The write time for each directory's saved path, in order of path, so that the same scan always saves the same file
	/// </returns>
	private static Dictionary<string, long> GetSavedWriteTimes(
		IReadOnlyList<DirectoryReference> directories,
		IReadOnlyList<long> times,
		DirectoryReference baseDirectory)
	{
		KeyValuePair<string, long>[] writeTimes = new KeyValuePair<string, long>[directories.Count];
		for (int idx = 0; idx < directories.Count; idx++)
		{
			writeTimes[idx] = new(GetSavedPath(directories[idx], baseDirectory), times[idx]);
		}
		Array.Sort(writeTimes, (x, y) => StringComparer.Ordinal.Compare(x.Key, y.Key));
		return new Dictionary<string, long>(writeTimes, StringComparer.Ordinal);
	}

	/// <summary>
	/// Returns the path that is saved for a file or directory.
	/// </summary>
	/// <param name="location">The file or directory</param>
	/// <param name="baseDirectory">Directory that the saved paths are relative to</param>
	/// <returns>The path relative to the base directory, with forward slashes</returns>
	/// <remarks>
	/// Every platform accepts forward slashes, which JSON doesn't escape, so the saved file is quicker to write and read.
	/// </remarks>
	private static string GetSavedPath(FileSystemReference location, DirectoryReference baseDirectory)
		=> location.MakeRelativeTo(baseDirectory).Replace(Path.DirectorySeparatorChar, '/');

	/// <summary>
	/// Checks whether a saved path is outside the base directory.
	/// </summary>
	/// <param name="savedPath">The path, as <see cref="GetSavedPath"/> returns it</param>
	/// <returns>True if the path climbs out of the base directory or is absolute, as one on another drive is</returns>
	private static bool IsOutsideBaseDirectory(string savedPath)
		=> savedPath == ".." || savedPath.StartsWith("../", StringComparison.Ordinal) || Path.IsPathRooted(savedPath);

	/// <summary>
	/// Reads a directory's write time.
	/// </summary>
	/// <param name="directory">Path to the directory</param>
	/// <param name="attributes">Receives the directory's attributes, or none if it doesn't exist</param>
	/// <returns>The write time in ticks, or <see cref="MissingTime"/> if the directory doesn't exist</returns>
	private static long GetWriteTime(string directory, out FileAttributes attributes)
	{
		if (DirectoryEnumerator.TryGetDirectoryFromPath(directory, out DirectoryEnumerator.Entry entry))
		{
			attributes = entry.Attributes;
			return entry.LastWriteTimeUtc.Ticks;
		}
		attributes = 0;
		return MissingTime;
	}

	/// <summary>
	/// Finds the latest write time that is certainly from before this process started, allowing for file systems that
	/// store write times to the second, or coarser.
	/// </summary>
	/// <returns>
	/// The write time, or the lowest value if the start time is unavailable, so that no scan is saved
	/// </returns>
	private static DateTime GetLatestTimeBeforeProcessStart()
	{
		try
		{
			using Process process = Process.GetCurrentProcess();
			return process.StartTime.ToUniversalTime() - TimeSpan.FromSeconds(2);
		}
		catch (Exception ex) when (ex is InvalidOperationException or NotSupportedException or Win32Exception)
		{
			return DateTime.MinValue;
		}
	}
}
