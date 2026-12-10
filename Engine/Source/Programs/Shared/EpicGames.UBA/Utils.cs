// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using EpicGames.Core;

namespace EpicGames.UBA
{
	/// <summary>
	/// Utils
	/// </summary>
	public static partial class Utils
	{
		/// <summary>
		/// Is UBA available?
		/// </summary>
		public static bool IsAvailable() => s_available.Value;
		static readonly Lazy<bool> s_available = new(() => File.Exists(GetLibraryPath()));

		/// <summary>
		/// Paths that are not allowed to be transferred over the network for UBA remote agents.
		/// </summary>
		/// <returns>IEnumerable of disallowed paths</returns>
		public static IEnumerable<DirectoryReference> DisallowedPaths => s_disallowedPaths.Order().Distinct();
		static readonly ConcurrentBag<DirectoryReference> s_disallowedPaths = [];

		/// <summary>
		/// Binary directories that can be used in place of a host architecture directory, to allow for using helpers of a different architecture or operating system.
		/// </summary>
		/// <returns>IEnumerable of alternatives; a host path may appear once per kind of helper</returns>
		public static IEnumerable<CrossArchitecturePath> CrossArchitecturePaths => [.. s_crossArchitecturePaths.Keys.OrderBy(x => x.Path).ThenBy(x => x.CrossPath)];
		static readonly ConcurrentDictionary<CrossArchitecturePath, byte> s_crossArchitecturePaths = [];

		/// <summary>
		/// Mapping of a folder path to a single hash, to allow for hashing an entire folder so each individual file does not need to be processed.
		/// </summary>
		public static IEnumerable<KeyValuePair<DirectoryReference, string>> PathHashes => s_pathHashes.ToArray().OrderBy(x => x.Key);
		static readonly ConcurrentDictionary<DirectoryReference, string> s_pathHashes = [];

		/// <summary>
		/// Registers a path that is not allowed to be transferred over the network for UBA remote agents.
		/// </summary>
		/// <param name="paths">The paths to add to the disallowed list</param>
		public static void RegisterDisallowedPaths(params DirectoryReference[] paths)
		{
			DirectoryReference[] canonicalPaths = new DirectoryReference[paths.Length];
			for (int i = 0; i < paths.Length; ++i)
			{
				DirectoryReference path = paths[i];
				DirectoryReference canonicalPath = DirectoryReference.FindCorrectCase(path);
				canonicalPaths[i] = canonicalPath;
				if (!s_disallowedPaths.Contains(canonicalPath))
				{
					s_disallowedPaths.Add(canonicalPath);
				}
			}
			DisallowedPathRegistered?.Invoke(DisallowedPaths, new(canonicalPaths));
		}

		/// <summary>
		/// Registers a binary directory that can be used in place of a host architecture directory
		/// </summary>
		/// <param name="path">host architecture path</param>
		/// <param name="crossPath">path to use on a matching helper, or <paramref name="path"/> itself for multi-architecture binaries</param>
		/// <param name="platform">operating system the helper must be running</param>
		/// <param name="architecture">architecture the helper must be running</param>
		public static void RegisterCrossArchitecturePath(DirectoryReference path, DirectoryReference crossPath, OSPlatform platform, Architecture architecture)
		{
			CrossArchitecturePath entry = new(DirectoryReference.FindCorrectCase(path), DirectoryReference.FindCorrectCase(crossPath), platform, architecture);
			if (s_crossArchitecturePaths.TryAdd(entry, 0))
			{
				CrossArchitecturePathRegistered?.Invoke(CrossArchitecturePaths, new(entry));
			}
		}

		/// <summary>
		/// Bit identifying a machine kind in a cross capability set. Layout must match MakeCrossCapability in UbaPlatform.h.
		/// </summary>
		/// <param name="platform">Operating system of the machine</param>
		/// <param name="architecture">Architecture of the machine</param>
		/// <returns>The bit, or zero if the pair is not representable</returns>
		public static byte MakeCrossCapability(OSPlatform platform, Architecture architecture)
		{
			int os = ToNativeOperatingSystem(platform);
			int arch = ToNativeArchitecture(architecture);
			if (os == 0 || arch == 0)
			{
				return 0;
			}
			return (byte)(1u << ((os - 1) * CrossCapabilityArchCount + (arch - 1)));
		}

		// Must match CrossCapabilityArchCount in UbaPlatform.h
		const int CrossCapabilityArchCount = 2;

		// Values must match the OperatingSystem and ProcessorArchitecture enums in UbaBase.h, where zero is Any
		internal static byte ToNativeOperatingSystem(OSPlatform platform)
		{
			return platform switch
			{
				_ when platform == OSPlatform.Windows => 1,
				_ when platform == OSPlatform.Linux => 2,
				_ when platform == OSPlatform.OSX => 3,
				_ => 0,
			};
		}

		internal static byte ToNativeArchitecture(Architecture architecture)
		{
			return architecture switch
			{
				Architecture.X64 => 1,
				Architecture.Arm64 => 2,
				_ => 0,
			};
		}

