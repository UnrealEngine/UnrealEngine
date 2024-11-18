// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using UnrealBuildBase;

/// <summary>
/// Named cpp root folders
/// </summary>
public enum CppRootPathFolder
{
	/// <summary>
	/// Project folder. Can be both inside and outside Root so this must be first
	/// </summary>
	Project,

	/// <summary>
	/// UE Root folder 
	/// </summary>
	Root,

	/// <summary>
	/// Compiler folder
	/// </summary>
	Compiler,

	/// <summary>
	/// Toolchain folder (if needed)
	/// </summary>
	Toolchain,

	/// <summary>
	/// WindowsSDK folder (if needed)
	/// </summary>
	WinSDK,

	/// <summary>
	///  Additional platform SDK folder (if needed)
	/// </summary>
	PlatformSDK,

	/// <summary>
	/// Analyzer folder (if needed)
	/// </summary>
	Analyzer,
}

/// <summary>
/// Encapsulates the roots used for cache and vfs
/// </summary>
class CppRootPaths : IEnumerable<(DirectoryReference vfs, DirectoryReference local)>
{
	private static readonly DirectoryReference _vfsRootPath = new(OperatingSystem.IsWindows() ? "Z:/UEVFS" : "/UEVFS");

	/// <summary>
	/// Default constructor
	/// </summary>
	public CppRootPaths()
	{
		_lookup = [];
		_extras = [];
	}

	/// <summary>
	/// Archive reader constructor
	/// </summary>
	public CppRootPaths(BinaryArchiveReader Reader)
	{
		{
			int count = Reader.ReadInt();
			_lookup = new SortedDictionary<CppRootPathFolder, (DirectoryReference vfs, DirectoryReference local)>();
			for (int idx = 0; idx < count; idx++)
			{
				CppRootPathFolder folder = (CppRootPathFolder)Reader.ReadInt();
				DirectoryReference local = Reader.ReadCompactDirectoryReference();
				_lookup.Add(folder, (AsVfsPath(folder), local));
			}
		}
		{
			int count = Reader.ReadInt();
			_extras = new SortedDictionary<string, (DirectoryReference vfs, DirectoryReference local)>();
			for (int idx = 0; idx < count; idx++)
			{
				string id = Reader.ReadString()!;
				DirectoryReference vfs = DirectoryReference.Combine(_vfsRootPath, id);
				DirectoryReference local = Reader.ReadCompactDirectoryReference();
				_extras.Add(id, (vfs, local));
			}
		}

		bUseVfs = Reader.ReadBool();
	}

	/// <summary>
	/// Copy constructor
	/// </summary>
	public CppRootPaths(CppRootPaths Other)
	{
		_lookup = new(Other._lookup);
		_extras = new(Other._extras);
		bUseVfs = Other.bUseVfs;
	}

	/// <summary>
	/// Write root paths to archive
	/// </summary>
	public void Write(BinaryArchiveWriter Writer)
	{
		Writer.WriteDictionary(_lookup, Key => Writer.WriteInt((int)Key), Value => Writer.WriteCompactDirectoryReference(Value.local));
		Writer.WriteDictionary(_extras, Key => Writer.WriteString(Key), Value => Writer.WriteCompactDirectoryReference(Value.local));
		Writer.WriteBool(bUseVfs);
	}

	/// <summary>
	/// Set path for named roots
	/// </summary>
	public DirectoryReference this[CppRootPathFolder key]
	{
		set
		{
			_lookup[key] = (AsVfsPath(key), value);
		}
	}

	/// <summary>
	/// Enumerator for all roots
	/// </summary>
	public IEnumerator<(DirectoryReference vfs, DirectoryReference local)> GetEnumerator()
	{
		foreach (KeyValuePair<CppRootPathFolder, (DirectoryReference vfs, DirectoryReference local)> kv in _lookup)
		{
			yield return new (kv.Value.vfs, kv.Value.local);
		}

		foreach (KeyValuePair<string, (DirectoryReference vfs, DirectoryReference local)> kv in _extras)
		{
			DirectoryReference vfsPath = DirectoryReference.Combine(_vfsRootPath, kv.Key);
			yield return new (kv.Value.vfs, kv.Value.local);
		}
		yield break;
	}

	/// <summary>
	/// Enumerator for all roots
	/// </summary>
	System.Collections.IEnumerator System.Collections.IEnumerable.GetEnumerator()
	{
		return _lookup.GetEnumerator();
	}

