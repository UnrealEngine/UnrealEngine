// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.Json;
using AutomationTool;
using LowLevelTests.Coverage.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace LowLevelTests.Coverage.Commands
{
	/// <summary>
	/// Given a P4 changelist, picks which Low Level Test modules to run to cover its diff, and reports
	/// lines/functions the diff touches that no test covers.
	///
	/// Usage:
	///   RunUAT SelectCoverageModules -CL=&lt;changelist&gt; -Lcov=&lt;path-to-coverage.lcov&gt;
	///     [-ModuleCoverageIndex=&lt;path-to-module-coverage-index.json&gt;] [-OutputFile=&lt;path&gt;]
	///     [-Target=&lt;UBT target name&gt; -Platform=Win64 -Configuration=Development]
	///
	/// -Target opts into name-based drift rescue (see CoverageChecker) for lines that drifted too far to
	/// trust. -Platform/-Configuration only matter with -Target.
	///
	/// modulesTouched = each changed file's owning module, unioned with every module -ModuleCoverageIndex
	/// records as having executed the diff's specific touched function(s) - lcov alone can't attribute
	/// coverage to a module once merged. Without -ModuleCoverageIndex, only owning modules are selected.
	/// These are modules that could be affected, not necessarily what gets run (see -NarrowToTests).
	///
	/// testsToRun = every test that executed one of the diff's changed functions, with its owning module(s).
	/// Empty unless the index carries per-test attribution (method-only coverage builds only).
	///
	/// coverageGaps lists changed lines with no covering test, grouped by enclosing function, each with a
	/// suggested (unverified) test file location.
	/// </summary>
	[RequireSourceControl]
	public class SelectCoverageModules : BuildCommand
	{
		// Same set CheckCoverage uses - headers get SF: entries too (inline functions, .generated.h).
		internal static readonly string[] SourceExtensions = { ".cpp", ".cc", ".cxx", ".h", ".hpp", ".inl" };

		public override ExitCode Execute()
		{
			Stopwatch Timer = Stopwatch.StartNew();

			int? ChangelistNumber = ParseParamNullableInt("CL");
			string LcovPath = ParseParamValue("Lcov", null);
			string ModuleCoverageIndexPath = ParseParamValue("ModuleCoverageIndex", null);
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

			if (!string.IsNullOrEmpty(ModuleCoverageIndexPath) && !Path.IsPathRooted(ModuleCoverageIndexPath))
			{
				ModuleCoverageIndexPath = Path.Combine(Unreal.RootDirectory.FullName, ModuleCoverageIndexPath);
			}

			Logger.LogInformation("Loading lcov data from {LcovPath}...", LcovPath);
			LcovData Coverage;
			try
			{
				Coverage = LcovData.Load(LcovPath);
			}
			catch (Exception Ex) when (Ex is IOException || Ex is JsonException)
			{
				Logger.LogError("Could not read lcov file {LcovPath}: {Message}", LcovPath, Ex.Message);
				return ExitCode.Error_Unknown;
			}
			int? CoverageChangelist = LcovMetadata.ReadCoverageChangelist(LcovPath);

			ModuleCoverageIndexData Index = null;
			if (!string.IsNullOrEmpty(ModuleCoverageIndexPath))
			{
				if (File.Exists(ModuleCoverageIndexPath))
				{
					Logger.LogInformation("Loading module coverage index from {ModuleCoverageIndexPath}...", ModuleCoverageIndexPath);
					try
					{
						Index = ModuleCoverageIndexData.Load(ModuleCoverageIndexPath);
					}
					catch (Exception Ex) when (Ex is IOException || Ex is JsonException)
					{
						Logger.LogWarning("Could not read module coverage index {ModuleCoverageIndexPath}: {Message}; only owning modules will be selected.",
							ModuleCoverageIndexPath, Ex.Message);
					}
				}
				else
				{
					Logger.LogWarning("Module coverage index not found: {ModuleCoverageIndexPath}; only owning modules will be selected.", ModuleCoverageIndexPath);
				}
			}
			else
			{
				Logger.LogWarning("No -ModuleCoverageIndex specified; only owning modules will be selected - a module that only indirectly " +
					"exercises this diff through a dependency won't be picked up. Pass -ModuleCoverageIndex=<path-to-module-coverage-index.json> to include those.");
			}

			Logger.LogInformation("Reading changed files from CL {CL}...", ChangelistNumber.Value);
			List<ChangedFile> ChangedFiles = ChangelistDiffReader.GetChangedFiles(ChangelistNumber.Value, SourceExtensions, Logger);

			if (ChangedFiles.Count == 0)
			{
				Logger.LogInformation("No C++ source files with line changes found in CL {CL}.", ChangelistNumber.Value);
			}

			CoverageCheckReport CheckReport;
			long GenerateClangDatabaseMs = 0;
			long LibclangParseMs = 0;
			using (ClangNameResolutionContext NameResolution = ClangNameResolutionContext.BuildFromParams(TargetName, PlatformArg, ConfigurationArg, Logger))
			{
				CheckReport = CoverageChecker.CheckCoverage(ChangedFiles, Coverage, CoverageChangelist, Logger,
					() => NameResolution?.NameResolver, NameResolution != null ? NameResolution.GetCompileArgs : null,
					() => NameResolution?.CompileDatabaseDirectory);
				GenerateClangDatabaseMs = NameResolution?.GenerateClangDatabaseMs ?? 0;
				LibclangParseMs = NameResolution?.NameResolver?.TotalParseMs ?? 0;
			}

			if (ModuleCoverageCache.IsAvailable(Logger))
			{
				CoverageChecker.RecordDriftStreaksAsync(CheckReport, ChangelistNumber.Value, Logger).GetAwaiter().GetResult();
			}

			ModuleSelectionReport Report = BuildSelectionReport(ChangedFiles, CheckReport, Index);
			Report.DurationMs = Timer.ElapsedMilliseconds;
			Report.GenerateClangDatabaseMs = GenerateClangDatabaseMs;
			Report.LibclangParseMs = LibclangParseMs;
			// Remainder: diff reading, lcov parsing, line-range translation, JSON build.
			Report.SelectionLogicMs = Report.DurationMs - GenerateClangDatabaseMs - LibclangParseMs;
			Report.NameResolverUsed = CheckReport.NameResolverUsed;
			Logger.LogInformation("SelectCoverageModules took {DurationMs}ms (GenerateClangDatabase={GenerateClangDatabaseMs}ms, libclang parse={LibclangParseMs}ms, selection logic={SelectionLogicMs}ms, nameResolverUsed={NameResolverUsed}).",
				Report.DurationMs, Report.GenerateClangDatabaseMs, Report.LibclangParseMs, Report.SelectionLogicMs, Report.NameResolverUsed);

			string ReportJson = Report.ToJson();

			if (!string.IsNullOrEmpty(OutputFile))
			{
				if (!Path.IsPathRooted(OutputFile))
				{
					OutputFile = Path.Combine(Unreal.RootDirectory.FullName, OutputFile);
				}

				Directory.CreateDirectory(Path.GetDirectoryName(OutputFile));
				File.WriteAllText(OutputFile, ReportJson);
				Logger.LogInformation("Module selection report written to {OutputFile}", OutputFile);
			}

			Logger.LogInformation("{ReportJson}", ReportJson);

			return ExitCode.Success;
		}

		/// <summary>
		/// Builds modulesTouched (owning + indirect-covering modules) and coverageGaps (uncovered lines by function).
		/// Internal so RunSelectedCoverageTests can reuse it directly instead of re-shelling out to this command.
		/// </summary>
		internal static ModuleSelectionReport BuildSelectionReport(List<ChangedFile> ChangedFiles, CoverageCheckReport CheckReport, ModuleCoverageIndexData Index)
		{
			ModuleSelectionReport Report = new ModuleSelectionReport();
			SortedSet<string> ModulesTouched = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);
			SortedSet<string> TestsToRun = new SortedSet<string>(StringComparer.Ordinal);

			Dictionary<string, ChangedFile> ChangedByLocalPath = ChangedFiles.ToDictionary(F => F.LocalPath, StringComparer.OrdinalIgnoreCase);

			// Scope the Index lookup to the specific function(s) each file's changed lines fall in, not the whole file.
			foreach (FileCoverageResult FileResult in CheckReport.Files)
			{
				string OwningModule = ModulePathUtils.ExtractModuleName(FileResult.LocalPath);
				if (OwningModule != null)
				{
					ModulesTouched.Add(OwningModule);
				}

				if (Index != null)
				{
					// Distinct enclosing functions touched in this file; null = line outside any known function
					// or with no coverage data.
					HashSet<string> TouchedFunctions = new HashSet<string>(StringComparer.Ordinal);
					foreach (LineCoverageResult Line in FileResult.CoveredLines)
					{
						TouchedFunctions.Add(Line.EnclosingFunction);
					}
					foreach (LineCoverageResult Line in FileResult.LinesNeedingCoverage)
					{
						TouchedFunctions.Add(Line.EnclosingFunction);
					}

					foreach (string FunctionName in TouchedFunctions)
					{
						foreach (string CoveringModule in Index.FindModules(FileResult.LocalPath, FunctionName))
						{
							ModulesTouched.Add(CoveringModule);
						}
						foreach (string CoveringTest in Index.FindTests(FileResult.LocalPath, FunctionName))
						{
							TestsToRun.Add(CoveringTest);
						}
					}
				}
			}
			Report.ModulesTouched.AddRange(ModulesTouched);
			// Each test's owning module(s) come from Index.FindTestModules, not ModulesTouched above.
			foreach (string Test in TestsToRun)
			{
				Report.TestsToRun.Add(new TestToRunResult { Test = Test, Modules = Index?.FindTestModules(Test).ToList() ?? new List<string>() });
			}
			Report.TestsToRunAvailable = Index?.HasTestAttribution ?? false;

			foreach (FileCoverageResult FileResult in CheckReport.Files)
			{
				if (FileResult.LinesNeedingCoverage.Count == 0)
				{
					continue;
				}

				ChangedByLocalPath.TryGetValue(FileResult.LocalPath, out ChangedFile Changed);
				string Module = Changed != null ? ModulePathUtils.ExtractModuleName(Changed.LocalPath) : null;
				string SuggestedTestFile = BuildSuggestedTestFile(Module, FileResult.LocalPath);

				// Null EnclosingFunction (outside any known function) buckets under "(unknown)" rather than being dropped.
				foreach (IGrouping<string, LineCoverageResult> FunctionGroup in FileResult.LinesNeedingCoverage
					.GroupBy(Line => Line.EnclosingFunction ?? "(unknown)"))
				{
					Report.CoverageGaps.Add(new CoverageGapResult
					{
						DepotFile = FileResult.DepotFile,
						LocalPath = FileResult.LocalPath,
						Module = Module,
						Function = FunctionGroup.Key,
						Lines = FunctionGroup.Select(Line => Line.Line).OrderBy(L => L).ToList(),
						SuggestedTestFile = SuggestedTestFile,
					});
				}
			}

			return Report;
		}

		private static string BuildSuggestedTestFile(string Module, string LocalPath)
		{
			if (string.IsNullOrEmpty(Module))
			{
				return null;
			}

			string BaseName = Path.GetFileNameWithoutExtension(LocalPath);
			return $"{Module}/Tests/{BaseName}Test.cpp";
		}
	}

	/// <summary>Changed lines in one function with no covering test, plus a suggested test location.</summary>
	public sealed class CoverageGapResult
	{
		public string DepotFile;
		public string LocalPath;
		public string Module;
		public string Function;
		public List<int> Lines = new List<int>();
		public string SuggestedTestFile;
	}

	/// <summary>One testsToRun entry: a test name plus the module(s) that own it.</summary>
	public sealed class TestToRunResult
	{
		public string Test;
		public List<string> Modules = new List<string>();
	}

	public sealed class ModuleSelectionReport
	{
		// See class doc comment - not necessarily what actually gets run.
		public List<string> ModulesTouched = new List<string>();
		// Report-only - see SelectCoverageModules' doc comment. Empty when TestsToRunAvailable is false.
		public List<TestToRunResult> TestsToRun = new List<TestToRunResult>();
		// Whether the index consulted (if any) carried per-test attribution at all.
		public bool TestsToRunAvailable;
		public List<CoverageGapResult> CoverageGaps = new List<CoverageGapResult>();
		// Wall-clock time of the whole selection command, from arg parsing to report build.
		public long DurationMs;
		// The 3 timings below only break down DurationMs when -Target was passed (0 otherwise).
		public long GenerateClangDatabaseMs;
		public long LibclangParseMs;
		public long SelectionLogicMs;
		// True if the name-based drift rescue was actually consulted for at least one line - see
		// CoverageCheckReport.NameResolverUsed. Always false unless -Target was passed.
		public bool NameResolverUsed;

		public string ToJson()
		{
			using MemoryStream Stream = new MemoryStream();
			using (Utf8JsonWriter Writer = new Utf8JsonWriter(Stream, new JsonWriterOptions { Indented = true }))
			{
				Writer.WriteStartObject();

				Writer.WriteStartArray("modulesTouched");
				foreach (string Module in ModulesTouched)
				{
					Writer.WriteStringValue(Module);
				}
				Writer.WriteEndArray();

				Writer.WriteBoolean("testsToRunAvailable", TestsToRunAvailable);
				Writer.WriteStartArray("testsToRun");
				foreach (TestToRunResult Test in TestsToRun)
				{
					Writer.WriteStartObject();
					Writer.WriteString("test", Test.Test);
					Writer.WriteStartArray("modules");
					foreach (string Module in Test.Modules)
					{
						Writer.WriteStringValue(Module);
					}
					Writer.WriteEndArray();
					Writer.WriteEndObject();
				}
				Writer.WriteEndArray();

				Writer.WriteStartArray("coverageGaps");
				foreach (CoverageGapResult Gap in CoverageGaps)
				{
					Writer.WriteStartObject();
					Writer.WriteString("file", Gap.DepotFile);
					Writer.WriteString("localPath", Gap.LocalPath);
					if (Gap.Module != null)
					{
						Writer.WriteString("module", Gap.Module);
					}
					Writer.WriteString("function", Gap.Function);
					Writer.WriteStartArray("lines");
					foreach (int Line in Gap.Lines)
					{
						Writer.WriteNumberValue(Line);
					}
					Writer.WriteEndArray();
					if (Gap.SuggestedTestFile != null)
					{
						Writer.WriteString("suggestedTestFile", Gap.SuggestedTestFile);
					}
					Writer.WriteEndObject();
				}
				Writer.WriteEndArray();

				Writer.WriteNumber("durationMs", DurationMs);
				Writer.WriteNumber("generateClangDatabaseMs", GenerateClangDatabaseMs);
				Writer.WriteNumber("libclangParseMs", LibclangParseMs);
				Writer.WriteNumber("selectionLogicMs", SelectionLogicMs);
				Writer.WriteBoolean("nameResolverUsed", NameResolverUsed);

				Writer.WriteEndObject();
			}

			return System.Text.Encoding.UTF8.GetString(Stream.ToArray());
		}
	}
}
