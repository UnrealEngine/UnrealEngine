// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using AutomationTool;
using EpicGames.Core;
using LowLevelTests.Coverage.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool;

namespace LowLevelTests.Coverage.Commands
{
	/// <summary>
	/// Generates a "complete" lcov coverage report for a Low Level Test target by building and running it
	/// once per module instead of once with every module linked in.
	///
	/// Usage:
	///   RunUAT GenerateFullCoverage -TargetNameFinal=&lt;built-binary-name&gt; [-Implicit]
	///     -Platform=Win64 -Configuration=Development -BinaryRelativePath=&lt;path&gt; [-MethodOnly]
	///     [-BuildTimeoutMinutes=&lt;default 30&gt;] [-TestTimeoutMinutes=&lt;default 20&gt;] [-ToolTimeoutMinutes=&lt;default 15&gt;]
	///     [-ArchiveToP4] [-Submit]
	///
	/// -TargetNameFinal is the built binary name (e.g. MassTests, UnrealEditorTests); the UBT target
	/// (TargetName) strips a trailing "Tests" for -Implicit targets, else is the same name.
	///
	/// Per module: rebuild with -SelectModules -CodeCoverage, run, archive exe/.profraw/.pdb, generate that
	/// module's own coverage.lcov, fold into module-coverage-index.json. Per-module lcovs merge at the record
	/// level (MergePerModuleLcovs), not via multi-object llvm-cov: each -SelectModules rebuild has its own
	/// file table, so merging profdata directly would misattribute always-linked code (e.g. Core).
	///
	/// A module that fails to build/run/produce a .profraw falls back to its last cached build
	/// (ModuleCoverageCache, kept outside P4 which doesn't delta-compress churning binaries well). The same
	/// cache stores the final merged coverage.lcov as a Horde artifact; use FetchCoverageLcov to fetch it.
	///
	/// -ArchiveToP4 additionally overwrites the checked-in coverage.lcov under
	/// Engine/Restricted/NotForLicensees/Build/LowLevelTests/CodeCoverage/&lt;TargetNameFinal&gt;/ (see
	/// PersistLcovToPerforce). Off by default; submits only if -Submit is also passed.
	/// </summary>
	[RequireP4]
	public class GenerateFullCoverage : BuildCommand
	{
		public override ExitCode Execute()
		{
			string TargetNameFinal = ParseParamValue("TargetNameFinal", null);
			bool Implicit = ParseParam("Implicit");
			string PlatformArg = ParseParamValue("Platform", null);
			string ConfigurationArg = ParseParamValue("Configuration", "Development");
			string BinaryRelativePath = ParseParamValue("BinaryRelativePath", null);
			bool MethodOnly = ParseParam("MethodOnly");
			int BuildTimeoutMinutes = ParseParamInt("BuildTimeoutMinutes", TimeoutProcessRunner.DefaultBuildTimeoutMinutes);
			int TestTimeoutMinutes = ParseParamInt("TestTimeoutMinutes", TimeoutProcessRunner.DefaultTestTimeoutMinutes);
			int ToolTimeoutMinutes = ParseParamInt("ToolTimeoutMinutes", TimeoutProcessRunner.DefaultToolTimeoutMinutes);
			bool ArchiveToP4 = ParseParam("ArchiveToP4");
			bool Submit = ParseParam("Submit");

			if (string.IsNullOrEmpty(TargetNameFinal))
			{
				Logger.LogError("No final target name specified. Use -TargetNameFinal=<built-binary-name>.");
				return ExitCode.Error_Arguments;
			}

			// Implicit targets build "<TargetName>Tests"; explicit targets build under their own name.
			string TargetName = Implicit ? StripTestsSuffix(TargetNameFinal) : TargetNameFinal;
			if (Implicit && TargetName == TargetNameFinal)
			{
				Logger.LogError("-Implicit was passed but '{TargetNameFinal}' doesn't end in \"Tests\".", TargetNameFinal);
				return ExitCode.Error_Arguments;
			}
			if (string.IsNullOrEmpty(PlatformArg))
			{
				Logger.LogError("No platform specified. Use -Platform=<platform>.");
				return ExitCode.Error_Arguments;
			}
			if (string.IsNullOrEmpty(BinaryRelativePath))
			{
				Logger.LogError("No binary relative path specified. Use -BinaryRelativePath=<path>.");
				return ExitCode.Error_Arguments;
			}
			if (BuildTimeoutMinutes <= 0)
			{
				Logger.LogError("-BuildTimeoutMinutes must be a positive integer.");
				return ExitCode.Error_Arguments;
			}
			if (TestTimeoutMinutes <= 0)
			{
				Logger.LogError("-TestTimeoutMinutes must be a positive integer.");
				return ExitCode.Error_Arguments;
			}
			if (ToolTimeoutMinutes <= 0)
			{
				Logger.LogError("-ToolTimeoutMinutes must be a positive integer.");
				return ExitCode.Error_Arguments;
			}

			UnrealTargetPlatform Platform = UnrealTargetPlatform.Parse(PlatformArg);
			UnrealTargetConfiguration Configuration = (UnrealTargetConfiguration)Enum.Parse(typeof(UnrealTargetConfiguration), ConfigurationArg, ignoreCase: true);

			string TestBuildDir = Path.Combine(Unreal.RootDirectory.FullName, BinaryRelativePath, Platform.ToString(), TargetNameFinal);
			string CoverageDir = Path.Combine(TestBuildDir, "CodeCoverage");
			string ExecutablePath = Path.Combine(TestBuildDir, TargetNameFinal + ".exe");
			string PerModuleDir = Path.Combine(Unreal.RootDirectory.FullName, BinaryRelativePath, Platform.ToString(), TargetNameFinal + "_CoveragePerModule");

			// try/finally so the archive/submit step below runs even if every module failed.
			try
			{
				CleanPreviousRunArtifacts(TestBuildDir, CoverageDir, PerModuleDir);

				if (!BuildTarget(TargetName, Platform, Configuration, BuildImplicitArgs(Implicit), BuildTimeoutMinutes))
				{
					return ExitCode.Error_Unknown;
				}

				string[] Modules = ListModules(ExecutablePath, BuildTimeoutMinutes);
				if (Modules.Length == 0)
				{
					Logger.LogError("No modules found for {TargetName} at {ExecutablePath} - the test binary may not have built or contain any Tests/ modules.", TargetName, ExecutablePath);
					return ExitCode.Error_Unknown;
				}
				Logger.LogInformation("Found {Count} module(s): {Modules}", Modules.Length, string.Join(", ", Modules));

				// Fail fast: check the LLVM tools the merge needs before paying for expensive per-module rebuilds.
				List<string> MissingTools = CoverageMerger.FindMissingRequiredTools(MethodOnly);
				if (MissingTools.Count > 0)
				{
					Logger.LogError("Required LLVM tool(s) not found: {MissingTools}. Aborting before building any modules.", string.Join(", ", MissingTools));
					return ExitCode.Error_SDKNotFound;
				}

				bool CacheAvailable = ModuleCoverageCache.IsAvailable(Logger);
				int CurrentCL = CommandUtils.P4Enabled ? CommandUtils.P4Env.Changelist : 0;

				// Functions (per file) each module's run actually executed, incl. other modules' files
				// exercised indirectly. Written to module-coverage-index.json after the loop.
				Dictionary<string, Dictionary<string, SortedSet<string>>> FileToModules = new Dictionary<string, Dictionary<string, SortedSet<string>>>(StringComparer.OrdinalIgnoreCase);

				// Same shape as FileToModules, but which test(s) covered each function. Method-only coverage
				// only; stays empty (and omitted from the index) for full-coverage runs.
				Dictionary<string, Dictionary<string, SortedSet<string>>> FileToTests = new Dictionary<string, Dictionary<string, SortedSet<string>>>(StringComparer.OrdinalIgnoreCase);

				// Test name -> module(s) that ran it, for SelectCoverageModules to attribute testsToRun entries.
				// Same method-only caveat.
				Dictionary<string, SortedSet<string>> TestToModules = new Dictionary<string, SortedSet<string>>(StringComparer.Ordinal);

				for (int ModuleIndex = 0; ModuleIndex < Modules.Length; ModuleIndex++)
				{
					string Module = Modules[ModuleIndex];
					Logger.LogInformation("--- [{Current}/{Total}] Building and running coverage for module '{Module}' ---", ModuleIndex + 1, Modules.Length, Module);

					string ModuleArchiveDir = Path.Combine(PerModuleDir, Module);
					Directory.CreateDirectory(ModuleArchiveDir);

					bool ModuleSucceeded = TryBuildAndRunModuleCoverage(Module, ModuleArchiveDir, TestBuildDir, ExecutablePath,
						TargetName, TargetNameFinal, Platform, Configuration, Implicit, MethodOnly, BuildTimeoutMinutes, TestTimeoutMinutes, BinaryRelativePath);

					if (ModuleSucceeded)
					{
						if (CacheAvailable && CurrentCL > 0)
						{
							ModuleCoverageCache.StoreModuleDataAsync(Module, ModuleArchiveDir, CurrentCL, Logger).GetAwaiter().GetResult();
						}
					}
					else if (CacheAvailable)
					{
						Logger.LogWarning("Module '{Module}' failed this run; attempting to fall back to its last cached coverage data...", Module);

						// Clear this run's partial output so it can't mix into the fallback fetch.
						Directory.Delete(ModuleArchiveDir, recursive: true);
						Directory.CreateDirectory(ModuleArchiveDir);

						bool FetchedFallback = ModuleCoverageCache.TryFetchModuleDataAsync(Module, ModuleArchiveDir, Logger).GetAwaiter().GetResult();
						if (!FetchedFallback)
						{
							Logger.LogWarning("No usable cached coverage data available for module '{Module}'; it will be excluded from this run's merge.", Module);
						}
					}

					// Generate this module's lcov and fold into the index, from whatever's in ModuleArchiveDir
					// (freshly built or fetched from cache).
					GenerateModuleLcovAndUpdateIndex(Module, ModuleArchiveDir, TargetName, TargetNameFinal, Platform, Configuration, MethodOnly, ToolTimeoutMinutes, FileToModules, FileToTests, TestToModules);

					if (CacheAvailable && CurrentCL > 0)
					{
						ModuleCoverageCache.RecordModuleStateAsync(Module, ModuleSucceeded, CurrentCL, Logger).GetAwaiter().GetResult();
					}
				}

				string ModuleCoverageIndexPath = Path.Combine(CoverageDir, ModuleCoverageIndex.FileName);
				ModuleCoverageIndex.WriteTo(ModuleCoverageIndexPath, FileToModules, FileToTests, TestToModules, CurrentCL > 0 ? CurrentCL : (int?)null);
				Logger.LogInformation("Wrote module coverage index ({FileCount} file(s), {TestFileCount} with per-test attribution) to {ModuleCoverageIndexPath}",
					FileToModules.Count, FileToTests.Count, ModuleCoverageIndexPath);

				List<string> ModuleLcovPaths = new List<string>();
				foreach (string Module in Modules)
				{
					string ModuleLcovPath = Path.Combine(PerModuleDir, Module, "coverage.lcov");
					if (File.Exists(ModuleLcovPath))
					{
						ModuleLcovPaths.Add(ModuleLcovPath);
					}
				}

				if (ModuleLcovPaths.Count == 0)
				{
					Logger.LogError("No module produced usable coverage data; nothing to merge.");
					return ExitCode.Error_Unknown;
				}

				Logger.LogInformation("Merging coverage from {Count}/{Total} module(s) into a final lcov report...", ModuleLcovPaths.Count, Modules.Length);
				bool Succeeded = MergePerModuleLcovs(ModuleLcovPaths, Path.Combine(CoverageDir, "coverage.lcov"));

				if (Succeeded && CacheAvailable && CurrentCL > 0)
				{
					ModuleCoverageCache.StoreLcovArtifactAsync(TargetNameFinal, CoverageDir, CurrentCL, Logger).GetAwaiter().GetResult();
				}

				return Succeeded ? ExitCode.Success : ExitCode.Error_Unknown;
			}
			finally
			{
				if (ArchiveToP4)
				{
					PersistLcovToPerforce(CoverageDir, TargetNameFinal, Submit);
				}
			}
		}

