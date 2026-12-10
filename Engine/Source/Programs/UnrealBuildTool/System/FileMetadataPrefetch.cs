// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#define UBT_PREFETCH_ENABLED

using System.Collections.Concurrent;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Prefetches metadata from the filesystem, by populating FileItem and DirectoryItem objects for requested directory trees. Since 
	/// </summary>
	static class FileMetadataPrefetch
	{
		// TODO: This can never be cancelled, should it be wired up or removed?
		/// <summary>
		/// Used to cancel any queued tasks
		/// </summary>
		static readonly CancellationTokenSource s_cancelSource = new();

		/// <summary>
		/// The cancellation token
		/// </summary>
		static readonly CancellationToken s_cancelToken = s_cancelSource.Token;

		/// <summary>
		/// Set of all the directory trees that have been queued up, to save adding any more than once.
		/// </summary>
		static readonly ConcurrentDictionary<DirectoryReference, Lazy<Task>> s_queuedDirectories = new();

		/// <summary>
		/// Enqueue the engine directory for prefetching
		/// </summary>
		public static Task QueueEngineDirectory()
		{
#if UBT_PREFETCH_ENABLED
			return s_queuedDirectories.GetOrAdd(Unreal.EngineDirectory, new Lazy<Task>(() =>
			{
				return Task.Run(() =>
				{
					//using ITimelineEvent _ = Timeline.ScopeEvent("PrefetchEngineDir");
					ParallelQueue queue = new();
					queue.Enqueue(() => ScanEngineDirectory(queue));
					queue.Drain();
				});
			})).Value;
#else
			return Task.CompletedTask;
#endif
		}

		/// <summary>
		/// Enqueue a project directory for prefetching
		/// </summary>
		/// <param name="projectDirectory">The project directory to prefetch</param>
		public static Task QueueProjectDirectory(DirectoryReference projectDirectory)
		{
#if UBT_PREFETCH_ENABLED
			return s_queuedDirectories.GetOrAdd(projectDirectory, new Lazy<Task>(() =>
			{
				return Task.Run(() =>
				{
					//using ITimelineEvent _ = Timeline.ScopeEvent("PrefetchProjectDir");
					ParallelQueue queue = new();
					queue.Enqueue(() => ScanProjectDirectory(queue, DirectoryItem.GetItemByDirectoryReference(projectDirectory)));
					queue.Drain();
				});
			})).Value;
#else
			return Task.CompletedTask;
#endif
		}

		/// <summary>
		/// Enqueue a directory tree for prefetching
		/// </summary>
		/// <param name="directories">Directory to start searching from</param>
		public static Task QueueDirectoryTrees(IEnumerable<DirectoryItem?> directories)
		{
#if UBT_PREFETCH_ENABLED
			return Task.Run(() =>
			{
				//using ITimelineEvent _ = Timeline.ScopeEvent("PrefetchDir");
				ParallelQueue queue = new();
				foreach (DirectoryItem? dir in directories)
				{
					if (dir != null)
					{
						queue.Enqueue(() => ScanDirectoryTree(queue, dir));
					}
				}
				queue.Drain();
			});
#else
			return Task.CompletedTask;
#endif
		}

		/// <summary>
		/// Stop prefetching items, and cancel all pending tasks. synchronous.
		/// </summary>
		public static void Stop()
		{
#if UBT_PREFETCH_ENABLED
			foreach (Lazy<Task> directory in s_queuedDirectories.Values)
			{
				directory.Value.Wait();
			}
			s_queuedDirectories.Clear();
#endif
		}

		/// <summary>
		/// Scans the engine directory, adding tasks for subdirectories
		/// </summary>
		static void ScanEngineDirectory(ParallelQueue queue)
		{
			foreach (DirectoryReference extensionDir in Unreal.GetExtensionDirs(Unreal.EngineDirectory))
			{
				DirectoryItem baseDirectory = DirectoryItem.GetItemByDirectoryReference(extensionDir);
				baseDirectory.CacheDirectories();

				DirectoryItem basePluginsDirectory = DirectoryItem.Combine(baseDirectory, "Plugins");
				queue.Enqueue(() => ScanPluginFolder(queue, basePluginsDirectory));

				DirectoryItem baseSourceDirectory = DirectoryItem.Combine(baseDirectory, "Source");
				baseSourceDirectory.CacheDirectories();

				DirectoryItem baseSourceRuntimeDirectory = DirectoryItem.Combine(baseSourceDirectory, "Runtime");
				queue.Enqueue(() => ScanDirectoryTree(queue, baseSourceRuntimeDirectory));

				DirectoryItem baseSourceDeveloperDirectory = DirectoryItem.Combine(baseSourceDirectory, "Developer");
				queue.Enqueue(() => ScanDirectoryTree(queue, baseSourceDeveloperDirectory));

				DirectoryItem baseSourceEditorDirectory = DirectoryItem.Combine(baseSourceDirectory, "Editor");
				queue.Enqueue(() => ScanDirectoryTree(queue, baseSourceEditorDirectory));
			}
		}

		/// <summary>
		/// Scans a project directory, adding tasks for subdirectories
		/// </summary>
		/// <param name="queue">The project directory to search</param>
		/// <param name="projectDirectory">The project directory to search</param>
		static void ScanProjectDirectory(ParallelQueue queue, DirectoryItem projectDirectory)
		{
			foreach (DirectoryReference extensionDir in Unreal.GetExtensionDirs(projectDirectory.Location))
			{
				DirectoryItem baseDirectory = DirectoryItem.GetItemByDirectoryReference(extensionDir);
				baseDirectory.CacheDirectories();

				DirectoryItem basePluginsDirectory = DirectoryItem.Combine(baseDirectory, "Plugins");
				queue.Enqueue(() => ScanPluginFolder(queue, basePluginsDirectory));

				DirectoryItem baseSourceDirectory = DirectoryItem.Combine(baseDirectory, "Source");
				queue.Enqueue(() => ScanDirectoryTree(queue, baseSourceDirectory));
			}
		}

		/// <summary>
		/// Scans a plugin parent directory, adding tasks for subdirectories
		/// </summary>
		/// <param name="queue">Root of the directory tree</param>
		/// <param name="directory">The directory which may contain plugin directories</param>
		static void ScanPluginFolder(ParallelQueue queue, DirectoryItem directory)
		{
			if (s_cancelToken.IsCancellationRequested || directory.TryGetFile(".ubtignore", out FileItem? _))
			{
				return;
			}

			foreach (DirectoryItem subDirectory in directory.EnumerateDirectories())
			{
				if (subDirectory.EnumerateFiles().Any((fi) => fi.HasExtension(".uplugin")))
				{
					queue.Enqueue(() => ScanDirectoryTree(queue, DirectoryItem.Combine(subDirectory, "Source")));
				}
				else if (!subDirectory.TryGetFile(".ubtignore", out FileItem? outFile))
				{
					queue.Enqueue(() => ScanPluginFolder(queue, subDirectory));
				}
			}
		}

		/// <summary>
		/// Scans an arbitrary directory tree
		/// </summary>
		/// <param name="queue">Root of the directory tree</param>
		/// <param name="directory">Root of the directory tree</param>
		static void ScanDirectoryTree(ParallelQueue queue, DirectoryItem directory)
		{
			if (s_cancelToken.IsCancellationRequested || directory.TryGetFile(".ubtignore", out FileItem? _))
			{
				return;
			}

			foreach (DirectoryItem subDirectory in directory.EnumerateDirectories())
			{
				queue.Enqueue(() => ScanDirectoryTree(queue, subDirectory));
			}
		}
	}
}
