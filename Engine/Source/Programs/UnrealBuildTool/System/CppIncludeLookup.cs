// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Diagnostics;
using System.Text;
using System.Text.RegularExpressions;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Builds a reverse lookup table for finding all source files that includes a set of headers
	/// </summary>
	class CppIncludeLookup
	{
		[DebuggerDisplay("{File}")]
		class CppIncludeFileInfo
		{
			public FileItem File { get; }
			public List<CppIncludeNameInfo>? IncludedNames { get; set; }
			public DateTime LastWriteTimeUtc { get; set; }

			public CppIncludeFileInfo(FileItem file) => File = file;
		}

		[DebuggerDisplay("{Name}")]
		class CppIncludeNameInfo
		{
			public string Name { get; }
			public List<CppIncludeFileInfo> Files { get; set; } = [];
			public HashSet<CppIncludeNameInfo> IncludedByNames { get; set; } = [];
			public int Index { get; set; }

			public CppIncludeNameInfo(string name) => Name = name;
		}

		const int CurrentVersion = 1;

		static readonly Regex s_sourceFileRegex = new(@"\.(?:c|cpp|cxx)$");
		static readonly Regex s_sourceOrHeaderFileRegex = new(@"\.(?:c|h|cpp|hpp|cxx|hxx)$");

		readonly FileReference _location;
		Dictionary<string, CppIncludeNameInfo> _nameToInfo = new(StringComparer.OrdinalIgnoreCase);

		public CppIncludeLookup(FileReference location)
		{
			_location = location;
		}

		public void Load()
		{
			if (FileReference.Exists(_location))
			{
				using (BinaryArchiveReader reader = new(_location))
				{
					int version = reader.ReadInt();
					if (version == CurrentVersion)
					{
						CppIncludeNameInfo[] nameInfos = reader.ReadArray(() => new CppIncludeNameInfo(reader.ReadString()!))!;
						foreach (CppIncludeNameInfo nameInfo in nameInfos)
						{
							int numFiles = reader.ReadInt();
							for (int idx = 0; idx < numFiles; idx++)
							{
								CppIncludeFileInfo fileInfo = new(reader.ReadCompactFileItem()!);

								int[]? nameIndexes = reader.ReadIntArray();
								if (nameIndexes != null)
								{
									fileInfo.IncludedNames = [.. nameIndexes.Select(x => nameInfos[x])];
									fileInfo.LastWriteTimeUtc = new DateTime(reader.ReadLong(), DateTimeKind.Utc);
								}

								nameInfo.Files.Add(fileInfo);
							}
						}
						_nameToInfo = nameInfos.ToDictionary(x => x.Name, x => x, StringComparer.OrdinalIgnoreCase);
					}
				}
			}
		}

		public void Save()
		{
			using (BinaryArchiveWriter writer = new(_location))
			{
				List<CppIncludeNameInfo> nameInfos = [.. _nameToInfo.Values];
				writer.WriteInt(CurrentVersion);

				Dictionary<CppIncludeNameInfo, int> nameToIndex = new(nameInfos.Count);
				for (int idx = 0; idx < nameInfos.Count; idx++)
				{
					nameToIndex[nameInfos[idx]] = idx;
				}

				writer.WriteList(nameInfos, x => writer.WriteString(x.Name));
				foreach (CppIncludeNameInfo nameInfo in nameInfos)
				{
					writer.WriteInt(nameInfo.Files.Count);
					foreach (CppIncludeFileInfo fileInfo in nameInfo.Files)
					{
						writer.WriteCompactFileItem(fileInfo.File);
						if (fileInfo.IncludedNames == null)
						{
							writer.WriteIntArray(null);
						}
						else
						{
							writer.WriteIntArray([.. fileInfo.IncludedNames.Select(x => nameToIndex[x])]);
							writer.WriteLong(fileInfo.LastWriteTimeUtc.Ticks);
						}
					}
				}
			}
		}

		public IEnumerable<FileItem> FindFiles(IEnumerable<string> names)
		{
			List<CppIncludeNameInfo> nameInfoList = [];
			foreach (string name in names)
			{
				CppIncludeNameInfo? nameInfo;
				if (_nameToInfo.TryGetValue(name, out nameInfo))
				{
					nameInfoList.Add(nameInfo);
				}
			}

			HashSet<CppIncludeNameInfo> nameInfoSet = [.. nameInfoList];
			for (int idx = 0; idx < nameInfoList.Count; idx++)
			{
				CppIncludeNameInfo nameInfo = nameInfoList[idx];
				foreach (CppIncludeNameInfo includedByName in nameInfo.IncludedByNames)
				{
					if (nameInfoSet.Add(includedByName))
					{
						nameInfoList.Add(includedByName);
					}
				}
			}

			return nameInfoSet.SelectMany(x => x.Files).Select(x => x.File);
		}

		public void Update(IEnumerable<DirectoryReference> rootDirs, IEnumerable<FileItem> additionalFiles)
		{
			// Find all the source files in the given root directory
			ConcurrentBag<FileItem> keepFileItems = [.. additionalFiles];
			using (ThreadPoolWorkQueue queue = new())
			{
				foreach (DirectoryReference rootDir in rootDirs)
				{
					DirectoryItem rootDirItem = DirectoryItem.GetItemByDirectoryReference(rootDir);
					queue.Enqueue(() => ScanRootDir(rootDirItem, keepFileItems, queue));
				}
			}

			// Remove any files which no longer exist
			HashSet<FileItem> fileItemsSet = [.. keepFileItems];
			foreach (CppIncludeNameInfo nameInfo in _nameToInfo.Values)
			{
				nameInfo.Files.RemoveAll(x => !fileItemsSet.Contains(x.File));
			}
			fileItemsSet.ExceptWith(_nameToInfo.Values.SelectMany(x => x.Files).Select(x => x.File));

			// Add any new items
			foreach (FileItem fileItem in fileItemsSet)
			{
				CppIncludeNameInfo nameInfo = FindOrAddNameInfo(fileItem.Name);
				nameInfo.Files.Add(new CppIncludeFileInfo(fileItem));
			}

			// Update all the dependencies
			HashSet<CppIncludeFileInfo> files = [];
			using (ThreadPoolWorkQueue queue = new())
			{
				List<CppIncludeFileInfo> rootFiles = [.. _nameToInfo.Values.Where(x => s_sourceFileRegex.IsMatch(x.Name)).SelectMany(x => x.Files)];
				foreach (CppIncludeFileInfo fileInfo in rootFiles)
				{
					queue.Enqueue(() => ScanDependencies(fileInfo, files, queue));
				}
			}

			// Build the inverse lookup from name to files
			foreach (CppIncludeNameInfo nameInfo in _nameToInfo.Values)
			{
				foreach (CppIncludeFileInfo fileInfo in nameInfo.Files)
				{
					if (fileInfo.IncludedNames != null)
					{
						foreach (CppIncludeNameInfo includeNameInfo in fileInfo.IncludedNames)
						{
							includeNameInfo.IncludedByNames.Add(nameInfo);
						}
					}
				}
			}
		}

		void ScanDependencies(CppIncludeFileInfo fileInfo, HashSet<CppIncludeFileInfo> files, ThreadPoolWorkQueue queue)
		{
			if (!fileInfo.File.Exists)
			{
				return;
			}
			// Update names for this file
			if (fileInfo.IncludedNames == null || fileInfo.File.LastWriteTimeUtc != fileInfo.LastWriteTimeUtc)
			{
				byte[] data = FileReference.ReadAllBytes(fileInfo.File.Location);

				List<string> names = [];
				FindIncludes(data, names);

				lock (_nameToInfo)
				{
					fileInfo.IncludedNames = names.ConvertAll(x => FindOrAddNameInfo(x));
					fileInfo.LastWriteTimeUtc = fileInfo.File.LastWriteTimeUtc;
				}
			}

			// Update all the files that 
			lock (files)
			{
				foreach (CppIncludeFileInfo includedFile in fileInfo.IncludedNames.SelectMany(x => x.Files))
				{
					if (files.Add(includedFile))
					{
						queue.Enqueue(() => ScanDependencies(includedFile, files, queue));
					}
				}
			}
		}

		static void ScanRootDir(DirectoryItem dirItem, ConcurrentBag<FileItem> fileItems, ThreadPoolWorkQueue queue)
		{
			foreach (DirectoryReference extensionDir in Unreal.GetExtensionDirs(dirItem.Location))
			{
				DirectoryItem extensionDirItem = DirectoryItem.GetItemByDirectoryReference(extensionDir);

				DirectoryItem pluginsDirItem = DirectoryItem.Combine(extensionDirItem, "Plugins");
				if (pluginsDirItem.Exists)
				{
					queue.Enqueue(() => ScanPluginDir(pluginsDirItem, fileItems, queue));
				}

				DirectoryItem sourceDirItem = DirectoryItem.Combine(extensionDirItem, "Source");
				if (sourceDirItem.Exists)
				{
					queue.Enqueue(() => ScanSourceDir(sourceDirItem, fileItems, queue));
				}
			}
		}

		static void ScanPluginDir(DirectoryItem dirItem, ConcurrentBag<FileItem> fileItems, ThreadPoolWorkQueue queue)
		{
			if (dirItem.EnumerateFiles().Any(x => x.HasExtension(".uplugin")))
			{
				DirectoryItem sourceDirItem = DirectoryItem.Combine(dirItem, "Source");
				if (sourceDirItem.Exists)
				{
					queue.Enqueue(() => ScanSourceDir(sourceDirItem, fileItems, queue));
				}
			}
			else
			{
				foreach (DirectoryItem subDirItem in dirItem.EnumerateDirectories())
				{
					queue.Enqueue(() => ScanPluginDir(subDirItem, fileItems, queue));
				}
			}
		}

		static void ScanSourceDir(DirectoryItem dirItem, ConcurrentBag<FileItem> fileItems, ThreadPoolWorkQueue queue)
		{
			foreach (DirectoryItem subDirItem in dirItem.EnumerateDirectories())
			{
				queue.Enqueue(() => ScanSourceDir(subDirItem, fileItems, queue));
			}
			foreach (FileItem fileItem in dirItem.EnumerateFiles().Where(x => s_sourceOrHeaderFileRegex.IsMatch(x.Name)))
			{
				fileItems.Add(fileItem);
			}
		}

		CppIncludeNameInfo FindOrAddNameInfo(string name)
		{
			CppIncludeNameInfo? nameInfo;
			if (!_nameToInfo.TryGetValue(name, out nameInfo))
			{
				nameInfo = new CppIncludeNameInfo(name);
				_nameToInfo.Add(name, nameInfo);
			}
			return nameInfo;
		}

		const string IncludeText = "include";
		static readonly ReadOnlyMemory<byte> s_includeBytes = Encoding.UTF8.GetBytes(IncludeText);
		static readonly sbyte[] s_skipTable = CreateSkipTable();

		static sbyte[] CreateSkipTable()
		{
			sbyte[] table = new sbyte[256];
			for (int idx = 0; idx < 256; idx++)
			{
				table[idx] = (sbyte)IncludeText.Length;
			}
			for (int idx = IncludeText.Length - 1; idx >= 0; idx--)
			{
				table[IncludeText[idx]] = (sbyte)-idx;
			}
			return table;
		}

		static void FindIncludes(ReadOnlySpan<byte> span, List<string> names)
		{
			ReadOnlySpan<byte> includeSpan = s_includeBytes.Span;

			int idx = IncludeText.Length;
			while (idx < span.Length)
			{
				int skip = s_skipTable[span[idx]];
				idx += skip;

				if (skip > 0)
				{
					continue;
				}

				byte[]? name = ParseIncludeName(span, idx);
				if (name != null)
				{
					names.Add(Encoding.UTF8.GetString(name));
				}

				idx += includeSpan.Length;
			}
		}

		static byte[]? ParseIncludeName(ReadOnlySpan<byte> span, int idx)
		{
			ReadOnlySpan<byte> includeSpan = s_includeBytes.Span;
			if (!span.Slice(idx).StartsWith(includeSpan))
			{
				return null;
			}

			// Check it's an include directive
			int minIdx = idx;
			for (; ; )
			{
				byte character = span[--minIdx];
				if (character == '#')
				{
					break;
				}
				if (character != ' ' && character != '\t')
				{
					return null;
				}
				if (minIdx == 1)
				{
					return null;
				}
			}
			for (; minIdx > 0;)
			{
				byte character = span[--minIdx];
				if (character == '\n')
				{
					break;
				}
				if (character != ' ' && character != '\t')
				{
					return null;
				}
			}

			// Scan to the start of the filename
			int minNameIdx = idx + includeSpan.Length;
			if (minNameIdx + 1 >= span.Length)
			{
				return null;
			}
			for (; ; )
			{
				byte character = span[minNameIdx++];
				if (character == '\"' || character == '<')
				{
					break;
				}
				if (character != ' ' && character != '\t')
				{
					return null;
				}
				if (minNameIdx + 1 >= span.Length)
				{
					return null;
				}
			}

			// Scan to the end of the included file. Update MinNameIndex to the start of the filename.
			int maxNameIdx = minNameIdx;
			for (; ; maxNameIdx++)
			{
				byte character = span[maxNameIdx];
				if (character == '\"' || character == '>')
				{
					break;
				}
				if (character == '/' || character == '\\')
				{
					minNameIdx = maxNameIdx + 1;
				}
				if (maxNameIdx + 1 >= span.Length)
				{
					return null;
				}
			}

			// Normalize the filename
			byte[] name = new byte[maxNameIdx - minNameIdx];
			span.Slice(minNameIdx, maxNameIdx - minNameIdx).CopyTo(name);
			return name;
		}
	}
}