		/// <summary>
		/// Archives this run's coverage.lcov (and module-coverage-index.json, if produced) to its checked-in
		/// nightly location, overwriting rather than merging - merging can't tell "deleted" from "untouched
		/// this run" and would report stale coverage forever. Submits only if -Submit is passed.
		/// </summary>
		private void PersistLcovToPerforce(string CoverageDir, string TargetNameFinal, bool Submit)
		{
			string LocalLcovPath = Path.Combine(CoverageDir, "coverage.lcov");
			if (!File.Exists(LocalLcovPath))
			{
				Logger.LogInformation("No coverage.lcov was produced this run; nothing to archive to Perforce.");
				return;
			}

			if (!CommandUtils.P4Enabled)
			{
				Logger.LogInformation("P4 is not enabled; leaving the newly generated lcov at {LocalLcovPath} without archiving it.", LocalLcovPath);
				return;
			}

			try
			{
				// Lives under Restricted/NotForLicensees since nightly coverage can exercise those-only modules.
				string ArchiveDir = Path.Combine(Unreal.RootDirectory.FullName, "Engine", "Restricted", "NotForLicensees", "Build", "LowLevelTests", "CodeCoverage", TargetNameFinal);
				string ArchiveLcovPath = Path.Combine(ArchiveDir, "coverage.lcov");
				string ArchiveMetaPath = ArchiveLcovPath + LcovMetadata.MetaFileSuffix;
				string DepotLcovPath = $"{CommandUtils.P4Env.Branch}/Engine/Restricted/NotForLicensees/Build/LowLevelTests/CodeCoverage/{TargetNameFinal}/coverage.lcov";

				string LocalIndexPath = Path.Combine(CoverageDir, ModuleCoverageIndex.FileName);
				string ArchiveIndexPath = Path.Combine(ArchiveDir, ModuleCoverageIndex.FileName);
				string DepotIndexPath = $"{CommandUtils.P4Env.Branch}/Engine/Restricted/NotForLicensees/Build/LowLevelTests/CodeCoverage/{TargetNameFinal}/{ModuleCoverageIndex.FileName}";
				bool HasIndex = File.Exists(LocalIndexPath);

				Directory.CreateDirectory(ArchiveDir);

				bool ExistsInDepot = CommandUtils.P4.FileExistsInDepot(DepotLcovPath, AllowSpew: false);
				if (ExistsInDepot)
				{
					Logger.LogInformation("Syncing existing archived coverage from {DepotLcovPath} (about to be overwritten, not merged)...", DepotLcovPath);
					CommandUtils.P4.Sync($"-f \"{DepotLcovPath}\"", AllowSpew: false);
				}
				bool IndexExistsInDepot = HasIndex && CommandUtils.P4.FileExistsInDepot(DepotIndexPath, AllowSpew: false);
				if (IndexExistsInDepot)
				{
					CommandUtils.P4.Sync($"-f \"{DepotIndexPath}\"", AllowSpew: false);
				}

				File.Copy(LocalLcovPath, ArchiveLcovPath, overwrite: true);
				CoverageMerger.WriteLcovMetadata(ArchiveLcovPath);
				if (HasIndex)
				{
					File.Copy(LocalIndexPath, ArchiveIndexPath, overwrite: true);
				}

				int CL = CommandUtils.P4.CreateChange(CommandUtils.P4Env.Client,
					$"[AUTO-GENERATED] Nightly code coverage for {TargetNameFinal}\n#nocheckin verify before resubmitting if this lands outside a build machine\n#rb none\n#tests none");
				try
				{
					// Edit what's already in the depot, Add what's new - lcov and index can independently be new.
					List<string> ToEdit = new List<string>();
					List<string> ToAdd = new List<string>();
					(ExistsInDepot ? ToEdit : ToAdd).Add($"\"{ArchiveLcovPath}\"");
					(ExistsInDepot ? ToEdit : ToAdd).Add($"\"{ArchiveMetaPath}\"");
					if (HasIndex)
					{
						(IndexExistsInDepot ? ToEdit : ToAdd).Add($"\"{ArchiveIndexPath}\"");
					}

					if (ToEdit.Count > 0)
					{
						CommandUtils.P4.Edit(CL, string.Join(" ", ToEdit));
					}
					if (ToAdd.Count > 0)
					{
						CommandUtils.P4.Add(CL, string.Join(" ", ToAdd));
					}

					if (Submit)
					{
						CommandUtils.P4.Submit(CL, Force: true, RevertIfFail: true);
						Logger.LogInformation("Submitted coverage archive for {TargetNameFinal} to {DepotLcovPath}.", TargetNameFinal, DepotLcovPath);
					}
					else
					{
						Logger.LogInformation("-Submit not passed; leaving the coverage archive open for edit in CL {CL} at {ArchiveLcovPath} instead of submitting.", CL, ArchiveLcovPath);
					}
				}
				catch
				{
					// Don't leave a half-open changelist behind for the next run to trip over.
					CommandUtils.P4.RevertAll(CL);
					CommandUtils.P4.DeleteChange(CL, RevertFiles: false);
					throw;
				}
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not archive coverage to Perforce: {Message}", Ex.ToString());
			}
		}

