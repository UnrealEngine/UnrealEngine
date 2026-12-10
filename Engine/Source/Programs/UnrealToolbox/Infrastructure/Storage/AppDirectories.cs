// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using System.Security;
using EpicGames.Core;

namespace UnrealToolbox;

sealed class AppDirectories<T> : IAppDirectories<T>
{
	// The shared root every component's cache directory sits under, and therefore a name no component can
	// take as its own storage id.
	const string CacheRootName = "Cache";
	const string InvalidStorageIdCharacters = "<>:\"/\\|?*";

	// The on-disk identity for T, taken once from its [AppStorageId]. Stable across renames of the type,
	// unlike the CLR type name. Resolved at construction so a missing or unusable attribute fails fast at
	// injection.
	readonly string _storageId;
	readonly DirectoryReference _dataRoot;

	public AppDirectories() : this(Program.DataDir)
	{
	}

	internal AppDirectories(DirectoryReference dataRoot)
	{
		_dataRoot = dataRoot;
		_storageId = ResolveStorageId();
	}

	static string ResolveStorageId()
	{
		AppStorageIdAttribute? attribute = typeof(T).GetCustomAttribute<AppStorageIdAttribute>(inherit: false);
		if (attribute == null)
		{
			throw new AppDirectoryException($"Type '{typeof(T).FullName}' must be annotated with [AppStorageId] to use IAppDirectories<{typeof(T).Name}>.");
		}

		string id = attribute.Id;

		if (String.IsNullOrWhiteSpace(id) || id == "." || id == "..")
		{
			throw new AppDirectoryException($"Type '{typeof(T).FullName}' declares [AppStorageId(\"{id}\")], which is not a valid directory name — it must be a single, non-empty path segment.");
		}

		int invalid = id.AsSpan().IndexOfAny(InvalidStorageIdCharacters);
		if (invalid < 0)
		{
			invalid = id.AsSpan().IndexOfAnyInRange('\0', '\u001f');
		}
		if (invalid >= 0)
		{
			throw new AppDirectoryException($"Type '{typeof(T).FullName}' declares [AppStorageId(\"{id}\")], which is not a valid directory name: '{id[invalid]}' (U+{(int)id[invalid]:X4}) cannot appear in a path segment.");
		}

		if (id.EndsWith(' ') || id.EndsWith('.'))
		{
			throw new AppDirectoryException($"Type '{typeof(T).FullName}' declares [AppStorageId(\"{id}\")], which is not a portable directory name because Windows removes trailing spaces and dots.");
		}

		if (IsWindowsDeviceName(id))
		{
			throw new AppDirectoryException($"Type '{typeof(T).FullName}' declares [AppStorageId(\"{id}\")], which is not a portable directory name because it is reserved by Windows.");
		}

		if (id.Equals(CacheRootName, StringComparison.OrdinalIgnoreCase))
		{
			throw new AppDirectoryException($"Type '{typeof(T).FullName}' declares [AppStorageId(\"{id}\")], which is reserved: its data directory would be the shared '{CacheRootName}' root holding every component's cache directory.");
		}

		return id;
	}

	static bool IsWindowsDeviceName(string id)
	{
		ReadOnlySpan<char> name = id.AsSpan();
		int extension = name.IndexOf('.');
		if (extension >= 0)
		{
			name = name[..extension];
		}

		if (name.Equals("CON", StringComparison.OrdinalIgnoreCase)
			|| name.Equals("PRN", StringComparison.OrdinalIgnoreCase)
			|| name.Equals("AUX", StringComparison.OrdinalIgnoreCase)
			|| name.Equals("NUL", StringComparison.OrdinalIgnoreCase))
		{
			return true;
		}

		return name.Length == 4
			&& name[3] >= '1'
			&& name[3] <= '9'
			&& (name[..3].Equals("COM", StringComparison.OrdinalIgnoreCase)
				|| name[..3].Equals("LPT", StringComparison.OrdinalIgnoreCase));
	}

	// Durable, per-component data lives in its own subdirectory of the app data dir; the regenerable cache
	// lives under a sibling "Cache" root the host can prune wholesale without touching durable data. Each is
	// keyed by the component's stable storage id.
	public DirectoryReference GetDataDirectory() => EnsureCreated(DirectoryReference.Combine(_dataRoot, _storageId));

	public DirectoryReference GetCacheDirectory() => EnsureCreated(DirectoryReference.Combine(_dataRoot, CacheRootName, _storageId));

	static DirectoryReference EnsureCreated(DirectoryReference directory)
	{
		try
		{
			DirectoryReference.CreateDirectory(directory);
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or SecurityException)
		{
			throw new AppDirectoryException($"Could not create the application directory '{directory}'.", ex);
		}
		return directory;
	}
}
