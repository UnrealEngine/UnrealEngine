// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.Loader;

namespace EpicGames.Core
{
	/// <summary>
	/// Utilities for dealing with assembly loading
	/// </summary>
	public static class AssemblyUtils
	{
		/// <summary>
		/// Version info of the executable which runs this code.
		/// </summary>
		public static FileVersionInfo ExecutableVersion => FileVersionInfo.GetVersionInfo(Assembly.GetEntryAssembly()!.Location);

		/// <summary>
		/// Installs an assembly resolver, which will load *any* assembly which exists recursively within the supplied folder.
		/// </summary>
		/// <param name="rootDirectory">The directory to enumerate.</param>
		public static void InstallRecursiveAssemblyResolver(string rootDirectory)
		{
			if (Directory.Exists(rootDirectory))
			{
				// Initialize our cache of assemblies by enumerating all files in the given folder.
				foreach (string discoveredAssembly in Directory.EnumerateFiles(rootDirectory, "*.dll", SearchOption.AllDirectories))
				{
					AddFileToAssemblyCache(discoveredAssembly);
				}

				// Native libraries from NuGet packages are deployed to runtimes/<rid>/native. The host only probes those folders when they
				// are listed in its own deps.json, which is never the case for script modules, so record them for the unmanaged resolver.
				// Like the host, check every RID in the fallback chain for this process (e.g. win-x64 -> win -> any), not just the exact one.
				foreach (string runtimesDirectory in Directory.EnumerateDirectories(rootDirectory, "runtimes", SearchOption.AllDirectories))
				{
					for (int ridPriority = 0; ridPriority < s_nativeRuntimeIdentifiers.Length; ridPriority++)
					{
						string nativeDirectory = Path.Combine(runtimesDirectory, s_nativeRuntimeIdentifiers[ridPriority], "native");
						if (Directory.Exists(nativeDirectory))
						{
							// Skip symbols, import libraries and other side files; only loadable libraries belong in the cache
							foreach (string discoveredLibrary in Directory.EnumerateFiles(nativeDirectory).Where(IsLoadableNativeLibrary))
							{
								AddFileToNativeLibraryCache(discoveredLibrary, ridPriority);
							}
						}
					}
				}
			}
		}

		/// <summary>
		/// Adds a file to the assembly cache, replacing a file already cached for the same name if this one is newer, or
		/// regardless if <paramref name="replaceExisting"/> is set.
		/// </summary>
		/// <param name="assemblyPath"></param>
		/// <param name="replaceExisting">Whether to replace a file already cached for the same name that is not older</param>
		public static void AddFileToAssemblyCache(string assemblyPath, bool replaceExisting = false)
		{
			// Ignore any reference assemblies
			string? directory = Path.GetFileName(Path.GetDirectoryName(assemblyPath));
			if (!String.IsNullOrEmpty(directory) && (directory == "ref" | directory == "refint"))
			{
				return;
			}

			string assemblyName = Path.GetFileNameWithoutExtension(assemblyPath);
			DateTime assemblyLastWriteTime = File.GetLastWriteTimeUtc(assemblyPath);
			lock (s_assemblyLocationCache)
			{
				if (!s_assemblyLocationCache.TryAdd(assemblyName, assemblyPath))
				{
					// We already have this assembly in our cache. Unless asked to, only replace it if the discovered file is newer (to avoid stale assemblies breaking stuff).
					if (replaceExisting || assemblyLastWriteTime > s_assemblyWriteTimes[assemblyName])
					{
						s_assemblyLocationCache[assemblyName] = assemblyPath;
						s_assemblyWriteTimes[assemblyName] = assemblyLastWriteTime;
					}
				}
				else
				{
					s_assemblyWriteTimes.Add(assemblyName, assemblyLastWriteTime);
				}
			}

			AddAssemblyCacheResolverIfNecessary();
		}

