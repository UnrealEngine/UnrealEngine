// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Text;
using System.Threading;

namespace EpicGames.Core
{
	/// <summary>
	/// Base class for file system objects (files or directories).
	/// </summary>
	[Serializable]
	public abstract class FileSystemReference
	{
		/// <summary>
		/// The path to this object. Stored as an absolute path, with O/S preferred separator characters, and no trailing slash for directories.
		/// </summary>
		public string FullName { get; }

		/// <summary>
		/// The comparer to use for file system references
		/// </summary>
		public static StringComparer Comparer { get; } = StringComparer.OrdinalIgnoreCase;

		/// <summary>
		/// The comparison to use for file system references
		/// </summary>
		public static StringComparison Comparison { get; } = StringComparison.OrdinalIgnoreCase;

		/// <summary>
		/// Direct constructor for a path
		/// </summary>
		protected FileSystemReference(string fullName)
		{
			FullName = fullName;
		}

		/// <inheritdoc/>
		public override int GetHashCode()
		{
			int h = _hashCode;
			if (h != 0)
			{
				return h;
			}

			h = Comparer.GetHashCode(FullName);

			if (h != 0)
			{
				Interlocked.CompareExchange(ref _hashCode, h, 0);
				return _hashCode; // return whatever won the race
			}

			return 0;
		}

		/// <summary>
		/// Lazy initialized hash code
		/// </summary>
		private int _hashCode;

		/// <summary>
		/// Create a full path by concatenating multiple strings
		/// </summary>
		[MethodImpl(MethodImplOptions.AggressiveOptimization)]
		protected static string CombineStrings(DirectoryReference baseDirectory, params string[] fragments)
		{
			char sep = Path.DirectorySeparatorChar;
			char alt = Path.AltDirectorySeparatorChar;

			Span<char> initial = stackalloc char[512];
			using StackStringBuilder sb = new(initial);

			foreach (string? fragment in fragments)
			{
				// Check if this fragment is an absolute path
				if ((fragment.Length >= 2 && fragment[1] == ':') || (fragment.Length >= 1 && (fragment[0] == '\\' || fragment[0] == '/')))
				{
					// It is. Reset the new name to the full version of this path.
					sb.Resize(0);
					ReadOnlySpan<char> abs = Path.GetFullPath(fragment).AsSpan();
					if (abs.Length == 3 && abs[2] == ':')
					{
						sb.Append(abs.Slice(0, 2));
					}
					else
					{
						sb.Append(abs);
					}
					continue;
				}
				else if (sb.Length == 0)
				{
					ReadOnlySpan<char> baseSpan = baseDirectory.FullName.AsSpan();

					// If only drive, remove separator (otherwise there should never be a separator)
					if (baseSpan.Length == 3 && baseSpan[2] == ':')
					{
						sb.Append(baseSpan.Slice(0, 2));
					}
					else
					{
						sb.Append(baseSpan);
					}
				}

				// Relative fragment: allow separators (including repeated); skip empty segments
				ReadOnlySpan<char> span = fragment.AsSpan();
				int idx = 0;

				while (idx <= span.Length)
				{
					int rel = (idx < span.Length) ? span.Slice(idx).IndexOfAny(sep, alt) : -1;
					int segLen = (rel < 0) ? (span.Length - idx) : rel;

					if (segLen == 0)
					{
						// Empty segment (e.g., leading/trailing or repeated separators) — skip
					}
					else if (segLen == 1 && span[idx] == '.')
					{
						// Skip "."
					}
					else if (segLen == 2 && span[idx] == '.' && span[idx + 1] == '.')
					{
						// Pop last segment; if none, leave as-is
						for (int i = sb.Length - 1; i >= 0; i--)
						{
							if (sb[i] == sep)
							{
								sb.Resize(i);
								break;
							}
						}
					}
					else
					{
						// Append separator only if there's already content and the last char isn't a separator
						if (sb.Length > 0)
						{
							if (sb[sb.Length - 1] != sep)
							{
								sb.Append(sep);
							}
						}

						// Append segment (no separators inside by construction)
						sb.Append(span.Slice(idx, segLen));
					}

					if (rel < 0)
					{
						break;
					}

					idx += rel + 1; // move past the separator
				}
			}
			return sb.ToString();
		}

