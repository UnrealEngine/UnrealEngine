// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using System.Linq;
using System.Runtime.InteropServices;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>
	/// Resolves libclang.dll + resource dir from Engine/Binaries/Win64/EpicClang, matching this Engine
	/// checkout instead of a hardcoded version - a mismatch can silently mis-mangle names.
	/// </summary>
	public static class EpicClangToolchain
	{
		public sealed class ToolchainPaths
		{
			public string LibClangDll;
			// Passed to clang as -resource-dir=... ; the bare libclang.dll ships with no builtin headers.
			public string ResourceDir;
		}

		/// <summary>Returns null if no EpicClang toolchain is present under this Engine directory.</summary>
		public static ToolchainPaths Resolve(string EngineDirectory)
		{
			string EpicClangRoot = Path.Combine(EngineDirectory, "Binaries", "Win64", "EpicClang");
			if (!Directory.Exists(EpicClangRoot))
			{
				return null;
			}

			// Versioned subdirs are named by major version (e.g. "20"); take the highest present.
			string VersionDir = Directory.GetDirectories(EpicClangRoot)
				.OrderByDescending(D => int.TryParse(Path.GetFileName(D), out int Version) ? Version : -1)
				.FirstOrDefault();
			if (VersionDir == null)
			{
				return null;
			}

			// Newer packages split bin/ by arch (bin/x64, bin/arm64); older ones don't. Try host-arch
			// first, fall back to the flat layout.
			string ArchDir = RuntimeInformation.ProcessArchitecture == Architecture.Arm64 ? "arm64" : "x64";
			string LibClangDll = Path.Combine(VersionDir, "bin", ArchDir, "libclang.dll");
			if (!File.Exists(LibClangDll))
			{
				LibClangDll = Path.Combine(VersionDir, "bin", "libclang.dll");
			}
			return File.Exists(LibClangDll) ? new ToolchainPaths { LibClangDll = LibClangDll, ResourceDir = VersionDir } : null;
		}
	}
}