		private static void AddAssemblyCacheResolverIfNecessary()
		{
			if (!s_addedToAssemblyResolver)
			{
				AppDomain.CurrentDomain.AssemblyResolve += (sender, args) =>
				{
					// Name is fully qualified assembly definition - e.g. "p4dn, Version=1.0.0.0, Culture=neutral, PublicKeyToken=ff968dc1933aba6f"
					string assemblyName = args.Name!.Split(',')[0];
					lock (s_assemblyLocationCache)
					{
						if (s_assemblyLocationCache.TryGetValue(assemblyName, out string? assemblyLocation))
						{
							// We have this assembly in our folder.
							if (File.Exists(assemblyLocation))
							{
								// The assembly still exists, so load it into the default, shared context, so we only get one version of the assembly.
								return AssemblyLoadContext.Default.LoadFromAssemblyPath(assemblyLocation);
							}
							else
							{
								// The assembly no longer exists on disk, so remove it from our cache.
								s_assemblyLocationCache.Remove(assemblyName);
								s_assemblyWriteTimes.Remove(assemblyName);
							}
						}
					}

					return null;
				};

				s_addedToAssemblyResolver = true;
			}
		}

		private static bool IsLoadableNativeLibrary(string libraryPath)
		{
			string fileName = Path.GetFileName(libraryPath);
			if (OperatingSystem.IsWindows())
			{
				return fileName.EndsWith(".dll", StringComparison.OrdinalIgnoreCase);
			}
			if (OperatingSystem.IsMacOS())
			{
				return fileName.EndsWith(".dylib", StringComparison.Ordinal);
			}
			// Allow versioned sonames such as libfoo.so.1
			return fileName.EndsWith(".so", StringComparison.Ordinal) || fileName.Contains(".so.", StringComparison.Ordinal);
		}

		/// <summary>
		/// Builds the RID fallback chain for this process, most specific first, mirroring the host's deps.json probing.
		/// e.g. win-x64 -> win -> any, or ubuntu.22.04-x64 -> linux-x64 -> linux -> unix -> any, or linux-musl-x64 -> linux-musl -> linux-x64 -> ...
		/// </summary>
		private static string[] GetNativeRuntimeIdentifiers()
		{
			// RIDs always end in the architecture, e.g. "x64" from "win-x64", "ubuntu.22.04-x64" or "linux-musl-x64"
			string runtimeIdentifier = RuntimeInformation.RuntimeIdentifier;
			string architecture = runtimeIdentifier[(runtimeIdentifier.LastIndexOf('-') + 1)..];
			List<string> runtimeIdentifiers = [runtimeIdentifier];
			if (OperatingSystem.IsWindows())
			{
				runtimeIdentifiers.AddRange([$"win-{architecture}", "win"]);
			}
			else if (OperatingSystem.IsMacOS())
			{
				runtimeIdentifiers.AddRange([$"osx-{architecture}", "osx", "unix"]);
			}
			else
			{
				if (runtimeIdentifier.Contains("musl", StringComparison.OrdinalIgnoreCase))
				{
					runtimeIdentifiers.AddRange([$"linux-musl-{architecture}", "linux-musl"]);
				}
				runtimeIdentifiers.AddRange([$"linux-{architecture}", "linux", "unix"]);
			}
			runtimeIdentifiers.Add("any");
			return [.. runtimeIdentifiers.Distinct(StringComparer.OrdinalIgnoreCase)];
		}

		/// <summary>
		/// Expands a DllImport library name into the file names the runtime itself would probe for, e.g. "foo" -> "foo", "foo.dll" on Windows,
		/// or "foo", "foo.so", "libfoo", "libfoo.so" on Linux. Only a platform library suffix is ever appended; nothing is stripped, so a
		/// request can never match a different library that merely shares a prefix (e.g. "Foo.Interop" never matches "Foo.dll").
		/// </summary>
		private static IEnumerable<string> GetNativeLibraryCandidateFileNames(string libraryName)
		{
			string suffix = OperatingSystem.IsWindows() ? ".dll" : OperatingSystem.IsMacOS() ? ".dylib" : ".so";
			bool hasSuffix = libraryName.EndsWith(suffix, s_nativeLibraryNameComparison);

			yield return libraryName;
			if (!hasSuffix)
			{
				yield return libraryName + suffix;
			}
			if (!OperatingSystem.IsWindows() && !libraryName.StartsWith("lib", s_nativeLibraryNameComparison))
			{
				yield return "lib" + libraryName;
				if (!hasSuffix)
				{
					yield return "lib" + libraryName + suffix;
				}
			}
		}

