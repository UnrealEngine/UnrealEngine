// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;

namespace UnrealGameSync
{
	/// <summary>
	/// One location (plugin or project root, or a shallow directory) whose files a sync filter change will remove.
	/// </summary>
	public class FilterChangeImpactGroup
	{
		/// <summary>
		/// Workspace-relative directory the files were grouped under, forward slashes.
		/// </summary>
		public string Name { get; }

		/// <summary>
		/// Depot paths of the files in this group.
		/// These are the keys of WorkspaceUpdateContext.DeleteFiles.
		/// </summary>
		public List<string> DepotPaths { get; } = new List<string>();

		/// <summary>
		/// Bytes currently on disk for this group.
		/// Files missing from disk contribute zero.
		/// </summary>
		public long Bytes { get; set; }

		public FilterChangeImpactGroup(string name)
		{
			Name = name;
		}
	}

	/// <summary>
	/// What a sync filter change will do to the workspace,
	/// measured on disk before anything is removed so the delete prompt can show sizes instead of a bare file count.
	/// </summary>
	public class FilterChangeImpact
	{
		/// <summary>
		/// Number of files the new filter excludes that are currently synced.
		/// </summary>
		public int RemoveFileCount { get; set; }

		/// <summary>
		/// Bytes those files occupy on disk right now.
		/// </summary>
		public long RemoveBytes { get; set; }

		/// <summary>
		/// Files Perforce has synced that are not present on disk (deleted locally, or a failed sync).
		/// They cost nothing to remove.
		/// </summary>
		public int RemoveMissingOnDisk { get; set; }

		/// <summary>
		/// Removed files grouped by location, largest first.
		/// </summary>
		public List<FilterChangeImpactGroup> Groups { get; } = new List<FilterChangeImpactGroup>();

		/// <summary>
		/// Measures the files a filter change removes: size on disk per file, grouped by the nearest ancestor directory
		/// that holds a .uplugin or .uproject (falling back to the first three path components).
		/// Sizes are read from disk in parallel with a capped degree of parallelism,
		/// because a 2M-file removal set is bound by directory enumeration latency, not CPU.
		/// </summary>
		/// <param name="removeFiles">Depot path and local path of every file to remove</param>
		/// <param name="localRoot">Workspace root, which group names are made relative to</param>
		/// <param name="onProgress">Optional callback with the number of files measured so far, called from arbitrary threads at most a few times per second</param>
		/// <param name="cancellationToken">Stops the disk walk with an OperationCanceledException</param>
		public static FilterChangeImpact Measure(IReadOnlyList<(string DepotFile, string LocalPath)> removeFiles, DirectoryReference localRoot, Action<int>? onProgress = null, CancellationToken cancellationToken = default)
		{
			FilterChangeImpact impact = new FilterChangeImpact();
			impact.RemoveFileCount = removeFiles.Count;
			if (removeFiles.Count == 0)
			{
				return impact;
			}

			string rootPrefix = localRoot.FullName.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar) + Path.DirectorySeparatorChar;

			// Directory -> group name, shared across threads.
			// Most files share a directory with thousands of siblings, so this cache is what keeps the grouping cheap.
			ConcurrentDictionary<string, string> directoryToGroup = new ConcurrentDictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			ConcurrentDictionary<string, FilterChangeImpactGroup> groups = new ConcurrentDictionary<string, FilterChangeImpactGroup>(StringComparer.OrdinalIgnoreCase);

			long totalBytes = 0;
			int missing = 0;
			int measured = 0;
			long lastReportTicks = Environment.TickCount64;
			object reportLock = new object();

			ParallelOptions options = new ParallelOptions { MaxDegreeOfParallelism = Math.Min(8, Environment.ProcessorCount), CancellationToken = cancellationToken };
			Parallel.ForEach(removeFiles, options, file =>
			{
				long bytes = 0;
				try
				{
					FileInfo info = new FileInfo(file.LocalPath);
					if (info.Exists)
					{
						bytes = info.Length;
					}
					else
					{
						Interlocked.Increment(ref missing);
					}
				}
				catch (Exception)
				{
					// PathTooLong, access denied: treat as absent.
					// Perforce may believe it synced a path it could not write.
					Interlocked.Increment(ref missing);
				}

				string directory = Path.GetDirectoryName(file.LocalPath) ?? string.Empty;
				string groupName = directoryToGroup.GetOrAdd(directory, d => FindGroupName(d, rootPrefix, directoryToGroup));
				FilterChangeImpactGroup group = groups.GetOrAdd(groupName, n => new FilterChangeImpactGroup(n));
				lock (group)
				{
					group.DepotPaths.Add(file.DepotFile);
					group.Bytes += bytes;
				}
				Interlocked.Add(ref totalBytes, bytes);

				int done = Interlocked.Increment(ref measured);
				if (onProgress != null && (done & 1023) == 0)
				{
					long now = Environment.TickCount64;
					if (now - Interlocked.Read(ref lastReportTicks) > 250)
					{
						lock (reportLock)
						{
							if (now - lastReportTicks > 250)
							{
								lastReportTicks = now;
								onProgress(done);
							}
						}
					}
				}
			});

