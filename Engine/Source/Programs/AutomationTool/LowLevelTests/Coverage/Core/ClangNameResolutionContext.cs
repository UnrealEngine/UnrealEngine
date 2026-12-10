// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.IO;
using AutomationTool;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>
	/// Wires EpicClangToolchain + CompileCommandsProvider + ClangFunctionNameResolver into the
	/// GetNameResolver/GetCompileArgs pair for CoverageChecker's drift-rescue path. Lazily builds
	/// compile_commands.json on first GetCompileArgs call; any failure disables the rescue path
	/// (GetCompileArgs returns null forever) and CheckCoverage falls back to line-only coverage.
	/// </summary>
	public sealed class ClangNameResolutionContext : IDisposable
	{
		private readonly string TargetName;
		private readonly UnrealTargetPlatform Platform;
		private readonly UnrealTargetConfiguration Configuration;
		private readonly ILogger Logger;

		private bool Initialized;
		private CompileCommandsProvider CompileCommands;
		public ClangFunctionNameResolver NameResolver { get; private set; }

		/// <summary>Cwd UBT invoked clang-cl with; ClangFunctionNameResolver switches to it before
		/// parsing since the compile database's relative paths only resolve against it. Populated
		/// lazily along with NameResolver.</summary>
		public string CompileDatabaseDirectory => CompileCommands?.BaseDirectory;

		/// <summary>Wall-clock time of the GenerateClangDatabase UBT sub-process, or 0 if it never ran
		/// (GetCompileArgs was never called, or the toolchain wasn't found before reaching it).</summary>
		public long GenerateClangDatabaseMs { get; private set; }

		public ClangNameResolutionContext(string TargetName, UnrealTargetPlatform Platform, UnrealTargetConfiguration Configuration, ILogger Logger)
		{
			this.TargetName = TargetName;
			this.Platform = Platform;
			this.Configuration = Configuration;
			this.Logger = Logger;
		}

		/// <summary>Shared -Target/-Platform/-Configuration parsing for the coverage commands; returns
		/// null (feature disabled) when TargetName is null/empty, reproducing prior line-only behavior.</summary>
		public static ClangNameResolutionContext BuildFromParams(string TargetName, string PlatformArg, string ConfigurationArg, ILogger Logger)
		{
			if (string.IsNullOrEmpty(TargetName))
			{
				return null;
			}

			UnrealTargetPlatform Platform = UnrealTargetPlatform.Parse(PlatformArg);
			UnrealTargetConfiguration Configuration = (UnrealTargetConfiguration)Enum.Parse(typeof(UnrealTargetConfiguration), ConfigurationArg, ignoreCase: true);
			return new ClangNameResolutionContext(TargetName, Platform, Configuration, Logger);
		}

		/// <summary>Pass directly as CoverageChecker.CheckCoverage's GetCompileArgs.</summary>
		public string[] GetCompileArgs(string LocalPath)
		{
			if (!Initialized)
			{
				Initialized = true;
				Initialize();
			}
			return CompileCommands?.GetCompileArgs(LocalPath);
		}

		private void Initialize()
		{
			EpicClangToolchain.ToolchainPaths Toolchain = EpicClangToolchain.Resolve(Unreal.EngineDirectory.FullName);
			if (Toolchain == null)
			{
				Logger.LogWarning("No EpicClang toolchain found under {EngineDirectory}; name-based drift rescue is disabled for this run.",
					Unreal.EngineDirectory.FullName);
				return;
			}

			string OutputDir = Path.Combine(Unreal.EngineDirectory.FullName, "Intermediate", "LowLevelTestsCoverage", "ClangDatabase");
			string CompileCommandsPath = Path.Combine(OutputDir, "compile_commands.json");

			Stopwatch Timer = Stopwatch.StartNew();
			bool Generated = GenerateCompileCommands(OutputDir);
			GenerateClangDatabaseMs = Timer.ElapsedMilliseconds;
			if (!Generated)
			{
				return;
			}

			try
			{
				CompileCommands = CompileCommandsProvider.Load(CompileCommandsPath, Toolchain);
			}
			catch (Exception Ex) when (Ex is IOException || Ex is System.Text.Json.JsonException)
			{
				Logger.LogWarning("Could not read {CompileCommandsPath}: {Message}; name-based drift rescue is disabled for this run.",
					CompileCommandsPath, Ex.Message);
				return;
			}

			try
			{
				// Broad catch (unlike the Load guard above): a native P/Invoke load failure can surface as
				// DllNotFoundException, BadImageFormatException, EntryPointNotFoundException, etc.
				// depending on platform/toolchain mismatch, and the class doc promises any failure here
				// disables the rescue path rather than crashing the run.
				NameResolver = new ClangFunctionNameResolver(Toolchain.LibClangDll);
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not load libclang from {LibClangDll}: {Message}; name-based drift rescue is disabled for this run.",
					Toolchain.LibClangDll, Ex.Message);
			}
		}

		private bool GenerateCompileCommands(string OutputDir)
		{
			Directory.CreateDirectory(OutputDir);
			string LogFilePath = Path.Combine(CommandUtils.CmdEnv.LogFolder, $"GenerateClangDatabase-{TargetName}-{Guid.NewGuid():N}.txt");
			string Args = $"-Mode=GenerateClangDatabase -Compiler=Clang {TargetName} {Platform} {Configuration} -OutputDir=\"{OutputDir}\"";
			string CommandLine = $"\"{UnrealBuild.UnrealBuildToolDll}\" {Args}";

			Logger.LogInformation("Generating clang compile database for {TargetName} {Platform} {Configuration} (builds a real UBT makefile - may take a while)...",
				TargetName, Platform, Configuration);

			TimeoutProcessRunner.RunResult Result = TimeoutProcessRunner.Run(
				Unreal.DotnetPath.FullName, CommandLine, LogFilePath, TimeoutProcessRunner.DefaultBuildTimeoutMinutes, "GenerateClangDatabase", Logger);

			if (!Result.Succeeded)
			{
				Logger.LogWarning("GenerateClangDatabase failed (exit code {ExitCode}{TimedOutSuffix}); name-based drift rescue is disabled for this run. See log: {LogFilePath}",
					Result.ExitCode, Result.TimedOut ? ", timed out" : "", LogFilePath);
				return false;
			}

			return true;
		}

		public void Dispose() => NameResolver?.Dispose();
	}
}
