// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Maps paths under the tree's root to a fixed root (the VFS root), so the action history and the dependency and file
/// hash caches stay valid in a copy of the tree
/// </summary>
internal static class PortableRoot
{
	/// <summary>
	/// The fixed root that stands in for <see cref="Unreal.RootDirectory"/>
	/// </summary>
	public static DirectoryReference Root => CppRootPaths.VfsRootDirectory;

	/// <summary>
	/// The two roots, each ending in a separator
	/// </summary>
	static readonly string s_rootPrefix = WithSeparator(Unreal.RootDirectory.FullName);
	static readonly string s_portableRootPrefix = WithSeparator(Root.FullName);

	static string WithSeparator(string path) => path.EndsWith(Path.DirectorySeparatorChar) ? path : path + Path.DirectorySeparatorChar;

	/// <summary>
	/// Maps a directory under the root to <see cref="Root"/>; others are returned as is
	/// </summary>
	public static DirectoryReference Normalize(DirectoryReference directory) => SwapRoot(directory, s_rootPrefix, s_portableRootPrefix, Root);

	/// <summary>
	/// Maps a path under the root to <see cref="Root"/>; others are returned as is
	/// </summary>
	public static string NormalizePath(string path) => SwapRoot(path, s_rootPrefix, s_portableRootPrefix, Root.FullName);

	/// <summary>
	/// Maps a directory under <see cref="Root"/> back to the root; others are returned as is
	/// </summary>
	public static DirectoryReference Localize(DirectoryReference directory) => SwapRoot(directory, s_portableRootPrefix, s_rootPrefix, Unreal.RootDirectory);

	/// <summary>
	/// Maps a path under <see cref="Root"/> back to the root; others are returned as is
	/// </summary>
	public static string LocalizePath(string path) => SwapRoot(path, s_portableRootPrefix, s_rootPrefix, Unreal.RootDirectory.FullName);

	/// <summary>
	/// <see cref="NormalizePath(string)"/> into a reused buffer, grown as needed
	/// </summary>
	public static ReadOnlySpan<char> NormalizePath(string path, scoped ref char[] buffer)
	{
		if (!path.StartsWith(s_rootPrefix, FileReference.Comparison))
		{
			return path;
		}
		int length = s_portableRootPrefix.Length + path.Length - s_rootPrefix.Length;
		if (buffer.Length < length)
		{
			buffer = new char[Math.Max(length, 2 * buffer.Length)];
		}
		s_portableRootPrefix.CopyTo(buffer);
		path.AsSpan(s_rootPrefix.Length).CopyTo(buffer.AsSpan(s_portableRootPrefix.Length));
		return buffer.AsSpan(0, length);
	}

	/// <summary>
	/// <see cref="LocalizePath(string)"/> for a path in a buffer
	/// </summary>
	public static string LocalizePath(ReadOnlySpan<char> path)
	{
		return path.StartsWith(s_portableRootPrefix, FileReference.Comparison)
			? String.Concat(s_rootPrefix, path[s_portableRootPrefix.Length..])
			: new string(path);
	}

	static DirectoryReference SwapRoot(DirectoryReference directory, string fromPrefix, string toPrefix, DirectoryReference toRoot)
	{
		string fullName = directory.FullName;
		if (fullName.StartsWith(fromPrefix, FileReference.Comparison))
		{
			return new DirectoryReference(String.Concat(toPrefix, fullName.AsSpan(fromPrefix.Length)), DirectoryReference.Sanitize.None);
		}
		return IsRoot(fullName, fromPrefix) ? toRoot : directory;
	}

	/// <summary>
	/// Swaps the root prefix; the root itself, without a separator, maps to <paramref name="toRoot"/>
	/// </summary>
	static string SwapRoot(string path, string fromPrefix, string toPrefix, string toRoot)
	{
		if (path.StartsWith(fromPrefix, FileReference.Comparison))
		{
			return String.Concat(toPrefix, path.AsSpan(fromPrefix.Length));
		}
		return IsRoot(path, fromPrefix) ? toRoot : path;
	}