		/// <summary>Clears artifacts left behind by a previous run.</summary>
		private void CleanPreviousRunArtifacts(string TestBuildDir, string CoverageDir, string PerModuleDir)
		{
			if (Directory.Exists(PerModuleDir))
			{
				Directory.Delete(PerModuleDir, recursive: true);
			}

			if (Directory.Exists(TestBuildDir))
			{
				foreach (string StaleProfRaw in Directory.GetFiles(TestBuildDir, "*.profraw"))
				{
					File.Delete(StaleProfRaw);
				}
			}

			if (Directory.Exists(CoverageDir))
			{
				Directory.Delete(CoverageDir, recursive: true);
			}
			Directory.CreateDirectory(CoverageDir);
		}

		private static string BuildImplicitArgs(bool Implicit)
		{
			return Implicit ? "-Mode=Test -Implicit" : "-Mode=Test";
		}

		/// <summary>Strips a trailing "Tests" suffix; returns the input unchanged if it has none.</summary>
		private static string StripTestsSuffix(string Name)
		{
			const string Suffix = "Tests";
			return Name.EndsWith(Suffix, StringComparison.Ordinal) ? Name.Substring(0, Name.Length - Suffix.Length) : Name;
		}

		/// <summary>Prefixes an archived filename so it can never match UBT CleanMode's build-product name check.</summary>
		private static string ArchivedFileName(string OriginalFileName) => "_" + OriginalFileName;