		/// <summary>
		/// Checks whether this name has the given extension.
		/// </summary>
		/// <param name="extension">The extension to check</param>
		/// <returns>True if this name has the given extension, false otherwise</returns>
		public bool HasExtension(string extension) => extension.Length > 0 && extension[0] != '.'
				? FullName.Length >= extension.Length + 1 && FullName[FullName.Length - extension.Length - 1] == '.' && FullName.EndsWith(extension, Comparison)
				: FullName.EndsWith(extension, Comparison);

		/// <summary>
		/// Determines if the given object is at or under the given directory
		/// </summary>
		/// <param name="other">Directory to check against</param>
		/// <returns>True if this path is under the given directory</returns>
		public bool IsUnderDirectory(DirectoryReference other) => FullName.StartsWith(other.FullName, Comparison) && (FullName.Length == other.FullName.Length || FullName[other.FullName.Length] == Path.DirectorySeparatorChar || other.IsRootDirectory());

		/// <summary>
		/// Checks to see if this exists as either a file or directory
		/// This is helpful for Mac, because a binary may be a .app which is a directory
		/// </summary>
		/// <param name="location">FileSystem object to check</param>
		/// <returns>True if a file or a directory exists</returns>
		public static bool Exists(FileSystemReference location) => File.Exists(location.FullName) || Directory.Exists(location.FullName);

		/// <summary>
		/// Searches the path fragments for the given name. Only complete fragments are considered a match.
		/// </summary>
		/// <param name="name">Name to check for</param>
		/// <param name="offset">Offset within the string to start the search</param>
		/// <returns>True if the given name is found within the path</returns>
		public bool ContainsName(string name, int offset) => ContainsName(name, offset, FullName.Length - offset);

		/// <summary>
		/// Searches the path fragments for the given name. Only complete fragments are considered a match.
		/// </summary>
		/// <param name="name">Name to check for</param>
		/// <param name="offset">Offset within the string to start the search</param>
		/// <param name="length">Length of the substring to search</param>
		/// <returns>True if the given name is found within the path</returns>
		public bool ContainsName(string name, int offset, int length)
		{
			// Check the substring to search is at least long enough to contain a match
			if (length < name.Length)
			{
				return false;
			}

			// Find each occurrence of the name within the remaining string, then test whether it's surrounded by directory separators
			int matchIdx = offset;
			for (; ; )
			{
				// Find the next occurrence
				matchIdx = FullName.IndexOf(name, matchIdx, offset + length - matchIdx, Comparison);
				if (matchIdx == -1)
				{
					return false;
				}

				// Check if the substring is a directory
				int matchEndIdx = matchIdx + name.Length;
				if (FullName[matchIdx - 1] == Path.DirectorySeparatorChar && (matchEndIdx == FullName.Length || FullName[matchEndIdx] == Path.DirectorySeparatorChar))
				{
					return true;
				}

				// Move past the string that didn't match
				matchIdx += name.Length;
			}
		}

		/// <summary>
		/// Determines if the given object is under the given directory, within a subfolder of the given name. Useful for masking out directories by name.
		/// </summary>
		/// <param name="name">Name of a subfolder to also check for</param>
		/// <param name="baseDir">Base directory to check against</param>
		/// <returns>True if the path is under the given directory</returns>
		public bool ContainsName(string name, DirectoryReference baseDir) => IsUnderDirectory(baseDir) && ContainsName(name, baseDir.FullName.Length);

