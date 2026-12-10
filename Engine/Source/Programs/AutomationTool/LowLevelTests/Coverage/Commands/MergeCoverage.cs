// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.IO;
using System.Linq;
using AutomationTool;
using Gauntlet;
using LowLevelTests.Coverage.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace LowLevelTests.Coverage.Commands
{
	/// <summary>
	/// Merges Clang source-based coverage results (.profraw/.profdata + instrumented test executables) from
	/// one or more builds into a single report.
	///
	/// Usage:
	///   RunUAT MergeCoverage -Binary=&lt;path-to-exe-or-profraw-dir&gt; [-Binary=... repeated] -OutputDir=&lt;dir&gt;
	///     [-ReportType=html|lcov|both|none] [-MethodOnly] [-ToolTimeoutMinutes=&lt;default 15&gt;]
	///
	/// Pass -MethodOnly if every -Binary was built with -CodeCoverageMethodOnly.
	/// </summary>
	public class MergeCoverage : BuildCommand
	{
		public override ExitCode Execute()
		{
			string[] BinaryParams = ParseParamValues("Binary");
			string OutputDir = ParseParamValue("OutputDir", null);
			string ReportType = ParseParamValue("ReportType", "html");
			bool MethodOnly = ParseParam("MethodOnly");
			int ToolTimeoutMinutes = ParseParamInt("ToolTimeoutMinutes", TimeoutProcessRunner.DefaultToolTimeoutMinutes);

			if (BinaryParams.Length == 0)
			{
				Logger.LogError("No inputs specified. Use -Binary=<path-to-exe-or-dir> (repeatable) to specify at least one build to merge coverage from.");
				return ExitCode.Error_Arguments;
			}

			if (string.IsNullOrEmpty(OutputDir))
			{
				Logger.LogError("No output directory specified. Use -OutputDir=<dir>.");
				return ExitCode.Error_Arguments;
			}

			if (ToolTimeoutMinutes <= 0)
			{
				Logger.LogError("-ToolTimeoutMinutes must be a positive integer.");
				return ExitCode.Error_Arguments;
			}

			if (!Path.IsPathRooted(OutputDir))
			{
				OutputDir = Path.Combine(Unreal.RootDirectory.FullName, OutputDir);
			}

			List<CoverageMerger.BuildInput> Builds = new List<CoverageMerger.BuildInput>();
			foreach (string BinaryParam in BinaryParams)
			{
				string ResolvedPath = Path.IsPathRooted(BinaryParam) ? BinaryParam : Path.Combine(Unreal.RootDirectory.FullName, BinaryParam);

				if (!TryResolveBuildInput(ResolvedPath, out CoverageMerger.BuildInput Build))
				{
					return ExitCode.Error_Arguments;
				}

				Builds.Add(Build);
			}

			bool Succeeded = CoverageMerger.MergeAndGenerateReport(Builds, OutputDir, ReportType, MethodOnly,
				IsBuildMachine: CommandUtils.IsBuildMachine, ToolTimeoutMinutes, out _);
			return Succeeded ? ExitCode.Success : ExitCode.Error_Unknown;
		}

		/// <summary>Resolves a -Binary= argument (exe or containing dir) into a BuildInput.</summary>
		private bool TryResolveBuildInput(string ResolvedPath, out CoverageMerger.BuildInput Build)
		{
			Build = default;

			if (File.Exists(ResolvedPath))
			{
				Build = new CoverageMerger.BuildInput(ResolvedPath, Path.GetDirectoryName(ResolvedPath));
				return true;
			}

			if (Directory.Exists(ResolvedPath))
			{
				string[] ExeFiles = Directory.GetFiles(ResolvedPath, "*.exe");
				if (ExeFiles.Length == 0)
				{
					Logger.LogError("No executable found in directory: {Path}", ResolvedPath);
					return false;
				}
				if (ExeFiles.Length > 1)
				{
					string[] UnsuffixedExeFiles = ExeFiles.Where(Exe => !Path.GetFileNameWithoutExtension(Exe).Contains('-')).ToArray();
					if (UnsuffixedExeFiles.Length == 1)
					{
						Logger.LogInformation("Multiple executables found in {Path}; using the unambiguous, unsuffixed one: {Exe}", ResolvedPath, UnsuffixedExeFiles[0]);
						ExeFiles = UnsuffixedExeFiles;
					}
					else
					{
						Logger.LogWarning("Multiple executables found in {Path}, using the first: {Exe}", ResolvedPath, ExeFiles[0]);
					}
				}

				Build = new CoverageMerger.BuildInput(ExeFiles[0], ResolvedPath);
				return true;
			}

			Logger.LogError("-Binary path does not exist: {Path}", ResolvedPath);
			return false;
		}
	}
}