		/// <summary>
		/// Builds TargetName via a child UBT process, bounded by TimeoutMinutes; stdout/stderr goes to a log
		/// file under CmdEnv.LogFolder. Module, if given, names the -SelectModules scope in the operation/log
		/// name so a per-module failure is identifiable without inspecting AdditionalArgs.
		/// </summary>
		private bool BuildTarget(string TargetName, UnrealTargetPlatform Platform, UnrealTargetConfiguration Configuration, string AdditionalArgs, int TimeoutMinutes, string Module = null)
		{
			string ModuleSuffix = Module != null ? $"-{Module}" : "";
			string LogFilePath = Path.Combine(CommandUtils.CmdEnv.LogFolder, $"UBT-{TargetName}{ModuleSuffix}-{Guid.NewGuid():N}.txt");
			string CommandLine = $"\"{UnrealBuild.UnrealBuildToolDll}\" {TargetName} {Platform} {Configuration} {AdditionalArgs}";
			string OperationName = Module != null ? $"Build '{TargetName}' (module '{Module}')" : $"Build '{TargetName}'";

			TimeoutProcessRunner.RunResult Result = TimeoutProcessRunner.Run(
				Unreal.DotnetPath.FullName, CommandLine, LogFilePath, TimeoutMinutes, OperationName, Logger);

			if (!Result.Succeeded)
			{
				if (Module != null)
				{
					Logger.LogWarning("Build failed for {TargetName} (module '{Module}') (exit code {ExitCode}{TimedOutSuffix}). See log: {LogFilePath}",
						TargetName, Module, Result.ExitCode, Result.TimedOut ? ", timed out" : "", LogFilePath);
				}
				else
				{
					Logger.LogWarning("Build failed for {TargetName} (exit code {ExitCode}{TimedOutSuffix}). See log: {LogFilePath}",
						TargetName, Result.ExitCode, Result.TimedOut ? ", timed out" : "", LogFilePath);
				}
			}
			return Result.Succeeded;
		}

