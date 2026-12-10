// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using AutomationTool;
using LowLevelTests.Coverage.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace LowLevelTests.Coverage.Commands
{
	/// <summary>
	/// Checks whether a CL's changed C++ lines are covered by an existing lcov report (from
	/// "MergeCoverage -ReportType=lcov"). lcov has no per-test attribution, so reports per module
	/// whether its own Tests/ sources appear covered, rather than naming which test covers a diff.
	///
	/// Usage: RunUAT CheckCoverage -CL=&lt;changelist&gt; -Lcov=&lt;path-to-coverage.lcov&gt; [-OutputFile=&lt;path&gt;]
	///     [-Target=&lt;UBT target name&gt; -Platform=Win64 -Configuration=Development]
	///
	/// -Target opts into name-based drift rescue (see CoverageChecker): resolves a too-drifted line's
	/// enclosing function by name via a real clang compile database instead of discarding the match.
	/// -Platform/-Configuration only matter with -Target.
	/// </summary>
	[RequireSourceControl]
	public class CheckCoverage : BuildCommand
	{
		// Headers included too - inline functions/.generated.h get their own SF: entries.
		private static readonly string[] SourceExtensions = { ".cpp", ".cc", ".cxx", ".h", ".hpp", ".inl" };

		public override ExitCode Execute()
		{
			Stopwatch Timer = Stopwatch.StartNew();

			int? ChangelistNumber = ParseParamNullableInt("CL");
			string LcovPath = ParseParamValue("Lcov", null);
			string OutputFile = ParseParamValue("OutputFile", null);
			string TargetName = ParseParamValue("Target", null);
			string PlatformArg = ParseParamValue("Platform", "Win64");
			string ConfigurationArg = ParseParamValue("Configuration", "Development");

			if (ChangelistNumber == null)
			{
				Logger.LogError("No changelist specified. Use -CL=<changelist>.");
				return ExitCode.Error_Arguments;
			}

			if (string.IsNullOrEmpty(LcovPath))
			{
				Logger.LogError("No lcov file specified. Use -Lcov=<path-to-coverage.lcov>.");
				return ExitCode.Error_Arguments;
			}

			if (!Path.IsPathRooted(LcovPath))
			{
				LcovPath = Path.Combine(Unreal.RootDirectory.FullName, LcovPath);
			}

			if (!File.Exists(LcovPath))
			{
				Logger.LogError("Lcov file not found: {LcovPath}", LcovPath);
				return ExitCode.Error_Arguments;
			}

			Logger.LogInformation("Loading lcov data from {LcovPath}...", LcovPath);
			LcovData Coverage = LcovData.Load(LcovPath);

			int? CoverageChangelist = LcovMetadata.ReadCoverageChangelist(LcovPath);
			if (CoverageChangelist != null)
			{
				Logger.LogInformation("Lcov was captured at CL {CoverageCL}; per-file coverage data will be translated to each file's current line numbering before matching, so drift since the coverage run doesn't misalign results.", CoverageChangelist.Value);
			}
			else
			{
				Logger.LogWarning("No {MetaSuffix} sidecar found next to the lcov file; coverage data will be matched against its original line numbers with no drift correction. " +
					"If unrelated edits have landed in a touched file since the lcov was captured, line numbers may be misaligned and coverage status may be reported incorrectly. " +
					"Regenerate coverage with a build that writes this sidecar (see MergeCoverage.WriteLcovMetadata) to get accurate results.",
					LcovMetadata.MetaFileSuffix);
			}

			Logger.LogInformation("Reading changed files from CL {CL}...", ChangelistNumber.Value);
			List<ChangedFile> ChangedFiles = ChangelistDiffReader.GetChangedFiles(ChangelistNumber.Value, SourceExtensions, Logger);

			if (ChangedFiles.Count == 0)
			{
				Logger.LogInformation("No C++ source files with line changes found in CL {CL}.", ChangelistNumber.Value);
			}

			CoverageCheckReport Report;
			using (ClangNameResolutionContext NameResolution = ClangNameResolutionContext.BuildFromParams(TargetName, PlatformArg, ConfigurationArg, Logger))
			{
				Report = CoverageChecker.CheckCoverage(ChangedFiles, Coverage, CoverageChangelist, Logger,
					() => NameResolution?.NameResolver, NameResolution != null ? NameResolution.GetCompileArgs : null,
					() => NameResolution?.CompileDatabaseDirectory);
			}

			if (ModuleCoverageCache.IsAvailable(Logger))
			{
				CoverageChecker.RecordDriftStreaksAsync(Report, ChangelistNumber.Value, Logger).GetAwaiter().GetResult();
			}

			Report.DurationMs = Timer.ElapsedMilliseconds;
			Logger.LogInformation("CheckCoverage took {DurationMs}ms (nameResolverUsed={NameResolverUsed}).", Report.DurationMs, Report.NameResolverUsed);

			string ReportJson = Report.ToJson();

			if (!string.IsNullOrEmpty(OutputFile))
			{
				if (!Path.IsPathRooted(OutputFile))
				{
					OutputFile = Path.Combine(Unreal.RootDirectory.FullName, OutputFile);
				}

				Directory.CreateDirectory(Path.GetDirectoryName(OutputFile));
				File.WriteAllText(OutputFile, ReportJson);
				Logger.LogInformation("Coverage check report written to {OutputFile}", OutputFile);
			}

			Logger.LogInformation("{ReportJson}", ReportJson);

			return ExitCode.Success;
		}
	}
}
