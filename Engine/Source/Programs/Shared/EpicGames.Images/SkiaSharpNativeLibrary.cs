// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Threading;
using SkiaSharp;

namespace EpicGames.Images;

/// <summary>
/// Loads SkiaSharp's native library from the runtimes folder beside SkiaSharp.dll before the operating system searches
/// for it. Hosts that load this assembly as a plugin, such as AutomationTool, only resolve a package's native libraries
/// once that search has failed, and it searches PATH, where other software installs its own incompatible libSkiaSharp.
/// </summary>
internal static class SkiaSharpNativeLibrary
{
	/// <summary>
	/// Installs the resolver unless the application already set one for SkiaSharp. Must run before the first call into
	/// SkiaSharp, since the native library is resolved only once.
	/// </summary>
	public static void EnsureResolver()
	{
		lock (s_lockObject)
		{
			if (s_resolverAttempted)
			{
				return;
			}
			s_resolverAttempted = true;

			try
			{
				NativeLibrary.SetDllImportResolver(typeof(SKImage).Assembly, Resolve);
			}
			catch (InvalidOperationException)
			{
				// The application has its own resolver for SkiaSharp, so it decides where the library comes from.
			}
		}
	}

	private static readonly Lock s_lockObject = new();

	private static bool s_resolverAttempted;

	private static IntPtr Resolve(string libraryName, Assembly assembly, DllImportSearchPath? searchPath)
	{
		string? assemblyDirectory = Path.GetDirectoryName(assembly.Location);
		if (!String.IsNullOrEmpty(assemblyDirectory))
		{
			string fileName = libraryName + (OperatingSystem.IsWindows() ? ".dll" : OperatingSystem.IsMacOS() ? ".dylib" : ".so");
			foreach (string runtimeIdentifier in GetRuntimeIdentifiers())
			{
				string libraryPath = Path.Combine(assemblyDirectory, "runtimes", runtimeIdentifier, "native", fileName);
				if (File.Exists(libraryPath) && NativeLibrary.TryLoad(libraryPath, out IntPtr handle))
				{
					return handle;
				}
			}
		}

		// The default search still finds a copy beside SkiaSharp.dll, as in RID-specific builds.
		return IntPtr.Zero;
	}

	private static string[] GetRuntimeIdentifiers()
	{
		// SkiaSharp's macOS library is universal and lives under runtimes/osx; the others are per architecture.
		string os = OperatingSystem.IsWindows() ? "win" : OperatingSystem.IsMacOS() ? "osx" : "linux";
		string? architecture = RuntimeInformation.ProcessArchitecture switch
		{
			Architecture.X64 => "x64",
			Architecture.Arm64 => "arm64",
			Architecture.X86 => "x86",
			_ => null,
		};
		return architecture == null ? [os] : [$"{os}-{architecture}", os];
	}
}