		/// <summary>
		/// Runs RunLowLevelTests as a child UAT process, bounded by TimeoutMinutes; stdout/stderr goes to a log
		/// file under its own LogSubdir. Module, if given, names the operation/subdir. PerTestCoverageSidecarPath,
		/// if given, is passed via PerTestCoverageSidecar.EnvVarName so FEventListener::WriteCoverageSidecar
		/// knows where to write.
		/// </summary>
		private bool RunLowLevelTestsWithTimeout(string RunArgs, int TimeoutMinutes, out bool TimedOut, string Module = null, string PerTestCoverageSidecarPath = null)
		{
			string Identifier = Module != null ? $"RunLowLevelTests-{Module}" : "RunLowLevelTests";
			string CommandLine = $"-nop4 -NoCompile RunLowLevelTests {RunArgs}";

			string DirOnlyName = Identifier;
			string LogSubdir = CommandUtils.CombinePaths(CommandUtils.CmdEnv.LogFolder, DirOnlyName, "");
			for (int Attempt = 1; ; Attempt++)
			{
				if (CommandUtils.FindFiles(DirOnlyName + "*", false, CommandUtils.CmdEnv.LogFolder).Length == 0)
				{
					break;
				}
				DirOnlyName = $"{Identifier}_{Attempt + 1}";
				LogSubdir = CommandUtils.CombinePaths(CommandUtils.CmdEnv.LogFolder, DirOnlyName, "");
			}
			CommandUtils.CreateDirectory(LogSubdir);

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
			if (!string.IsNullOrEmpty(PerTestCoverageSidecarPath))
			{
				EnvironmentVars.Add(PerTestCoverageSidecar.EnvVarName, PerTestCoverageSidecarPath);
			}

			string OperationName = Module != null ? $"Test run (module '{Module}')" : "Test run";
			string LogFilePath = CommandUtils.CombinePaths(LogSubdir, "RunLowLevelTests-Console.txt");
			TimeoutProcessRunner.RunResult Result = TimeoutProcessRunner.Run(
				Unreal.DotnetPath.FullName, $"\"{CommandUtils.CmdEnv.AutomationToolDll}\" {CommandLine}",
				LogFilePath, TimeoutMinutes, OperationName, Logger, EnvironmentVars);

			TimedOut = Result.TimedOut;
			return Result.Succeeded;
		}

