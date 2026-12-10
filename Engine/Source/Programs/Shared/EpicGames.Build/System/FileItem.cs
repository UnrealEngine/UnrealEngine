// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildBase
{
	/// <summary>
	/// Represents a file on disk that is used as an input or output of a build action. FileItem instances are unique for a given path. Use FileItem.GetItemByFileReference 
	/// to get the FileItem for a specific path.
	/// </summary>
	public class FileItem
	{
		/// <summary>
		/// The directory containing this file
		/// </summary>
		Lazy<DirectoryItem> _cachedDirectory;

		/// <summary>
		/// Location of this file
		/// </summary>
		public required FileReference Location { get; init; }

		/// <summary>
		/// Name of this file
		/// </summary>
		public required string Name { get; init; }

		/// <summary>
		/// Full name of this file
		/// </summary>
		public string FullName => Location.FullName;

		/// <summary>
		/// Accessor for the absolute path to the file
		/// </summary>
		public string AbsolutePath => Location.FullName;

		/// <summary>
		/// Gets the directory that this file is in
		/// </summary>
		public DirectoryItem Directory => _cachedDirectory.Value;

		/// <summary>
		/// Whether the file exists.
		/// </summary>
		public bool Exists => Update()._attributes != 0;

		/// <summary>
		/// Size of the file if it exists, otherwise -1
		/// </summary>
		public long Length => UpdateCheckPlaceholder("Length")._length;

		/// <summary>
		/// The attributes for this file
		/// </summary>
		public FileAttributes Attributes => Update()._attributes;

		/// <summary>
		/// The last write time of the file.
		/// </summary>
		public DateTime LastWriteTimeUtc => UpdateCheckPlaceholder("LastWriteTimeUtc")._lastWriteTimeUtc;

		/// <summary>
		/// The creation time of the file.
		/// </summary>
		public DateTime CreationTimeUtc => UpdateCheckPlaceholder("CreationTimeUtc")._creationTimeUtc;

		/// <summary>
		/// Determines if the file has the given extension
		/// </summary>
		/// <param name="extension">The extension to check for</param>
		/// <returns>True if the file has the given extension, false otherwise</returns>
		public bool HasExtension(string extension) => Location.HasExtension(extension);

		/// <summary>
		/// Gets the directory containing this file
		/// </summary>
		/// <returns>DirectoryItem for the directory containing this file</returns>
		public DirectoryItem GetDirectoryItem() => Directory;

		/// <summary>
		/// Updates the cached directory for this file. Used by DirectoryItem when enumerating files, to avoid having to look this up later.
		/// </summary>
		/// <param name="directory">The directory that this file is in</param>
		public void UpdateCachedDirectory(DirectoryItem directory)
		{
			Debug.Assert(directory.Location == Location.Directory);
			if (!_cachedDirectory.IsValueCreated)
			{
				_cachedDirectory = new(directory);
			}
		}

		/// <summary>
		/// Returns true if file is a placeholder file which can only be used to check if it exists. Length, create/write date are not valid
		/// </summary>
		public bool IsPlaceholder => Update()._length == long.MaxValue;

		/// <summary>
		/// Gets a FileItem corresponding to the given path
		/// </summary>
		/// <param name="filePath">Path for the FileItem</param>
		/// <returns>The FileItem that represents the given file path.</returns>
		public static FileItem GetItemByPath(string filePath) => GetItemByFileReference(new(filePath));

		/// <summary>
		/// Gets a FileItem for a given path
		/// </summary>
		/// <param name="info">Information about the file</param>
		/// <returns>The FileItem that represents the given a full file path.</returns>
		public static FileItem GetItemByFileInfo(FileInfo info) => GetItemByFileReference(new(info));

		/// <summary>
		/// Gets a FileItem for a given path
		/// </summary>
		/// <param name="location">Location of the file</param>
		/// <returns>The FileItem that represents the given a full file path.</returns>
		public static FileItem GetItemByFileReference(FileReference location)
			=> s_uniqueSourceFileMap.GetOrAdd(location, static loc => new FileItem(loc, loc.GetFileName(), null, null));

		/// <summary>
		/// Deletes the file.
		/// </summary>
		public void Delete(ILogger logger)
		{
			Debug.Assert(Exists);

			int maxRetryCount = 3;
			int deleteTryCount = 0;
			bool fileDeletedSuccessfully = false;
			do
			{
				// If this isn't the first time through, sleep a little before trying again
				if (deleteTryCount > 0)
				{
					Thread.Sleep(1000);
				}
				deleteTryCount++;
				try
				{
					// Delete the destination file if it exists
					FileInfo deletedFileInfo = new(AbsolutePath);
					if (deletedFileInfo.Exists)
					{
						deletedFileInfo.IsReadOnly = false;
						deletedFileInfo.Delete();
					}
					// Success!
					fileDeletedSuccessfully = true;
				}
				catch (Exception ex)
				{
					logger.LogInformation(ex, "Failed to delete file '{Location}'", Location);
					logger.LogInformation("    Exception: {Message}", ex.Message);
					if (deleteTryCount < maxRetryCount)
					{
						logger.LogInformation("Attempting to retry...");
					}
					else
					{
						logger.LogError("ERROR: Exhausted all retries!");
					}
				}
			}
			while (!fileDeletedSuccessfully && (deleteTryCount < maxRetryCount));
		}

		/// <summary>
		/// Resets the cached file info
		/// </summary>
		public void ResetCachedInfo()
		{
			_info = null;
		}

		/// <summary>
		/// Resets the cached info, if the FileInfo is not found don't create a new entry
		/// </summary>
		public static void ResetCachedInfo(string path)
		{
			if (s_uniqueSourceFileMap.TryGetValue(new(path), out FileItem? result))
			{
				result.ResetCachedInfo();
			}
		}

		/// <summary>
		/// Resets all cached file info. Significantly reduces performance; do not use unless strictly necessary.
		/// </summary>
		[SuppressMessage("Naming", "CA1707:Identifiers should not contain underscores", Justification = "The _SLOW suffix warns callers about the cost")]
		public static void ResetAllCachedInfo_SLOW()
		{
			s_uniqueSourceFileMap.Values.AsParallel().ForAll(item => item.ResetCachedInfo());
		}

		/// <summary>
		/// Return the path to this FileItem to debugging
		/// </summary>
		/// <returns>Absolute path to this file item</returns>
		public override string ToString() => Location.ToString();

		/// <summary>
		/// Sort file items by full path
		/// </summary>
		public static readonly IComparer<FileItem?> SortByPath = new SortByPathComparer();

		/// <summary>
		/// For debugging purposes, to know if info has been populated
		/// </summary>
		public bool HasInfo => _info != null;

		[SetsRequiredMembers]
		internal FileItem(FileReference location, string name, Info? info, DirectoryItem? directory)
		{
			Location = location;
			Name = name;
			_info = info;

			_cachedDirectory = directory != null
				? new(directory)
				: new(() => DirectoryItem.GetItemByDirectoryReference(location.Directory));
		}

		private Info Update()
		{
			if (_info != null)
			{
				return _info;
			}

			Info newInfo = new();
			if (DirectoryEnumerator.TryGetFileFromPath(FullName, out DirectoryEnumerator.Entry entry))
			{
				newInfo._attributes = entry.Attributes;
				newInfo._length = entry.Size;
				newInfo._lastWriteTimeUtc = entry.LastWriteTimeUtc;
				newInfo._creationTimeUtc = entry.CreationTimeUtc;
			}
			_info = newInfo;
			return newInfo;
		}

		private Info UpdateCheckPlaceholder(string property)
		{
			Info info = Update();
			if (info._length == long.MaxValue)
			{
				throw new Exception($"{property} can't be accessed, file {FullName} is placeholder");
			}
			return info;
		}

		internal void Update(DirectoryEnumerator.Entry entry, bool force)
		{
			if (_info == null || force)
			{
				_info = new() { _attributes = entry.Attributes, _length = entry.Size, _lastWriteTimeUtc = entry.LastWriteTimeUtc, _creationTimeUtc = entry.CreationTimeUtc };
			}
		}

		/// <summary>
		/// A case-insensitive dictionary that's used to map each unique file name to a single FileItem object.
		/// </summary>
		internal static ConcurrentDictionary<FileReference, FileItem> s_uniqueSourceFileMap = new(-1, 100000);// [];

		internal class Info
		{
			internal FileAttributes _attributes;
			internal long _length;
			internal DateTime _lastWriteTimeUtc;
			internal DateTime _creationTimeUtc;
		}

		Info? _info;

		class SortByPathComparer : IComparer<FileItem?>
		{
			public int Compare(FileItem? a, FileItem? b)
			{
				if (a != null && b != null)
				{
					return a.Location.CompareTo(b.Location);
				}
				if (a == b)
				{
					return 0;
				}
				if (a is null)
				{
					return -1;
				}
				return 1;
			}
		}
	}

	/// <summary>
	/// Helper functions for serialization
	/// </summary>
	public static class FileItemExtensionMethods
	{
		/// <summary>
		/// Read a file item from a binary archive
		/// </summary>
		/// <param name="reader">Reader to serialize data from</param>
		/// <returns>Instance of the serialized file item</returns>
		public static FileItem? ReadFileItem(this BinaryArchiveReader reader)
		{
			return reader.ReadObjectReference(reader => FileItem.GetItemByFileReference(reader.ReadFileReference()));
		}

		/// <summary>
		/// Write a file item to a binary archive
		/// </summary>
		/// <param name="writer">Writer to serialize data to</param>
		/// <param name="fileItem">File item to write</param>
		public static void WriteFileItem(this BinaryArchiveWriter writer, FileItem? fileItem)
		{
			writer.WriteObjectReference(fileItem!, () => writer.WriteFileReference(fileItem!.Location));
		}

		/// <summary>
		/// Read a file item as a DirectoryItem and name. This is slower than reading it directly, but results in a significantly smaller archive
		/// where most files are in the same directories.
		/// </summary>
		/// <param name="reader">Archive to read from</param>
		/// <returns>FileItem read from the archive</returns>
		[MethodImpl(MethodImplOptions.AggressiveInlining)]
		static FileItem ReadCompactFileItemData(this BinaryArchiveReader reader)
		{
			DirectoryItem directory = reader.ReadDirectoryItem()!;
			string name = reader.ReadString()!;
			FileReference fileRef = FileReference.Combine(directory.Location, name);
			FileItem fileItem = FileItem.s_uniqueSourceFileMap.GetOrAdd(fileRef, loc => new FileItem(loc, name, null, directory));
			fileItem.UpdateCachedDirectory(directory);
			return fileItem;
		}

		/// <summary>
		/// Read a file item in a format which de-duplicates directory names.
		/// </summary>
		/// <param name="reader">Reader to serialize data from</param>
		/// <returns>Instance of the serialized file item</returns>
		[MethodImpl(MethodImplOptions.AggressiveInlining)]
		public static FileItem ReadCompactFileItem(this BinaryArchiveReader reader)
		{
			// Use lambda that doesn't require anything to be captured thus eliminating an allocation.
			return reader.ReadObjectReference(ReadCompactFileItemData)!;
		}

		/// <summary>
		/// Writes a file item in a format which de-duplicates directory names.
		/// </summary>
		/// <param name="writer">Writer to serialize data to</param>
		/// <param name="fileItem">File item to write</param>
		public static void WriteCompactFileItem(this BinaryArchiveWriter writer, FileItem fileItem)
		{
			// Use lambda that doesn't require anything to be captured thus eliminating an allocation.
			writer.WriteObjectReference<FileItem>(fileItem, (writer, fileItem) =>
			{
				writer.WriteDirectoryItem(fileItem.GetDirectoryItem());
				writer.WriteString(fileItem.Name);
			});
		}
	}
}
