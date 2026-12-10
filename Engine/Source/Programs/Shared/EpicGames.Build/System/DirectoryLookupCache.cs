// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using System.Collections.Generic;
using EpicGames.Core;
using System.Linq;

namespace UnrealBuildBase
{
	public static class DirectoryLookupCache
	{
		public static bool FileExists(FileReference file)
		{
			return FileItem.GetItemByFileReference(file).Exists;
		}

		public static bool DirectoryExists(DirectoryReference directory)
		{
			return DirectoryItem.GetItemByDirectoryReference(directory).Exists;
		}

		public static bool DirectoryExistsAndContainsFiles(DirectoryReference directory, SearchOption searchOption = SearchOption.TopDirectoryOnly)
		{
			DirectoryItem item = DirectoryItem.GetItemByDirectoryReference(directory);
			return item.Exists && item.ContainsFiles(searchOption);
		}

		public static IEnumerable<FileReference> EnumerateFiles(DirectoryReference directory)
		{
			return DirectoryItem.GetItemByDirectoryReference(directory).EnumerateFiles().Select(x => x.Location);
		}

		public static IEnumerable<DirectoryReference> EnumerateDirectories(DirectoryReference directory)
		{
			return DirectoryItem.GetItemByDirectoryReference(directory).EnumerateDirectories().Select(x => x.Location);
		}

		public static void InvalidateCachedDirectory(DirectoryReference directory)
		{
			DirectoryItem.GetItemByDirectoryReference(directory).ResetCachedInfo();
		}
	}
}