		/// <summary>
		/// Registers a hash for a path
		/// </summary>
		/// <param name="path">The path to add</param>
		/// <param name="hash">The hash string</param>
		public static void RegisterPathHash(DirectoryReference path, string hash)
		{
			DirectoryReference canonicalPath = DirectoryReference.FindCorrectCase(path);
			if (s_pathHashes.TryAdd(canonicalPath, hash))
			{
				PathHashRegistered?.Invoke(PathHashes, new(canonicalPath, hash));
			}
		}

		/// <summary>
		/// Delegate for registering a remote disallowed path
		/// </summary>
		/// <param name="sender">collection that is being changed</param>
		/// <param name="e">event args containing which paths were added</param>
		public delegate void DisallowedPathRegisteredEventHandler(IEnumerable<DirectoryReference> sender, DisallowedPathRegisteredEventArgs e);

		/// <summary>
		/// Delegate for registering a cross architecture path
		/// </summary>
		/// <param name="sender">collection that is being changed</param>
		/// <param name="e">event args containing which path was added</param>
		public delegate void CrossArchitecturePathRegisteredEventHandler(IEnumerable<CrossArchitecturePath> sender, CrossArchitecturePathRegisteredEventArgs e);

		/// <summary>
		/// Delegate for registering a path hash
		/// </summary>
		/// <param name="sender">collection that is being changed</param>
		/// <param name="e">event args containing which path was added</param>
		public delegate void PathHashRegisteredEventHandler(IEnumerable<KeyValuePair<DirectoryReference, string>> sender, PathHashRegisteredEventArgs e);

		/// <summary>
		/// Remote disallowed path registered event handler
		/// </summary>
		public static event DisallowedPathRegisteredEventHandler? DisallowedPathRegistered;

		/// <summary>
		/// Cross architecture path registered event handler
		/// </summary>
		public static event CrossArchitecturePathRegisteredEventHandler? CrossArchitecturePathRegistered;

		/// <summary>
		/// Remote disallowed path registered event handler
		/// </summary>
		public static event PathHashRegisteredEventHandler? PathHashRegistered;

		/// <summary>
		/// Get the path to the p/invoke library that would be loaded 
		/// </summary>
		/// <returns>The path to the library</returns>
		/// <exception cref="PlatformNotSupportedException">If the operating system is not supported</exception>
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Globalization", "CA1308:Normalize strings to uppercase", Justification = "folder path is lowercase")]
		internal static string GetLibraryPath()
		{
			string arch = RuntimeInformation.ProcessArchitecture.ToString().ToLowerInvariant();
			string assemblyFolder = Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location)!;
			if (OperatingSystem.IsWindows())
			{
				return Path.Combine(assemblyFolder, "runtimes", $"win-{arch}", "native", "UbaHost.dll");
			}
			else if (OperatingSystem.IsLinux())
			{
				return Path.Combine(assemblyFolder, "runtimes", $"linux-{arch}", "native", "libUbaHost.so");
			}
			else if (OperatingSystem.IsMacOS())
			{
				return Path.Combine(assemblyFolder, "runtimes", $"osx-{arch}", "native", "libUbaHost.dylib");
			}
			throw new PlatformNotSupportedException();
		}
	}

	/// <summary>
	/// Event args for registering a remote disallowed path
	/// </summary>
	public sealed class DisallowedPathRegisteredEventArgs(params DirectoryReference[] paths) : EventArgs
	{
		/// <summary>
		/// The paths being registered
		/// </summary>
		public IEnumerable<DirectoryReference> Paths { get; } = paths;
	}

	/// <summary>
	/// A binary directory that can be used in place of a host architecture directory, and the helper it runs on.
	/// </summary>
	/// <param name="Path">Host architecture path</param>
	/// <param name="CrossPath">Path to use on a matching helper, or <paramref name="Path"/> itself for multi-architecture binaries</param>
	/// <param name="Platform">Operating system the helper must be running</param>
	/// <param name="Architecture">Architecture the helper must be running</param>
	public readonly record struct CrossArchitecturePath(DirectoryReference Path, DirectoryReference CrossPath, OSPlatform Platform, Architecture Architecture);

	/// <summary>
	/// Event args for registering a cross architecture path
	/// </summary>
	public sealed class CrossArchitecturePathRegisteredEventArgs(CrossArchitecturePath crossArchitecturePath) : EventArgs
	{
		/// <summary>
		/// The alternative being registered
		/// </summary>
		public CrossArchitecturePath CrossArchitecturePath { get; } = crossArchitecturePath;
	}

	/// <summary>
	/// Event args for registering a path hash
	/// </summary>
	public sealed class PathHashRegisteredEventArgs(DirectoryReference path, string hash) : EventArgs
	{
		/// <summary>
		/// The path being registered
		/// </summary>
		public DirectoryReference Path { get; } = path;

		/// <summary>
		/// The hash for the path being registered
		/// </summary>
		public string Hash { get; } = hash;
	}
}
