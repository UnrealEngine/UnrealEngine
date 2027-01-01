// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Runtime.InteropServices;
using AutomationTool;
using EpicGames.Core;
using UnrealBuildTool;

namespace Gauntlet;

/// <summary>
/// The compiler that an instrumented Microsoft platform build recorded for its PGO profile, used to merge the profile with the same toolchain
/// </summary>
internal sealed class WindowsPGOProfileCompiler
{
	/// <summary>
	/// The recorded compiler, or null if there is no readable record
	/// </summary>
	public WindowsCompiler? Compiler { get; private init; }

	/// <summary>
	/// The recorded compiler version, or null if there is no readable record
	/// </summary>
	public string Version { get; private init; }

	/// <summary>
	/// Reads the compiler the instrumented build recorded for the given profile
	/// </summary>
	/// <param name="Profile">Path of the profile that the build uses</param>
	/// <returns>The recorded compiler, with a null Compiler if there is no readable record</returns>
	public static WindowsPGOProfileCompiler Read(string Profile)
	{
		// The instrumented link records its compiler beside the profile it produces; the per-directory file is only written by older builds
		string CompilerInfoFilename = Profile + ".compiler-info.txt";
		if (!File.Exists(CompilerInfoFilename))
		{
			CompilerInfoFilename = Path.Join(Path.GetDirectoryName(Profile), "PGOProfileCompilerInfo.txt");
		}

		if (File.Exists(CompilerInfoFilename))
		{
			string[] Lines = File.ReadAllLines(CompilerInfoFilename);
			if (Lines.Length >= 2 && Enum.TryParse(Lines[0], out WindowsCompiler RecordedCompiler))
			{
				Log.Info("PGO profile build used compiler: {0}. Version: {1}", RecordedCompiler.ToString(), Lines[1]);
				return new WindowsPGOProfileCompiler { Compiler = RecordedCompiler, Version = Lines[1] };
			}
		}

		Log.Warning("Error reading {0} to determine the compiler used to generate the PGO profile build", CompilerInfoFilename);
		return new WindowsPGOProfileCompiler();
	}

	/// <summary>
	/// Gets the llvm-profdata that merges into the given profile
	/// </summary>
	/// <param name="Profile">Path of the profile that the build uses</param>
	/// <returns>Path to llvm-profdata.exe</returns>
	public static string GetMergeToolPath(string Profile)
	{
		WindowsPGOProfileCompiler ProfileCompiler = Read(Profile);
		if (ProfileCompiler.Compiler.HasValue && !ProfileCompiler.Compiler.Value.IsClang())
		{
			throw new AutomationException("Only Clang PGO profiles can be merged, but the instrumented build used {0}", ProfileCompiler.Compiler.Value);
		}
		return ProfileCompiler.GetLlvmProfDataToolPath();
	}

	/// <summary>
	/// Gets the llvm-profdata of the recorded toolchain, or of the default Clang toolchain if there is no record
	/// </summary>
	/// <returns>Path to llvm-profdata.exe</returns>
	public string GetLlvmProfDataToolPath()
	{
		if (!RuntimeInformation.IsOSPlatform(OSPlatform.Windows)) // WindowsExports is only for Windows
		{
			throw new AutomationException("PGO profiles of Microsoft platforms can only be merged on Windows");
		}

		// Request the same toolchain used for PGO compilation
		WindowsCompiler ToolCompiler = Compiler ?? WindowsCompiler.Clang;
		bool FoundToolChain;
		DirectoryReference ToolChainDir = null;
		try
		{
			FoundToolChain = WindowsExports.TryGetPGOToolChainDir(ToolCompiler, Version, UnrealArch.X64, EpicGames.Core.Log.Logger, out ToolChainDir);
		}
		catch (BuildException)
		{
			// Thrown, rather than returning false, when the requested version isn't installed
			FoundToolChain = false;
		}
		if (!FoundToolChain)
		{
			if (!WindowsExports.TryGetToolChainDir(ToolCompiler, null, UnrealArch.X64, EpicGames.Core.Log.Logger, out _, out ToolChainDir, out _))
			{
				throw new AutomationException($"Failed to find a valid {ToolCompiler} toolchain");
			}
			Log.Warning("Failed to find {Compiler} toolchain directory for version {Version}. Falling back to default", ToolCompiler, Version);
		}

		FileReference ToolFile = FileReference.Combine(WindowsExports.GetClangToolPath(ToolCompiler, ToolChainDir), "llvm-profdata.exe");
		if (!FileReference.Exists(ToolFile))
		{
			throw new AutomationException("Failed to find {0}", ToolFile);
		}
		return ToolFile.FullName;
	}
}