			impact.RemoveBytes = totalBytes;
			impact.RemoveMissingOnDisk = missing;
			impact.Groups.AddRange(groups.Values.OrderByDescending(g => g.Bytes).ThenByDescending(g => g.DepotPaths.Count).ThenBy(g => g.Name, StringComparer.OrdinalIgnoreCase));
			return impact;
		}

		/// <summary>
		/// Walks up from a directory to the nearest ancestor containing a .uplugin or .uproject, stopping at the workspace root.
		/// Falls back to the first three components under the root so unrelated content still groups sensibly.
		/// Visited directories at or below the group are cached so the walk is paid once per directory tree.
		/// </summary>
		internal static string FindGroupName(string directory, string rootPrefix, ConcurrentDictionary<string, string> cache)
		{
			// UE layout convention: the directory that owns the outermost "Content" folder is the plugin or project.
			// The marker walk never climbs above it, so content whose plugin directory is already gone from disk
			// is still attributed to that plugin rather than to whatever ancestor happens to exist.
			string relative = ToRelative(directory, rootPrefix);
			string[] parts = relative.Split('/', StringSplitOptions.RemoveEmptyEntries);
			int contentIndex = Array.FindIndex(parts, p => p.Equals("Content", StringComparison.OrdinalIgnoreCase));
			string? contentOwner = contentIndex > 0 ? string.Join("/", parts.Take(contentIndex)) : null;
			string? contentOwnerAbs = contentOwner != null ? rootPrefix + contentOwner.Replace('/', Path.DirectorySeparatorChar) : null;

			List<string> visited = new List<string>();
			string? current = directory;
			string? result = null;
			while (current != null && current.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase))
			{
				if (cache.TryGetValue(current, out string? cached))
				{
					result = cached;
					break;
				}
				visited.Add(current);
				if (DirectoryHoldsPluginOrProject(current))
				{
					result = ToRelative(current, rootPrefix);
					break;
				}
				if (contentOwnerAbs != null && current.Equals(contentOwnerAbs, StringComparison.OrdinalIgnoreCase))
				{
					// Reached the Content owner without finding a marker: it is the group by convention.
					result = contentOwner;
					break;
				}
				current = Path.GetDirectoryName(current);
			}

			if (result == null)
			{
				// No Content folder in the path and no marker on disk: keep the first three components so
				// unrelated trees still group into something readable.
				result = string.Join("/", parts.Take(Math.Min(3, parts.Length)));
				if (result.Length == 0)
				{
					result = "(workspace root)";
				}
			}

			// Only directories at or below the group may be cached with it.
			// The fallback walk also visits ancestors above the group, which later sibling trees share and may group differently.
			string groupAbs = rootPrefix + result.Replace('/', Path.DirectorySeparatorChar);
			foreach (string dir in visited)
			{
				if (dir.Equals(groupAbs, StringComparison.OrdinalIgnoreCase) || dir.StartsWith(groupAbs + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
				{
					cache.TryAdd(dir, result);
				}
			}
			return result;
		}

		static bool DirectoryHoldsPluginOrProject(string directory)
		{
			try
			{
				// Existence check first: enumerating a missing directory throws,
				// and a removal set whose content is already gone locally hits that once per directory level.
				if (!Directory.Exists(directory))
				{
					return false;
				}
				return Directory.EnumerateFiles(directory, "*.uplugin").Any() || Directory.EnumerateFiles(directory, "*.uproject").Any();
			}
			catch (Exception)
			{
				return false;
			}
		}

		static string ToRelative(string directory, string rootPrefix)
		{
			string relative = directory.Length > rootPrefix.Length ? directory.Substring(rootPrefix.Length) : string.Empty;
			return relative.Replace(Path.DirectorySeparatorChar, '/');
		}
	}
}