		private static void AddFileToNativeLibraryCache(string libraryPath, int ridPriority)
		{
			// Key by exact file name; the resolver expands the requested name into the file names to look for
			string fileName = Path.GetFileName(libraryPath);
			NativeLibraryCacheEntry discoveredEntry = new(libraryPath, ridPriority, File.GetLastWriteTimeUtc(libraryPath));
			lock (s_nativeLibraryLocationCache)
			{
				// A more specific RID always wins, as with the host. Between equally specific RIDs, only replace an existing entry
				// if the discovered file is newer, matching the managed assembly cache.
				if (!s_nativeLibraryLocationCache.TryGetValue(fileName, out NativeLibraryCacheEntry existingEntry)
					|| ridPriority < existingEntry.RidPriority
					|| (ridPriority == existingEntry.RidPriority && discoveredEntry.LastWriteTimeUtc > existingEntry.LastWriteTimeUtc))
				{
					s_nativeLibraryLocationCache[fileName] = discoveredEntry;
				}
			}

			AddNativeLibraryCacheResolverIfNecessary();
		}

		private static void AddNativeLibraryCacheResolverIfNecessary()
		{
			if (!s_addedToNativeLibraryResolver)
			{
				// Only raised once the runtime's own probing has failed, so this never overrides a library that would otherwise resolve.
				AssemblyLoadContext.Default.ResolvingUnmanagedDll += (assembly, libraryName) =>
				{
					lock (s_nativeLibraryLocationCache)
					{
						foreach (string candidateName in GetNativeLibraryCandidateFileNames(libraryName))
						{
							if (s_nativeLibraryLocationCache.TryGetValue(candidateName, out NativeLibraryCacheEntry entry))
							{
								if (File.Exists(entry.Path) && NativeLibrary.TryLoad(entry.Path, out IntPtr handle))
								{
									return handle;
								}
							}
						}
					}

					return IntPtr.Zero;
				};

				s_addedToNativeLibraryResolver = true;
			}
		}

		// Map of assembly name to path on disk
		private static readonly Dictionary<string, string> s_assemblyLocationCache = new(StringComparer.OrdinalIgnoreCase);
		// Track last modified date of each assembly, so we can ensure we always reference the latest one in the case of stale assemblies on disk.
		private static readonly Dictionary<string, DateTime> s_assemblyWriteTimes = new(StringComparer.OrdinalIgnoreCase);
		// Flag used to make sure we don't redundantly add resolvers
		private static bool s_addedToAssemblyResolver = false;
		// A native library on disk, with the position of its RID folder in the fallback chain (lower is more specific)
		private readonly record struct NativeLibraryCacheEntry(string Path, int RidPriority, DateTime LastWriteTimeUtc);
		// RID folders to search under runtimes/, most specific first
		private static readonly string[] s_nativeRuntimeIdentifiers = GetNativeRuntimeIdentifiers();
		// Library file names are case-insensitive on Windows and (by default) macOS, but case-sensitive on Linux
		private static readonly StringComparison s_nativeLibraryNameComparison = OperatingSystem.IsLinux() ? StringComparison.Ordinal : StringComparison.OrdinalIgnoreCase;
		// Map of native library file name to the library to load for this process
		private static readonly Dictionary<string, NativeLibraryCacheEntry> s_nativeLibraryLocationCache = new(StringComparer.FromComparison(s_nativeLibraryNameComparison));
		// Flag used to make sure we don't redundantly add the unmanaged resolver
		private static bool s_addedToNativeLibraryResolver = false;

	}
}