		/// <summary>
		/// Builds and runs one module's coverage pass, archiving its exe/.profraw[/.pdb] into ModuleArchiveDir.
		/// Returns false (logged) on any build/run/artifact failure; caller decides whether to fall back to cache.
		/// </summary>
		private bool TryBuildAndRunModuleCoverage(string Module, string ModuleArchiveDir, string TestBuildDir, string ExecutablePath,
			string TargetName, string TargetNameFinal, UnrealTargetPlatform Platform, UnrealTargetConfiguration Configuration,
			bool Implicit, bool MethodOnly, int BuildTimeoutMinutes, int TestTimeoutMinutes, string BinaryRelativePath)
		{
			foreach (string StaleProfRaw in Directory.GetFiles(TestBuildDir, "*.profraw"))
			{
				File.Delete(StaleProfRaw);
			}

			string ModuleCompileArgs = BuildImplicitArgs(Implicit) + $" -SelectModules={Module} -Compiler=Clang -CodeCoverage -UBA -AllCores";
			if (MethodOnly)
			{
				ModuleCompileArgs += " -CodeCoverageMethodOnly";
			}
			if (!BuildTarget(TargetName, Platform, Configuration, ModuleCompileArgs, BuildTimeoutMinutes, Module))
			{
				return false;
			}

			// Only method-only builds can resolve NameRef hashes back to source.
			string PerTestCoverageSidecarPath = MethodOnly ? Path.Combine(ModuleArchiveDir, "per-test-coverage.jsonl") : null;

			string RunArgs = $"-test=LowLevelTests -testapp={TargetNameFinal} -platform={Platform} -configuration={Configuration} " +
				$"-build=\"{BinaryRelativePath}/{Platform}/{TargetNameFinal}\" -tags=\"\" -CodeCoverage -CoverageReportType=none -VeryVerbose";
			bool RunSucceeded = RunLowLevelTestsWithTimeout(RunArgs, TestTimeoutMinutes, out bool TimedOut, Module, PerTestCoverageSidecarPath);
			if (TimedOut)
			{
				// A hung/killed run's data is unreliable - fall back to cache like any other failure.
				Logger.LogWarning("Test run for module '{Module}' exceeded the {Minutes}-minute timeout; treating as failed.", Module, TestTimeoutMinutes);
				return false;
			}
			if (!RunSucceeded)
			{
				Logger.LogWarning("Test run failed for module '{Module}'.", Module);
				return false;
			}

			string[] ProfRawFiles = Directory.GetFiles(TestBuildDir, "*.profraw");
			if (ProfRawFiles.Length == 0)
			{
				Logger.LogWarning("No .profraw produced for module '{Module}'.", Module);
				return false;
			}

			if (!File.Exists(ExecutablePath))
			{
				Logger.LogWarning("Executable not found after building module '{Module}' at {ExecutablePath}.", Module, ExecutablePath);
				return false;
			}

			string ArchivedExecutableName = ArchivedFileName(TargetNameFinal + ".exe");
			File.Copy(ExecutablePath, Path.Combine(ModuleArchiveDir, ArchivedExecutableName), overwrite: true);
			foreach (string ProfRawFile in ProfRawFiles)
			{
				File.Copy(ProfRawFile, Path.Combine(ModuleArchiveDir, ArchivedFileName(Path.GetFileName(ProfRawFile))), overwrite: true);
			}

			if (MethodOnly)
			{
				string PdbPath = Path.ChangeExtension(ExecutablePath, ".pdb");
				if (File.Exists(PdbPath))
				{
					string ArchivedPdbName = ArchivedFileName(TargetNameFinal + ".pdb");
					File.Copy(PdbPath, Path.Combine(ModuleArchiveDir, ArchivedPdbName), overwrite: true);
				}
				else
				{
					Logger.LogWarning("No .pdb produced for module '{Module}' at {PdbPath}; its functions will be missing from the method-only report.", Module, PdbPath);
				}
			}

			return true;
		}

