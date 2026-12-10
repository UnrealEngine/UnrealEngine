// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace AutomationTool;

/// <summary>
/// Runs .NET commands using the selected installation and its SDK environment.
/// </summary>
public static class DotNetCommand
{
	/// <summary>
	/// Runs dotnet synchronously and checks its exit code.
	/// </summary>
	/// <param name="arguments">Raw command line. Use <see cref="CommandLineArguments.Join"/> when assembling argument tokens in C#.</param>
	/// <param name="workingDirectory">Working directory, or null to inherit the current directory.</param>
	/// <param name="environment">
	/// Child environment overrides. The .NET isolation settings take precedence over these entries.
	/// PATH is rebuilt from the parent's PATH. The supplied dictionary is not modified.
	/// </param>
	/// <param name="dotNetPath">Executable to use, or null for the engine's bundled installation.</param>
	/// <param name="errorLevel">Minimum exit code treated as an error. Negative exit codes always indicate failure.</param>
	/// <returns>The completed process result, including its exit code and captured output.</returns>
	public static IProcessResult Run(
		string? arguments = null,
		DirectoryReference? workingDirectory = null,
		IReadOnlyDictionary<string, string>? environment = null,
		FileReference? dotNetPath = null,
		int errorLevel = 1
	)
	{
		FileReference dotNetFile = dotNetPath ?? Unreal.DotnetPath;
		if (!FileReference.Exists(dotNetFile))
		{
			throw new AutomationException("DotNet is missing from {0}", dotNetFile);
		}

		Dictionary<string, string> envVars = CreateEnvironment(dotNetFile, environment, Environment.GetEnvironmentVariable("PATH"));
		IProcessResult result = CommandUtils.Run(dotNetFile.FullName, arguments, WorkingDir: workingDirectory?.FullName, Env: envVars);
		CheckExitCode(result.ExitCode, errorLevel);
			
		return result;
	}

	internal static Dictionary<string, string> CreateEnvironment(
		FileReference dotNetFile,
		IReadOnlyDictionary<string, string>? environment,
		string? currentPath
	)
	{
		Dictionary<string, string> envVars = environment == null ? new() : new(environment);
		string dotNetRoot = dotNetFile.Directory.FullName;

		// Preserve the task's PATH policy: filter the parent's PATH, then prepend the selected installation.
		// This intentionally takes precedence over a caller-supplied PATH override.
		string cleanPath = String.Join(Path.PathSeparator.ToString(),
			(currentPath ?? String.Empty).Split(Path.PathSeparator)
			.Where(p => !p.Contains("dotnet", StringComparison.OrdinalIgnoreCase))
		);
			
		envVars["PATH"] = $"{dotNetRoot}{Path.PathSeparator}{cleanPath}";

		// Keep the host and SDK resolver on the selected installation rather than a system-wide .NET installation.
		envVars["DOTNET_ROOT"] = dotNetRoot;
		envVars["DOTNET_MULTILEVEL_LOOKUP"] = "0";
		envVars["DOTNET_HOST_PATH"] = dotNetFile.FullName;
		envVars["DOTNET_MSBUILD_SDK_RESOLVER_CLI_DIR"] = dotNetRoot;
		envVars["DOTNET_ROLL_FORWARD"] = "Major";

		// Preserve the existing SDK discovery order; SDK version selection is not changed by this extraction.
		DirectoryReference sdkDir = DirectoryReference.Combine(dotNetFile.Directory, "sdk");
		if (DirectoryReference.Exists(sdkDir))
		{
			foreach (DirectoryReference versionDir in DirectoryReference.EnumerateDirectories(sdkDir).Reverse())
			{
				DirectoryReference sdksPath = DirectoryReference.Combine(versionDir, "Sdks");
				if (DirectoryReference.Exists(sdksPath))
				{
					envVars["DOTNET_MSBUILD_SDK_RESOLVER_SDKS_DIR"] = sdksPath.FullName;
					envVars["MSBuildSDKsPath"] = sdksPath.FullName;
					envVars["MSBuildExtensionsPath"] = versionDir.FullName;
					envVars["MSBUILD_EXE_PATH"] = FileReference.Combine(versionDir, "MSBuild.dll").FullName;
					envVars["DOTNET_MSBUILD_SDK_RESOLVER_SDKS_VER"] = versionDir.GetDirectoryName();
					break;
				}
			}
		}

		// Prevent Microsoft.NET.Sdk.ImportWorkloads.props from resolving workloads from other installations.
		envVars["MSBuildEnableWorkloadResolver"] = "false";
		return envVars;
	}

	internal static void CheckExitCode(int exitCode, int errorLevel)
	{
		if (exitCode < 0 || exitCode >= errorLevel)
		{
			Log.Logger.LogError(KnownLogEvents.ExitCode, "DotNet terminated with an exit code indicating an error ({ExitCode})", exitCode);
			throw new AutomationException("DotNet terminated with an exit code indicating an error ({0})", exitCode)
			{
				OutputFormat = AutomationExceptionOutputFormat.Silent
			};
		}
	}
}