// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics.CodeAnalysis;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace EpicGames.UBA;

/// <summary>
/// Loads UbaHost from the runtimes folder beside this assembly, where <see cref="Utils.IsAvailable"/> looks for it.
/// </summary>
/// <remarks>
/// The default search only looks in that folder while deps.json lists a NuGet package's native library in it, and a
/// build for a runtime identifier puts those libraries beside the application instead. UbaHost stays in the runtimes
/// folder because it finds the detours libraries for other platforms' helpers in the runtimes folders next to its own.
/// </remarks>
internal static class UbaHostNativeLibrary
{
	/// <summary>
	/// Installs the resolver when the assembly loads, before any of its imports is bound.
	/// </summary>
	[ModuleInitializer]
	[SuppressMessage("Usage", "CA2255:The 'ModuleInitializer' attribute should not be used in libraries", Justification = "Each import is bound on its first call, and any of the assembly's types can make that call")]
	internal static void Initialize()
		=> NativeLibrary.SetDllImportResolver(typeof(UbaHostNativeLibrary).Assembly, Resolve);

	/// <summary>
	/// Loads UbaHost from the path <see cref="Utils.IsAvailable"/> checks
	/// </summary>
	/// <param name="libraryName">Name of the library an import binds to</param>
	/// <param name="assembly">Assembly declaring the import</param>
	/// <param name="searchPath">Search path of the import</param>
	/// <returns>Handle of the loaded library, or zero to leave the library to the default search</returns>
	private static IntPtr Resolve(string libraryName, Assembly assembly, DllImportSearchPath? searchPath)
	{
		// The default search still finds a copy beside the assembly, as in a package restored for a runtime identifier.
		return libraryName == "UbaHost" && NativeLibrary.TryLoad(Utils.GetLibraryPath(), out IntPtr handle) ? handle : IntPtr.Zero;
	}
}