		/// <summary>
		/// Generates this module's lcov (from ModuleArchiveDir) and folds covered functions into FileToModules,
		/// plus per-test attribution from the per-test sidecar if present (method-only builds). Best-effort: a
		/// module with missing/failed data is left out of the index without failing the run.
		/// </summary>
		private void GenerateModuleLcovAndUpdateIndex(string Module, string ModuleArchiveDir, string TargetName, string TargetNameFinal,
			UnrealTargetPlatform Platform, UnrealTargetConfiguration Configuration,
			bool MethodOnly, int ToolTimeoutMinutes, Dictionary<string, Dictionary<string, SortedSet<string>>> FileToModules,
			Dictionary<string, Dictionary<string, SortedSet<string>>> FileToFunctionTests,
			Dictionary<string, SortedSet<string>> TestToModules)
		{
			string ModuleExecutable = Path.Combine(ModuleArchiveDir, ArchivedFileName(TargetNameFinal + ".exe"));
			if (!File.Exists(ModuleExecutable) || Directory.GetFiles(ModuleArchiveDir, "*.profraw").Length == 0)
			{
				Logger.LogInformation("No usable coverage data for module '{Module}'; excluding it from the module coverage index.", Module);
				return;
			}

			// Read the receipt of the actually-built target (TargetNameFinal), not the UBT command-line TargetName.
			VersionNumber ExpectedCompilerVersion = CoverageMerger.FindBuiltCompilerVersion(TargetNameFinal, Platform, Configuration);

			List<CoverageMerger.BuildInput> ModuleBuilds = new List<CoverageMerger.BuildInput> { new CoverageMerger.BuildInput(ModuleExecutable, ModuleArchiveDir) };
			bool Succeeded = CoverageMerger.MergeAndGenerateReport(ModuleBuilds, ModuleArchiveDir, "lcov", MethodOnly,
				IsBuildMachine: CommandUtils.IsBuildMachine, ToolTimeoutMinutes, out _, Module, ExpectedCompilerVersion);
			if (!Succeeded)
			{
				Logger.LogWarning("Could not generate a per-module lcov for '{Module}'; excluding it from the module coverage index.", Module);
				return;
			}

			string ModuleLcovPath = Path.Combine(ModuleArchiveDir, "coverage.lcov");
			string SidecarPath = Path.Combine(ModuleArchiveDir, "per-test-coverage.jsonl");
			ModuleCoverageIndex.AddModuleCoverage(Module, ModuleLcovPath, SidecarPath, FileToModules, FileToFunctionTests, TestToModules, Logger);
		}

