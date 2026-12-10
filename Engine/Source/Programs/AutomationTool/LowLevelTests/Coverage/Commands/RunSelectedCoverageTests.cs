// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using AutomationTool;
using EpicGames.Horde;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Utilities;
using LowLevelTests.Coverage.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace LowLevelTests.Coverage.Commands
{
	/// <summary>
	/// Pre-submit gate: fetches the nightly coverage.lcov for -CoverageTarget, diffs -CL against it
	/// (SelectCoverageModules) to get modulesTouched, then builds and runs -RunTarget filtered to just those
	/// modules via a nested "Run Low Level Tests" BuildGraph node - no coverage instrumentation, just a fast
	/// implicit test pass scoped to what the CL could plausibly have broken.
	///
	/// Usage:
	///   RunUAT RunSelectedCoverageTests -CL=&lt;changelist&gt; [-CoverageTarget=&lt;TargetNameFinal, default UnrealEditorTests&gt;]
	///     [-RunTarget=&lt;implicit test Target.cs name, default CoverageTarget minus trailing "Tests"&gt;]
	///     [-Stream=&lt;streamId&gt;] [-OutputDir=&lt;dir&gt;] [-Force]
	///     [-RequireStreamContains=&lt;default Fortnite/Main&gt;] [-ModuleCoverageIndex=&lt;path&gt;]
	///     [-BuildTimeoutMinutes=&lt;default 30&gt;] [-TestTimeoutMinutes=&lt;default 20&gt;] [-NarrowToTests]
	///     [-EnableNameResolution] [-Configuration=Development]
	///
	/// -EnableNameResolution opts into name-based drift rescue (see CoverageChecker) for module selection,
	/// generating a clang compile database against -RunTarget/Win64/-Configuration. Off by default - costs a
	/// real UBT build-graph pass.
	///
	/// -Stream defaults to UE_HORDE_STREAMID, else derived from the current P4 stream
	/// (FetchCoverageLcov.DeriveLocalStreamId).
	///
	/// Always builds/runs Win64: LowLevelTests/General.xml's DynamicTarget expansion hardcodes it.
	///
	/// -RequireStreamContains gates the command to one stream (only Fortnite/Main has nightly coverage today);
	/// a mismatch is a silent no-op success. Empty string disables it.
	///
	/// No Horde server configured locally (UE_HORDE_URL, or HKCU/HKLM Software\Epic Games\Horde Url), and a
	/// missing/unreachable nightly lcov artifact, are also no-op successes - coverage-infra issues, not CL ones.
	///
	/// Selection is intersected with the modules -CoverageTarget's lcov actually contains. A touched module
	/// outside that set (e.g. a Program module like SubmitTool) can't run in -RunTarget's test binary and
	/// would otherwise crash UBT ("Conflicting module short names ... LaunchTests"); dropping it is a no-op success.
	///
	/// -CoverageTarget/-RunTarget are split because module selection needs the built binary name
	/// (TargetNameFinal) the nightly lcov was captured under, while build+run uses the Target.cs name via
	/// DynamicTarget. -RunTarget defaults by stripping "Tests" for the common same-implicit-target case.
	///
	/// -NarrowToTests (opt-in, off by default) narrows to testsToRun's own modules instead of every test in
	/// each touched module. Falls back to the whole module only if the index lacks attribution outright; if
	/// attribution exists but finds nothing for this CL, that's trusted as "nothing to run", not papered over.
	///
	/// Reuses FetchCoverageLcov and SelectCoverageModules' logic in-process rather than shelling out.
	/// </summary>
	[RequireSourceControl]
	// Only CurrentDepotBranch is read, not Changelist/CodeChangelist (CL comes from the cmdline arg) - saves ~a minute at startup.
	[DoesNotNeedSourceControlCL]
	public class RunSelectedCoverageTests : BuildCommand
	{
		public override ExitCode Execute()
		{
			int? ChangelistNumber = ParseParamNullableInt("CL");
			string CoverageTarget = ParseParamValue("CoverageTarget", "UnrealEditorTests");
			string RunTarget = ParseParamValue("RunTarget", null);
			string StreamIdParam = ParseParamValue("Stream", null);
			string OutputDir = ParseParamValue("OutputDir", null);
			bool Force = ParseParam("Force");
			string RequireStreamContains = ParseParamValue("RequireStreamContains", "Fortnite/Main");
			string ModuleCoverageIndexPath = ParseParamValue("ModuleCoverageIndex", null);
			int BuildTimeoutMinutes = ParseParamInt("BuildTimeoutMinutes", TimeoutProcessRunner.DefaultBuildTimeoutMinutes);
			int TestTimeoutMinutes = ParseParamInt("TestTimeoutMinutes", TimeoutProcessRunner.DefaultTestTimeoutMinutes);
			bool NarrowToTests = ParseParam("NarrowToTests");
			bool EnableNameResolution = ParseParam("EnableNameResolution");
			string ConfigurationArg = ParseParamValue("Configuration", "Development");

			if (ChangelistNumber == null)
			{
				Logger.LogError("No changelist specified. Use -CL=<changelist>.");
				return ExitCode.Error_Arguments;
			}

			if (!string.IsNullOrEmpty(RequireStreamContains))
			{
				string Branch = (CommandUtils.P4Enabled || CommandUtils.LoreEnabled) ? CommandUtils.CurrentDepotBranch : null;
				if (Branch == null || Branch.IndexOf(RequireStreamContains, StringComparison.OrdinalIgnoreCase) < 0)
				{
					Logger.LogInformation("Current stream ('{Branch}') doesn't contain '{RequireStreamContains}'; nightly coverage isn't available here yet, so there's nothing to select or run. Skipping.",
						Branch ?? "<none>", RequireStreamContains);
					return ExitCode.Success;
				}
			}

			if (string.IsNullOrEmpty(RunTarget))
			{
				RunTarget = StripTestsSuffix(CoverageTarget);
			}

			StreamId? Stream = null;
			if (!string.IsNullOrEmpty(StreamIdParam))
			{
				Stream = new StreamId(StreamIdParam);
			}
			else if (string.IsNullOrEmpty(HordeEnvVars.StreamId))
			{
				Stream = FetchCoverageLcov.DeriveLocalStreamId(Logger);
			}

			if (string.IsNullOrEmpty(OutputDir))
			{
				OutputDir = Path.Combine(Unreal.EngineDirectory.FullName, "Saved", "LowLevelTestsCoverage", CoverageTarget);
			}
			else if (!Path.IsPathRooted(OutputDir))
			{
				OutputDir = Path.Combine(Unreal.RootDirectory.FullName, OutputDir);
			}

			if (HordeOptions.GetServerUrlFromEnvironmentOrDefault() == null)
			{
				Logger.LogInformation("No Horde server configured locally (UE_HORDE_URL env var, or HKCU/HKLM Software\\Epic Games\\Horde Url); " +
					"nightly coverage isn't reachable here, so there's nothing to select or run. Skipping.");
				return ExitCode.Success;
			}

			Logger.LogInformation("Fetching latest nightly coverage.lcov for '{CoverageTarget}'...", CoverageTarget);
			if (!FetchCoverageLcov.FetchIfNeeded(CoverageTarget, OutputDir, Logger, Stream, Force))
			{
				Logger.LogWarning("Could not fetch a coverage.lcov artifact for '{CoverageTarget}'; can't select modules to run without it. Skipping.", CoverageTarget);
				return ExitCode.Success;
			}

			string LcovPath = Path.Combine(OutputDir, "coverage.lcov");
			if (string.IsNullOrEmpty(ModuleCoverageIndexPath))
			{
				ModuleCoverageIndexPath = Path.Combine(OutputDir, ModuleCoverageIndex.FileName);
			}
			else if (!Path.IsPathRooted(ModuleCoverageIndexPath))
			{
				ModuleCoverageIndexPath = Path.Combine(Unreal.RootDirectory.FullName, ModuleCoverageIndexPath);
			}

			string NameResolutionTarget = EnableNameResolution ? RunTarget : null;
			ModuleSelectionReport Report = SelectModulesToRun(ChangelistNumber.Value, LcovPath, ModuleCoverageIndexPath, NameResolutionTarget, ConfigurationArg, out HashSet<string> CoveredModules);
			if (Report == null)
			{
				return ExitCode.Error_Unknown;
			}

			Report.ModulesTouched = KeepModulesCoverageTargetBuilds(Report.ModulesTouched, CoveredModules, CoverageTarget);

			if (Report.ModulesTouched.Count == 0)
			{
				Logger.LogInformation("CL {CL} doesn't touch any module covered by '{CoverageTarget}'; nothing to run.", ChangelistNumber.Value, CoverageTarget);
				return ExitCode.Success;
			}

			Logger.LogInformation("Selected {Count} touched module(s): {Modules}", Report.ModulesTouched.Count, string.Join(", ", Report.ModulesTouched));

			List<string> TestsToRun = null;
			List<string> ModulesToRun = Report.ModulesTouched;
			if (NarrowToTests)
			{
				if (!Report.TestsToRunAvailable)
				{
					Logger.LogInformation("-NarrowToTests was passed, but the module coverage index has no per-test attribution; running the whole touched module(s) instead.");
				}
				else if (Report.TestsToRun.Count == 0)
				{
					// Attribution exists but found nothing for this CL - trust that, don't fall back to whole-module.
					Logger.LogInformation("-NarrowToTests was passed, but no indexed test covers CL {CL}'s changed functions; nothing to run.", ChangelistNumber.Value);
					ModulesToRun = new List<string>();
				}
				else
				{
					TestsToRun = Report.TestsToRun.Select(T => T.Test).ToList();
					// Narrow modules to just the selected tests' own, not the full touched set.
					ModulesToRun = Report.TestsToRun.SelectMany(T => T.Modules).Distinct(StringComparer.OrdinalIgnoreCase).OrderBy(M => M, StringComparer.OrdinalIgnoreCase).ToList();
					Logger.LogInformation("Narrowing to {Count} test(s): {Tests}", TestsToRun.Count, string.Join(", ", TestsToRun));
					Logger.LogInformation("Narrowed module scope to {Count} module(s): {Modules}", ModulesToRun.Count, string.Join(", ", ModulesToRun));
				}
			}

			// The narrowed set comes from the index's own module attribution, not from the filter above.
			ModulesToRun = KeepModulesCoverageTargetBuilds(ModulesToRun, CoveredModules, CoverageTarget);

			if (ModulesToRun.Count == 0)
			{
				Logger.LogInformation("Module selection narrowed to zero modules; nothing to run.");
				return ExitCode.Success;
			}

			return RunDynamicTargetTest(RunTarget, ModulesToRun, TestsToRun, BuildTimeoutMinutes, TestTimeoutMinutes)
				? ExitCode.Success
				: ExitCode.Error_Unknown;
		}

		/// <summary>
		/// Drops modules absent from the lcov - see the class doc. Returns the kept ones, logging what went.
		/// </summary>
		private List<string> KeepModulesCoverageTargetBuilds(List<string> Modules, HashSet<string> CoveredModules, string CoverageTarget)
		{
			List<string> Kept = new List<string>();
			List<string> Dropped = new List<string>();
			foreach (string Module in Modules)
			{
				if (CoveredModules.Contains(Module))
				{
					Kept.Add(Module);
				}
				else
				{
					Dropped.Add(Module);
				}
			}

			if (Dropped.Count > 0)
			{
				Logger.LogInformation("Skipping {Count} touched module(s) that '{CoverageTarget}' doesn't build, so its test binary can't run them either: {Modules}",
					Dropped.Count, CoverageTarget, string.Join(", ", Dropped));
			}
			return Kept;
		}

		/// <summary>
		/// Runs SelectCoverageModules' CL-diff -&gt; coverage-check -&gt; selection pipeline in-process. CoveredModules
		/// comes back with every module the lcov has a file for (what -CoverageTarget compiled).
		/// </summary>
		private ModuleSelectionReport SelectModulesToRun(int ChangelistNumber, string LcovPath, string ModuleCoverageIndexPath, string NameResolutionTarget, string ConfigurationArg,
			out HashSet<string> CoveredModules)
		{
			CoveredModules = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

			if (!File.Exists(LcovPath))
			{
				Logger.LogError("Lcov file not found: {LcovPath}", LcovPath);
				return null;
			}

			LcovData Coverage;
			try
			{
				Coverage = LcovData.Load(LcovPath);
			}
			catch (Exception Ex) when (Ex is IOException || Ex is JsonException)
			{
				Logger.LogError("Could not read lcov file {LcovPath}: {Message}", LcovPath, Ex.Message);
				return null;
			}
			int? CoverageChangelist = LcovMetadata.ReadCoverageChangelist(LcovPath);
			CoveredModules = ModulePathUtils.ExtractModuleNames(Coverage.AllFiles.Select(Entry => Entry.Key));

			ModuleCoverageIndexData Index = null;
			if (File.Exists(ModuleCoverageIndexPath))
			{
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
				Logger.LogWarning("Module coverage index not found at {ModuleCoverageIndexPath}; only owning modules will be selected.", ModuleCoverageIndexPath);
			}

			List<ChangedFile> ChangedFiles = ChangelistDiffReader.GetChangedFiles(ChangelistNumber, SelectCoverageModules.SourceExtensions, Logger);
			if (ChangedFiles.Count == 0)
			{
				Logger.LogInformation("No C++ source files with line changes found in CL {CL}.", ChangelistNumber);
				return new ModuleSelectionReport();
			}

			CoverageCheckReport CheckReport;
			// Always Win64 - hardcoded by DynamicTarget expansion (see class doc).
			using (ClangNameResolutionContext NameResolution = ClangNameResolutionContext.BuildFromParams(NameResolutionTarget, "Win64", ConfigurationArg, Logger))
			{
				CheckReport = CoverageChecker.CheckCoverage(ChangedFiles, Coverage, CoverageChangelist, Logger,
					() => NameResolution?.NameResolver, NameResolution != null ? NameResolution.GetCompileArgs : null,
					() => NameResolution?.CompileDatabaseDirectory);
			}

			if (ModuleCoverageCache.IsAvailable(Logger))
			{
				CoverageChecker.RecordDriftStreaksAsync(CheckReport, ChangelistNumber, Logger).GetAwaiter().GetResult();
			}

			return SelectCoverageModules.BuildSelectionReport(ChangedFiles, CheckReport, Index);
		}

		/// <summary>
		/// Runs LowLevelTests.xml's "Run Low Level Tests" BuildGraph target scoped to Target's dynamic test
		/// node, as a nested AutomationTool child process bounded by a timeout (stdout/stderr to a log file).
		/// No -CodeCoverage, so builds/runs the plain uninstrumented test binary.
		///
		/// TestsToRun, if non-empty, passes through as -set:TestArgs="-testnames=...", which LowLevelTests.xml
		/// splices into the nested RunLowLevelTests command line - crossing two nested command-line boundaries,
		/// hence the doubled escaping below.
		/// </summary>
		private bool RunDynamicTargetTest(string Target, List<string> ModulesToRun, List<string> TestsToRun, int BuildTimeoutMinutes, int TestTimeoutMinutes)
		{
			string SingleNode = $"Dynamic Tests - {Target} Tests Win64";
			string ScriptPath = Path.Combine(Unreal.EngineDirectory.FullName, "Build", "LowLevelTests.xml");
			string SelectModulesArg = string.Join(",", ModulesToRun);

			// Same -SingleNode style as the existing SubmitTool.ini validators, but with -set:DynamicTarget/
			// -set:SelectModules instead of a fixed -set:Run<X>Tests=true.
			string Args = $"-Script=\"{ScriptPath}\" -Target=\"Run Low Level Tests\" -set:DynamicTarget={Target} " +
				$"-set:SelectModules={SelectModulesArg} -SingleNode=\"{SingleNode}\" -NoCompile -NoAutoSDK";

			if (TestsToRun != null && TestsToRun.Count > 0)
			{
				string TestNamesArg = string.Join(" ", TestsToRun.Select(T => $"-testnames=\\\"{T}\\\""));
				Args += $" -set:TestArgs=\"{TestNamesArg}\"";
			}

			string Identifier = $"RunSelectedCoverageTests-{Target}";
			string DirOnlyName = Identifier;
			string LogSubdir = CommandUtils.CombinePaths(CommandUtils.CmdEnv.LogFolder, DirOnlyName, "");
			for (int Attempt = 1; CommandUtils.FindFiles(DirOnlyName + "*", false, CommandUtils.CmdEnv.LogFolder).Length != 0; Attempt++)
			{
				DirOnlyName = $"{Identifier}_{Attempt + 1}";
				LogSubdir = CommandUtils.CombinePaths(CommandUtils.CmdEnv.LogFolder, DirOnlyName, "");
			}
			CommandUtils.CreateDirectory(LogSubdir);

			// Tell the nested BuildGraph process not to wait on this process's single-instance mutex (same env
			// vars as GenerateFullCoverage.RunLowLevelTestsWithTimeout).
			Dictionary<string, string> EnvironmentVars = new Dictionary<string, string>
			{
				{ AutomationTool.EnvVarNames.LogFolder, LogSubdir },
				{ AutomationTool.EnvVarNames.FinalLogFolder, CommandUtils.CombinePaths(CommandUtils.CmdEnv.FinalLogFolder, DirOnlyName) },
				{ AutomationTool.EnvVarNames.DisableStartupMutex, "1" },
				{ AutomationTool.EnvVarNames.IsChildInstance, "1" },
			};
			if (!CommandUtils.IsBuildMachine)
			{
				EnvironmentVars.Add(AutomationTool.EnvVarNames.LocalRoot, "");
			}

			string LogFilePath = Path.Combine(LogSubdir, "RunSelectedCoverageTests-Console.txt");
			string CommandLine = $"\"{CommandUtils.CmdEnv.AutomationToolDll}\" {(CommandUtils.LoreEnabled ? CommandUtils.VcsArg : "-nop4")} -NoCompile BuildGraph {Args}";

			// Both compile and run happen inside this one nested invocation, so bound it by their sum.
			int TimeoutMinutes = BuildTimeoutMinutes + TestTimeoutMinutes;

			TimeoutProcessRunner.RunResult Result = TimeoutProcessRunner.Run(
				Unreal.DotnetPath.FullName, CommandLine, LogFilePath, TimeoutMinutes, $"Run '{SingleNode}'", Logger, EnvironmentVars);

			if (!Result.Succeeded)
			{
				Logger.LogError("'{SingleNode}' failed (exit code {ExitCode}{TimedOutSuffix}). See log: {LogFilePath}",
					SingleNode, Result.ExitCode, Result.TimedOut ? ", timed out" : "", LogFilePath);
			}
			return Result.Succeeded;
		}

		/// <summary>Strips a trailing "Tests" suffix; returns the input unchanged if it has none.</summary>
		private static string StripTestsSuffix(string Name)
		{
			const string Suffix = "Tests";
			return Name.EndsWith(Suffix, StringComparison.Ordinal) ? Name.Substring(0, Name.Length - Suffix.Length) : Name;
		}
	}
}