	/// <summary>
	/// Adds extra root path to the RootPaths table
	/// </summary>
	public void AddExtraPath((string id, string path)? extra)
	{
		if (extra == null)
		{
			return;
		}

		DirectoryReference? path = DirectoryReference.FromString(extra.Value.path);
		if (path == null)
		{
			return;
		}

		string id = extra.Value.id;

		if (_extras.TryGetValue(id, out (DirectoryReference vfs, DirectoryReference local) root))
		{
			if (root.local != path)
			{
				throw new Exception($"Extra root path with id {id} already set. Current: {root.local.FullName} New: {path.FullName}");
			}
		}
		else
		{
			DirectoryReference vfs = DirectoryReference.Combine(_vfsRootPath, id);
			_extras[id] = (vfs, path);
		}
	}

	/// <summary>
	/// Get a virtual filesystem overlay path if in use for a local path
	/// </summary>
	/// <param name="reference">The path to convert</param>
	/// <param name="vfsPath">Out param, the converted path</param>
	/// <returns>True if the local path can be mapped to a virtual path when enabled, false otherwise</returns>
	public bool GetVfsOverlayPath(FileSystemReference reference, [NotNullWhen(true)] out string? vfsPath)
	{
		vfsPath = null;
		if (!bUseVfs)
		{
			return false;
		}

		foreach (KeyValuePair<CppRootPathFolder, (DirectoryReference vfs, DirectoryReference local)> item in _lookup)
		{
			if (reference.IsUnderDirectory(item.Value.local))
			{
				vfsPath = item.Value.vfs.FullName + '/' + reference.FullName.Substring(item.Value.local.FullName.Length);
				if (OperatingSystem.IsWindows())
				{
					vfsPath = vfsPath.Replace('\\', '/');
				}
				return true;
			}
		}

		foreach (KeyValuePair<string, (DirectoryReference vfs, DirectoryReference local)> item in _extras)
		{
			if (reference.IsUnderDirectory(item.Value.local))
			{
				vfsPath = item.Value.vfs.FullName + '/' + reference.FullName.Substring(item.Value.local.FullName.Length);
				if (OperatingSystem.IsWindows())
				{
					vfsPath = vfsPath.Replace('\\', '/');
				}
				return true;
			}
		}

		return false;
	}

	/// <summary>
	/// Populate from json objects
	/// </summary>
	public void Read(JsonObject[] rootPaths)
	{
		foreach (JsonObject root in rootPaths)
		{
			DirectoryReference local = DirectoryReference.FromString(root.GetStringField("Path"))!;

			if (root.TryGetEnumField<CppRootPathFolder>("Root", out CppRootPathFolder folder))
			{
				_lookup.Add(folder, (AsVfsPath(folder), local));
			}
			else
			{
				string id = root.GetStringField("Id");
				_extras.Add(id, (AsVfsPath(id), local));
			}
		}
	}

	/// <summary>
	/// Writing json objects to json writer
	/// </summary>
	public void Write(JsonWriter writer)
	{
		foreach (KeyValuePair<CppRootPathFolder, (DirectoryReference vfs, DirectoryReference local)> item in _lookup)
		{
			writer.WriteObjectStart();
			writer.WriteEnumValue("Root", item.Key);
			writer.WriteValue("Path", item.Value.local.FullName);
			writer.WriteObjectEnd();
		}
		foreach (KeyValuePair<string, (DirectoryReference vfs, DirectoryReference local)> item in _extras)
		{
			writer.WriteObjectStart();
			writer.WriteValue("Id", item.Key);
			writer.WriteValue("Path", item.Value.local.FullName);
			writer.WriteObjectEnd();
		}
	}

	/// <summary>
	/// Set to true to make sure all created paths are using virtual path
	/// </summary>
	public bool bUseVfs { get; set; }


	private static DirectoryReference AsVfsPath(CppRootPathFolder folder) => DirectoryReference.Combine(_vfsRootPath, folder.ToString());
	private static DirectoryReference AsVfsPath(string id) => DirectoryReference.Combine(_vfsRootPath, id);

	private SortedDictionary<CppRootPathFolder, (DirectoryReference vfs, DirectoryReference local)> _lookup { get; }
	private SortedDictionary<string, (DirectoryReference vfs, DirectoryReference local)> _extras { get; }
}