	static bool IsRoot(string path, string prefix) => path.Length == prefix.Length - 1 && prefix.StartsWith(path, FileReference.Comparison);

	/// <summary>
	/// Replaces each whole-path occurrence of the root in the text with <see cref="Root"/>
	/// </summary>
	public static string Normalize(string text) => Replace(text, s_pathForms.Value);

	/// <summary>
	/// The root as written, and with forward slashes on Windows
	/// </summary>
	static readonly Lazy<(string From, string To)[]> s_pathForms = new(() =>
	{
		string root = Unreal.RootDirectory.FullName;
		string portableRoot = Root.FullName;
		List<(string, string)> forms = [(root, portableRoot)];
		if (root.Contains('\\', StringComparison.Ordinal))
		{
			forms.Add((root.Replace('\\', '/'), portableRoot.Replace('\\', '/')));
		}
		return [.. forms];
	});

	/// <summary>
	/// The path forms as JSON escapes them
	/// </summary>
	static readonly Lazy<(string From, string To)[]> s_jsonForms = new(() =>
	{
		List<(string, string)> forms = [];
		foreach ((string from, string to) in s_pathForms.Value)
		{
			foreach (JavaScriptEncoder encoder in new[] { JavaScriptEncoder.Default, JavaScriptEncoder.UnsafeRelaxedJsonEscaping })
			{
				(string, string) escaped = (JsonEncodedText.Encode(from, encoder).Value, JsonEncodedText.Encode(to, encoder).Value);
				if (!forms.Contains(escaped))
				{
					forms.Add(escaped);
				}
			}
		}
		return [.. forms];
	});

	/// <summary>
	/// Replaces each form where it ends at a separator, quote, delimiter or the end of the text, so siblings (Root2, Root.Old)
	/// are kept. The start isn't checked, since the root can follow an option (-I, /Fo) or \\?\.
	/// </summary>
	static string Replace(string text, (string From, string To)[] forms)
	{
		foreach ((string from, string to) in forms)
		{
			int index = text.IndexOf(from, FileReference.Comparison);
			if (index < 0)
			{
				continue;
			}

			bool endsInSeparator = from.EndsWith('\\') || from.EndsWith('/');
			StringBuilder? result = null;
			int copied = 0;
			for (; index >= 0; index = text.IndexOf(from, index + 1, FileReference.Comparison))
			{
				int end = index + from.Length;
				if (endsInSeparator || end == text.Length || IsRootEnd(text[end]))
				{
					result ??= new StringBuilder(text.Length);
					result.Append(text, copied, index - copied).Append(to);
					copied = end;
					index = end - 1;
				}
			}
			if (result != null)
			{
				text = result.Append(text, copied, text.Length - copied).ToString();
			}
		}
		return text;
	}

	/// <summary>
	/// Whether a character after the root's text ends the root
	/// </summary>
	static bool IsRootEnd(char c) => c is '\\' or '/' or '"' or '\'' or ';' or ',' || Char.IsWhiteSpace(c);

	/// <summary>
	/// Writes a hash of <paramref name="json"/> with the root made portable, for an action to depend on instead of a file
	/// that names tree paths
	/// </summary>
	/// <param name="stampFile">The stamp file, left untouched when the hash is unchanged</param>
	/// <param name="json">UTF-8 JSON the action depends on</param>
	/// <param name="keepRoot">Hash the JSON as is, so a copy of the tree reruns the action</param>
	public static FileItem WriteStamp(FileReference stampFile, byte[] json, bool keepRoot)
	{
		// The two forms hash differently, so switching between them changes the stamp
		IoHash hash = keepRoot ? IoHash.Compute(json) : IoHash.Compute(Replace(Encoding.UTF8.GetString(json), s_jsonForms.Value).AsSpan());
		FileReference.WriteAllTextIfDifferent(stampFile, hash.ToString());
		FileItem stampFileItem = FileItem.GetItemByFileReference(stampFile);
		stampFileItem.ResetCachedInfo();
		return stampFileItem;
	}
}