		/// <summary>
		/// Determines if the given object is under the given directory, within a subfolder of the given name. Useful for masking out directories by name.
		/// </summary>
		/// <param name="names">Names of subfolders to also check for</param>
		/// <param name="baseDir">Base directory to check against</param>
		/// <returns>True if the path is under the given directory</returns>
		public bool ContainsAnyNames(IEnumerable<string> names, DirectoryReference baseDir) => IsUnderDirectory(baseDir) && names.Any(x => ContainsName(x, baseDir.FullName.Length));

		static readonly ThreadLocal<StringBuilder> s_makeRelativeToStringBuilder = new ThreadLocal<StringBuilder>(() => new StringBuilder(260));

		/// <summary>
		/// Creates a relative path from the given base directory
		/// </summary>
		/// <param name="directory">The directory to create a relative path from</param>
		/// <returns>A relative path from the given directory</returns>
		public string MakeRelativeTo(DirectoryReference directory)
		{
			StringBuilder result = s_makeRelativeToStringBuilder.Value!.Clear();
			WriteRelativeTo(directory, result);
			return result.ToString();
		}

		/// <summary>
		/// Appends a relative path to a string builder
		/// </summary>
		/// <param name="directory"></param>
		/// <param name="result"></param>
		[MethodImpl(MethodImplOptions.AggressiveOptimization)]
		public void WriteRelativeTo(DirectoryReference directory, StringBuilder result)
		{
			// Find how much of the path is common between the two paths. This length does not include a trailing directory separator character.
			int commonDirectoryLength = -1;
			for (int idx = 0; ; idx++)
			{
				if (idx == FullName.Length)
				{
					// The two paths are identical. Just return the "." character.
					if (idx == directory.FullName.Length)
					{
						result.Append('.');
						return;
					}

					// Check if we're finishing on a complete directory name
					if (directory.FullName[idx] == Path.DirectorySeparatorChar)
					{
						commonDirectoryLength = idx;
					}
					break;
				}
				else if (idx == directory.FullName.Length)
				{
					// Check whether the end of the directory name coincides with a boundary for the current name.
					if (FullName[idx] == Path.DirectorySeparatorChar)
					{
						commonDirectoryLength = idx;
					}
					break;
				}
				else
				{
					// Check the two paths match, and bail if they don't. Increase the common directory length if we've reached a separator.
					if (String.Compare(FullName, idx, directory.FullName, idx, 1, Comparison) != 0)
					{
						break;
					}
					if (FullName[idx] == Path.DirectorySeparatorChar)
					{
						commonDirectoryLength = idx;
					}
				}
			}

			// If there's no relative path, just return the absolute path
			if (commonDirectoryLength == -1)
			{
				result.Append(FullName);
				return;
			}

			// Append all the '..' separators to get back to the common directory, then the rest of the string to reach the target item
			for (int idx = commonDirectoryLength + 1; idx < directory.FullName.Length; idx++)
			{
				// Move up a directory
				if (result.Length != 0)
				{
					result.Append(Path.DirectorySeparatorChar);
				}
				result.Append("..");

				// Scan to the next directory separator
				while (idx < directory.FullName.Length && directory.FullName[idx] != Path.DirectorySeparatorChar)
				{
					idx++;
				}
			}

			if (commonDirectoryLength + 1 < FullName.Length)
			{
				if (result.Length != 0)
				{
					result.Append(Path.DirectorySeparatorChar);
				}
				result.Append(FullName, commonDirectoryLength + 1, FullName.Length - commonDirectoryLength - 1);
			}
		}

		/// <summary>
		/// Normalize the path to using forward slashes
		/// </summary>
		/// <returns></returns>
		public string ToNormalizedPath() => FullName.Replace("\\", "/", StringComparison.Ordinal);

		/// <summary>
		/// Returns a string representation of this filesystem object
		/// </summary>
		/// <returns>Full path to the object</returns>
		public override string ToString() => FullName;
	}
}