		/// <summary>
		/// Merges every per-module coverage.lcov into one lcov at OutputLcovPath via LcovData record merge
		/// (see class doc comment for why not llvm-cov). Also writes the .meta.json sidecar.
		/// </summary>
		private bool MergePerModuleLcovs(List<string> ModuleLcovPaths, string OutputLcovPath)
		{
			LcovData Merged = null;
			foreach (string ModuleLcovPath in ModuleLcovPaths)
			{
				LcovData ModuleLcov;
				try
				{
					ModuleLcov = LcovData.Load(ModuleLcovPath);
				}
				catch (Exception Ex)
				{
					Logger.LogWarning("Could not read {ModuleLcovPath}; excluding it from the final merge: {Message}", ModuleLcovPath, Ex.Message);
					continue;
				}

				if (Merged == null)
				{
					Merged = ModuleLcov;
				}
				else
				{
					Merged.MergeFrom(ModuleLcov);
				}
			}

			if (Merged == null)
			{
				Logger.LogError("None of the {Count} per-module lcov(s) could be read; nothing to merge.", ModuleLcovPaths.Count);
				return false;
			}

			Merged.WriteTo(OutputLcovPath);
			CoverageMerger.WriteLcovMetadata(OutputLcovPath);
			return true;
		}

		private string[] ListModules(string ExecutablePath, int TimeoutMinutes)
		{
			if (!File.Exists(ExecutablePath))
			{
				Logger.LogError("Executable not found: {ExecutablePath}", ExecutablePath);
				return Array.Empty<string>();
			}

			string ModulesListFile = Path.Combine(Path.GetTempPath(), Path.GetRandomFileName() + ".txt");
			string LogFilePath = Path.Combine(CommandUtils.CmdEnv.LogFolder, $"ListLowLevelTests-{Guid.NewGuid():N}.txt");
			try
			{
				string CommandLine = $"\"{CommandUtils.CmdEnv.AutomationToolDll}\" -nop4 -NoCompile ListLowLevelTests -Build=\"{ExecutablePath}\" -List=Modules -OutputFile=\"{ModulesListFile}\"";
				TimeoutProcessRunner.RunResult Result = TimeoutProcessRunner.Run(
					Unreal.DotnetPath.FullName, CommandLine, LogFilePath, TimeoutMinutes, "List modules", Logger);

				if (!Result.Succeeded || !File.Exists(ModulesListFile))
				{
					Logger.LogWarning("Could not list modules (exit code {ExitCode}{TimedOutSuffix}). See log: {LogFilePath}",
						Result.ExitCode, Result.TimedOut ? ", timed out" : "", LogFilePath);
					return Array.Empty<string>();
				}

				string Content = File.ReadAllText(ModulesListFile).Trim();
				return string.IsNullOrEmpty(Content) ? Array.Empty<string>() : Content.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not list modules: {Message}", Ex.ToString());
				return Array.Empty<string>();
			}
			finally
			{
				File.Delete(ModulesListFile);
			}
		}
	}
}
