// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using AutomationTool;
using Gauntlet;
using UnrealBuildBase;
using UnrealBuildTool;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>
	/// Merges .profraw data from one or more instrumented test binaries into a single .profdata, then
	/// generates an HTML and/or lcov report from it.
	/// </summary>
	public static class CoverageMerger
	{
		/// <summary>One build's contribution: its test executable and .profraw search dir.</summary>
		public struct BuildInput
		{
			public string ExecutablePath;
			public string ProfRawSearchDir;

			public BuildInput(string InExecutablePath, string InProfRawSearchDir)
			{
				ExecutablePath = InExecutablePath;
				ProfRawSearchDir = InProfRawSearchDir;
			}
		}

		public static string NormalizeReportType(string InCoverageReportType)
		{
			string Normalized = (InCoverageReportType ?? "html").ToLower();
			if (Normalized != "html" && Normalized != "lcov" && Normalized != "both" && Normalized != "none")
			{
				Log.Warning("Invalid CoverageReportType '{0}'. Valid values: html, lcov, both, none. Defaulting to html.", InCoverageReportType);
				Normalized = "html";
			}
			return Normalized;
		}

		/// <summary>
		/// Checks every LLVM tool this run needs is resolvable, so a missing toolchain fails fast before an
		/// expensive build/run loop. Returns names of tools not found.
		/// </summary>
		public static List<string> FindMissingRequiredTools(bool MethodOnly)
		{
			List<string> RequiredTools = new List<string> { "llvm-profdata" };
			RequiredTools.AddRange(MethodOnly
				? new[] { "llvm-pdbutil", "llvm-readobj", "llvm-symbolizer" }
				: new[] { "llvm-cov" });

			return RequiredTools.Where(Tool => string.IsNullOrEmpty(FindLLVMTool(Tool))).ToList();
		}

		/// <summary>Reads the built target's .target receipt for the exact compiler version UBT used. Null if unreadable.</summary>
		public static EpicGames.Core.VersionNumber FindBuiltCompilerVersion(string TargetName, UnrealTargetPlatform Platform, UnrealTargetConfiguration Configuration)
		{
			try
			{
				EpicGames.Core.FileReference ReceiptPath = TargetReceipt.GetDefaultPath(Unreal.EngineDirectory, TargetName, Platform, Configuration, buildArchitectures: null);
				if (!EpicGames.Core.FileReference.Exists(ReceiptPath))
				{
					Log.Info("No target receipt at {0} for {1}; compiler version unknown.", ReceiptPath, TargetName);
					return null;
				}

				EpicGames.Core.VersionNumber CompilerVersion = TargetReceipt.Read(ReceiptPath).CompilerVersion;
				Log.Info("Read compiler version {0} from {1} for {2}.", CompilerVersion, ReceiptPath, TargetName);
				return CompilerVersion;
			}
			catch (Exception Ex)
			{
				Log.Verbose("Could not read target receipt for {0} to determine its compiler version: {1}", TargetName, Ex.ToString());
				return null;
			}
		}

		/// <summary>Merges every build's .profraw into one .profdata, then generates the requested report(s).</summary>
		public static bool MergeAndGenerateReport(IEnumerable<BuildInput> Builds, string CoverageDir, string InCoverageReportType, out string MergedProfDataPath)
		{
			return MergeAndGenerateReport(Builds, CoverageDir, InCoverageReportType, MethodOnly: false, out MergedProfDataPath);
		}

		public static bool MergeAndGenerateReport(IEnumerable<BuildInput> Builds, string CoverageDir, string InCoverageReportType, bool MethodOnly, out string MergedProfDataPath)
		{
			return MergeAndGenerateReport(Builds, CoverageDir, InCoverageReportType, MethodOnly, IsBuildMachine: Environment.GetEnvironmentVariable("IsBuildMachine") == "1", out MergedProfDataPath);
		}

		public static bool MergeAndGenerateReport(IEnumerable<BuildInput> Builds, string CoverageDir, string InCoverageReportType, bool MethodOnly, bool IsBuildMachine, out string MergedProfDataPath)
		{
			return MergeAndGenerateReport(Builds, CoverageDir, InCoverageReportType, MethodOnly, IsBuildMachine, TimeoutProcessRunner.DefaultToolTimeoutMinutes, out MergedProfDataPath);
		}

		/// <summary>Each llvm-* tool call is bounded by ToolTimeoutMinutes; only failed calls keep their log (see <see cref="TimeoutProcessRunner"/>). Module tags failure logs/messages for per-module callers.
		/// ExpectedCompilerVersion pins LLVM tool resolution to the toolchain that built the binaries.</summary>
		public static bool MergeAndGenerateReport(IEnumerable<BuildInput> Builds, string CoverageDir, string InCoverageReportType, bool MethodOnly, bool IsBuildMachine, int ToolTimeoutMinutes, out string MergedProfDataPath, string Module = null, EpicGames.Core.VersionNumber ExpectedCompilerVersion = null)
		{
			MergedProfDataPath = null;
			string CoverageReportType = NormalizeReportType(InCoverageReportType);

			// Under CmdEnv.LogFolder (not CoverageDir) so these land in "Saved automation logs", already picked up as Horde job/step artifacts.
			string ToolLogDir = Path.Combine(CommandUtils.CmdEnv.LogFolder, "CoverageToolLogs");

			try
			{
				Log.Info("Processing code coverage data...");

				BuildInput[] BuildsArray = Builds.ToArray();
				if (BuildsArray.Length == 0)
				{
					Log.Warning("No builds supplied for code coverage processing.");
					return false;
				}

				if (!Directory.Exists(CoverageDir))
				{
					Directory.CreateDirectory(CoverageDir);
				}

				string LLVMProfDataPath = FindLLVMTool("llvm-profdata", ExpectedCompilerVersion);
				if (string.IsNullOrEmpty(LLVMProfDataPath))
				{
					Log.Warning("Could not find llvm-profdata tool. Skipping code coverage processing.");
					return false;
				}

				List<string> ProfRawFiles = new List<string>();
				foreach (BuildInput Build in BuildsArray)
				{
					ProfRawFiles.AddRange(Directory.GetFiles(Build.ProfRawSearchDir, "*.profraw", SearchOption.AllDirectories));
				}

				if (ProfRawFiles.Count == 0)
				{
					Log.Warning("No .profraw files found. Code coverage data may not have been generated.");
					return false;
				}

				Log.Info("Found {0} .profraw file(s) across {1} build(s)", ProfRawFiles.Count, BuildsArray.Length);

				string MergedProfData = Path.Combine(CoverageDir, "merged.profdata");
				if (!MergeProfRawFiles(LLVMProfDataPath, ProfRawFiles.ToArray(), MergedProfData, ToolTimeoutMinutes, ToolLogDir, Module))
				{
					Log.Warning("Failed to merge .profraw files");
					return false;
				}

				MergedProfDataPath = MergedProfData;

				if (CoverageReportType == "none")
				{
					Log.Info("Code coverage profdata merged successfully (no report requested)");
					return true;
				}

				string[] TestExecutables = BuildsArray.Select(Build => Build.ExecutablePath).Distinct().ToArray();
				string[] MissingExecutables = TestExecutables.Where(Exe => !File.Exists(Exe)).ToArray();
				if (MissingExecutables.Length > 0)
				{
					Log.Warning("Test executable(s) not found: {0}", string.Join(", ", MissingExecutables));
					return false;
				}

				bool htmlGenerated = false;
				bool lcovGenerated = false;

				if (MethodOnly)
				{
					if (CoverageReportType == "html")
					{
						Log.Warning("HTML coverage reports are not supported for method-only coverage (no coverage-mapping data to render). Use -ReportType=lcov instead.");
						return false;
					}

					string MethodOnlyLcovPath = Path.Combine(CoverageDir, "coverage.lcov");
					if (GenerateMethodOnlyLcovReport(TestExecutables, MergedProfData, MethodOnlyLcovPath, ToolTimeoutMinutes, ToolLogDir, Module, ExpectedCompilerVersion))
					{
						lcovGenerated = true;
						Log.Info("Method-only lcov coverage report generated at: {0}", MethodOnlyLcovPath);

						WriteLcovMetadata(MethodOnlyLcovPath);
					}
				}
				else
				{
					string LLVMCovPath = FindLLVMTool("llvm-cov", ExpectedCompilerVersion);
					if (string.IsNullOrEmpty(LLVMCovPath))
					{
						Log.Warning("Could not find llvm-cov tool. Skipping code coverage processing.");
						return false;
					}

					if (CoverageReportType == "html" || CoverageReportType == "both")
					{
						string HtmlReportDir = Path.Combine(CoverageDir, "html");
						if (GenerateHTMLCoverageReport(LLVMCovPath, TestExecutables, MergedProfData, HtmlReportDir, ToolTimeoutMinutes, ToolLogDir, Module))
						{
							htmlGenerated = true;

							if (!IsBuildMachine)
							{
								LaunchCoverageReport(HtmlReportDir);
							}
							else
							{
								Log.Info("HTML coverage report available at: {0}", HtmlReportDir);
							}
						}
					}

					if (CoverageReportType == "lcov" || CoverageReportType == "both")
					{
						string LcovReportPath = Path.Combine(CoverageDir, "coverage.lcov");
						if (GenerateLcovCoverageReport(LLVMCovPath, TestExecutables, MergedProfData, LcovReportPath, ToolTimeoutMinutes, ToolLogDir, Module))
						{
							lcovGenerated = true;
							Log.Info("lcov coverage report generated at: {0}", LcovReportPath);

							WriteLcovMetadata(LcovReportPath);
						}
					}
				}

				if (htmlGenerated || lcovGenerated)
				{
					Log.Info("Code coverage processing completed successfully");
					return true;
				}

				Log.Warning("No coverage reports were generated");
				return false;
			}
			catch (Exception Ex)
			{
				Log.Warning("Exception while processing code coverage: {0}", Ex.ToString());
				return false;
			}
		}

		private static string FindLLVMTool(string ToolName, EpicGames.Core.VersionNumber ExpectedCompilerVersion = null)
		{
			string HostPlatformDir = "";
			string ToolExtension = "";

			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64)
			{
				HostPlatformDir = "HostWin64";
				ToolExtension = ".exe";
			}
			else if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux)
			{
				HostPlatformDir = "HostLinux";
				ToolExtension = "";
			}
			else if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac)
			{
				HostPlatformDir = "HostMac";
				ToolExtension = "";
			}

			// Prefer a toolchain matching the compiler version that actually built the binaries.
			if (ExpectedCompilerVersion != null)
			{
				string VersionMatchedTool = FindLLVMToolMatchingVersion(ToolName, ToolExtension, HostPlatformDir, ExpectedCompilerVersion);
				if (!string.IsNullOrEmpty(VersionMatchedTool))
				{
					Log.Info("Found {0} matching the compiler version that built the target ({1}): {2}", ToolName, ExpectedCompilerVersion, VersionMatchedTool);
					return VersionMatchedTool;
				}
				Log.Info("No LLVM toolchain matching compiler version {0} found for {1}; falling back to the best-available toolchain.", ExpectedCompilerVersion, ToolName);
			}

			// Prefer the in-tree EpicClang toolchain that actually built the instrumented binaries.
			string InTreeEpicClangTool = FindInTreeEpicClangTool(ToolName, ToolExtension);
			if (!string.IsNullOrEmpty(InTreeEpicClangTool))
			{
				Log.Verbose("Found {0} in in-tree EpicClang toolchain: {1}", ToolName, InTreeEpicClangTool);
				return InTreeEpicClangTool;
			}

			string[] PossiblePaths = new string[]
			{
				Path.Combine(Globals.UnrealRootDir, "Engine", "Extras", "ThirdPartyNotUE", "SDKs", HostPlatformDir, "EpicClang", "bin", ToolName + ToolExtension),
				Path.Combine(Globals.UnrealRootDir, "Engine", "Extras", "ThirdPartyNotUE", "SDKs", HostPlatformDir, BuildHostPlatform.Current.Platform.ToString(), "EpicClang", "bin", ToolName + ToolExtension),
			};

			foreach (string PossiblePath in PossiblePaths)
			{
				if (File.Exists(PossiblePath))
				{
					Log.Verbose("Found {0} at: {1}", ToolName, PossiblePath);
					return PossiblePath;
				}
			}

			// Fall back to a vendored upstream LLVM release under the AutoSDK mirror (UE_SDKS_ROOT), if synced -
			// covers tools EpicClang doesn't ship (llvm-pdbutil/llvm-readobj/llvm-symbolizer for method-only coverage).
			string AutoSdkTool = FindAutoSdkLLVMTool(ToolName, ToolExtension, HostPlatformDir);
			if (!string.IsNullOrEmpty(AutoSdkTool))
			{
				Log.Verbose("Found {0} in AutoSDK LLVM: {1}", ToolName, AutoSdkTool);
				return AutoSdkTool;
			}

			string PathTool = CommandUtils.WhichApp(ToolName);
			if (!string.IsNullOrEmpty(PathTool))
			{
				PathTool = PreferX64Variant(PathTool, ToolName);
				Log.Verbose("Found {0} in PATH: {1}", ToolName, PathTool);
				return PathTool;
			}

			Log.Warning("Could not find {0}", ToolName);
			return null;
		}

		/// <summary>Looks for ToolName under an in-tree EpicClang or AutoSDK LLVM dir named exactly ExpectedCompilerVersion.</summary>
		private static string FindLLVMToolMatchingVersion(string ToolName, string ToolExtension, string HostPlatformDir, EpicGames.Core.VersionNumber ExpectedCompilerVersion)
		{
			string VersionString = ExpectedCompilerVersion.ToString();

			string PlatformDirName = BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64 ? "Win64"
				: BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux ? "Linux"
				: BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac ? "Mac"
				: null;
			if (PlatformDirName == null)
			{
				return null;
			}

			// In-tree EpicClang: Engine/Binaries/<Platform>/EpicClang/<Version>/bin/<arch>/<Tool>
			try
			{
				string HostArchDir = System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture == System.Runtime.InteropServices.Architecture.Arm64 ? "arm64" : "x64";
				string EpicClangCandidate = Path.Combine(Globals.UnrealRootDir, "Engine", "Binaries", PlatformDirName, "EpicClang", VersionString, "bin", HostArchDir, ToolName + ToolExtension);
				if (File.Exists(EpicClangCandidate))
				{
					return EpicClangCandidate;
				}
			}
			catch (Exception Ex)
			{
				Log.Verbose("Could not check in-tree EpicClang {0} for version {1}: {2}", ToolName, VersionString, Ex.ToString());
			}

			// AutoSDK LLVM mirror: $UE_SDKS_ROOT/<HostPlatformDir>/<Platform>/LLVM/<Version>/bin/<Tool>
			try
			{
				string SdksRoot = Environment.GetEnvironmentVariable("UE_SDKS_ROOT");
				if (!string.IsNullOrEmpty(SdksRoot))
				{
					string AutoSdkCandidate = Path.Combine(SdksRoot, HostPlatformDir, BuildHostPlatform.Current.Platform.ToString(), "LLVM", VersionString, "bin", ToolName + ToolExtension);
					if (File.Exists(AutoSdkCandidate))
					{
						return AutoSdkCandidate;
					}
				}
			}
			catch (Exception Ex)
			{
				Log.Verbose("Could not check AutoSDK LLVM {0} for version {1}: {2}", ToolName, VersionString, Ex.ToString());
			}

			return null;
		}

		/// <summary>
		/// Compares two version-directory basenames (e.g. "9.0.1" vs "10.0.0") dot-component by dot-component,
		/// numerically. Falls back to an ordinal string compare per component if either side isn't numeric.
		/// </summary>
		private static int CompareVersionDirs(string Left, string Right)
		{
			string[] LeftParts = Path.GetFileName(Left).Split('.');
			string[] RightParts = Path.GetFileName(Right).Split('.');

			int PartCount = Math.Max(LeftParts.Length, RightParts.Length);
			for (int Index = 0; Index < PartCount; ++Index)
			{
				string LeftPart = Index < LeftParts.Length ? LeftParts[Index] : "";
				string RightPart = Index < RightParts.Length ? RightParts[Index] : "";

				if (int.TryParse(LeftPart, out int LeftNum) && int.TryParse(RightPart, out int RightNum))
				{
					int NumCompare = LeftNum.CompareTo(RightNum);
					if (NumCompare != 0)
					{
						return NumCompare;
					}
				}
				else
				{
					int StrCompare = string.Compare(LeftPart, RightPart, StringComparison.OrdinalIgnoreCase);
					if (StrCompare != 0)
					{
						return StrCompare;
					}
				}
			}

			return 0;
		}

		/// <summary>
		/// Looks for ToolName under $UE_SDKS_ROOT/&lt;HostPlatformDir&gt;/&lt;Platform&gt;/LLVM/&lt;version&gt;/bin/
		/// - a vendored upstream LLVM release distinct from EpicClang's trimmed toolchain. Prefers a version
		/// matching the in-tree EpicClang's major version, else the newest available.
		/// </summary>
		private static string FindAutoSdkLLVMTool(string ToolName, string ToolExtension, string HostPlatformDir)
		{
			try
			{
				string SdksRoot = Environment.GetEnvironmentVariable("UE_SDKS_ROOT");
				if (string.IsNullOrEmpty(SdksRoot))
				{
					return null;
				}

				string LlvmBaseDir = Path.Combine(SdksRoot, HostPlatformDir, BuildHostPlatform.Current.Platform.ToString(), "LLVM");
				if (!Directory.Exists(LlvmBaseDir))
				{
					return null;
				}

				int EpicClangMajorVersion = FindInTreeEpicClangMajorVersion();

				IEnumerable<string> OrderedVersionDirs = Directory.EnumerateDirectories(LlvmBaseDir)
					.Select(Dir => (Dir, Major: int.TryParse(Path.GetFileName(Dir).Split('.')[0], out int Major) ? Major : -1))
					.Where(Entry => Entry.Major >= 0)
					.OrderByDescending(Entry => Entry.Major == EpicClangMajorVersion)
					.ThenByDescending(Entry => Entry.Dir, Comparer<string>.Create(CompareVersionDirs))
					.Select(Entry => Entry.Dir);

				foreach (string VersionDir in OrderedVersionDirs)
				{
					string CandidatePath = Path.Combine(VersionDir, "bin", ToolName + ToolExtension);
					if (File.Exists(CandidatePath))
					{
						return CandidatePath;
					}
				}
			}
			catch (Exception Ex)
			{
				Log.Verbose("Could not search AutoSDK LLVM for {0}: {1}", ToolName, Ex.ToString());
			}

			return null;
		}

		/// <summary>Major version of the in-tree EpicClang toolchain (e.g. 20), or -1 if none found.</summary>
		private static int FindInTreeEpicClangMajorVersion()
		{
			try
			{
				string PlatformDirName = BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64 ? "Win64"
					: BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux ? "Linux"
					: BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac ? "Mac"
					: null;
				if (PlatformDirName == null)
				{
					return -1;
				}

				string EpicClangBaseDir = Path.Combine(Globals.UnrealRootDir, "Engine", "Binaries", PlatformDirName, "EpicClang");
				if (!Directory.Exists(EpicClangBaseDir))
				{
					return -1;
				}

				string BestVersionDir = Directory.EnumerateDirectories(EpicClangBaseDir).OrderByDescending(Dir => Dir, Comparer<string>.Create(CompareVersionDirs)).FirstOrDefault();
				return BestVersionDir != null && int.TryParse(Path.GetFileName(BestVersionDir), out int Major) ? Major : -1;
			}
			catch (Exception)
			{
				return -1;
			}
		}

		/// <summary>
		/// Looks for ToolName under Engine/Binaries/&lt;Platform&gt;/EpicClang/&lt;version&gt;/bin/&lt;arch&gt;/ -
		/// the toolchain UBT resolves EpicClang from. Not every tool ships here; a miss falls to other fallbacks.
		/// </summary>
		private static string FindInTreeEpicClangTool(string ToolName, string ToolExtension)
		{
			try
			{
				string PlatformDirName = BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64 ? "Win64"
					: BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux ? "Linux"
					: BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac ? "Mac"
					: null;
				if (PlatformDirName == null)
				{
					return null;
				}

				string EpicClangBaseDir = Path.Combine(Globals.UnrealRootDir, "Engine", "Binaries", PlatformDirName, "EpicClang");
				if (!Directory.Exists(EpicClangBaseDir))
				{
					return null;
				}

				string HostArchDir = System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture == System.Runtime.InteropServices.Architecture.Arm64 ? "arm64" : "x64";

				foreach (string VersionDir in Directory.EnumerateDirectories(EpicClangBaseDir).OrderByDescending(Dir => Dir, Comparer<string>.Create(CompareVersionDirs)))
				{
					string CandidatePath = Path.Combine(VersionDir, "bin", HostArchDir, ToolName + ToolExtension);
					if (File.Exists(CandidatePath))
					{
						return CandidatePath;
					}
				}
			}
			catch (Exception Ex)
			{
				Log.Verbose("Could not search for an in-tree EpicClang {0}: {1}", ToolName, Ex.ToString());
			}

			return null;
		}

		/// <summary>Prefers a 64-bit LLVM tool sibling over a resolved 32-bit one (avoids OOM on large exports).</summary>
		private static string PreferX64Variant(string ToolPath, string ToolName)
		{
			try
			{
				if (BuildHostPlatform.Current.Platform != UnrealTargetPlatform.Win64)
				{
					return ToolPath;
				}

				DirectoryInfo ToolRoot = Directory.GetParent(Path.GetDirectoryName(ToolPath));
				if (ToolRoot == null)
				{
					return ToolPath;
				}

				string X64Candidate = Path.Combine(ToolRoot.FullName, "x64", "bin", ToolName + ".exe");
				if (File.Exists(X64Candidate) && !string.Equals(X64Candidate, ToolPath, StringComparison.OrdinalIgnoreCase))
				{
					Log.Verbose("Preferring 64-bit {0} at {1} over {2}", ToolName, X64Candidate, ToolPath);
					return X64Candidate;
				}
			}
			catch (Exception Ex)
			{
				Log.Verbose("Could not check for a 64-bit {0} variant: {1}", ToolName, Ex.ToString());
			}

			return ToolPath;
		}

		/// <summary>Deletes a tool's log file once it's known to have succeeded - only failures need it kept for diagnosis.</summary>
		private static void CleanupSucceededLog(string LogFilePath, bool Succeeded)
		{
			if (!Succeeded)
			{
				return;
			}

			try
			{
				File.Delete(LogFilePath);
			}
			catch (Exception Ex)
			{
				Log.Verbose("Could not delete succeeded tool log {0}: {1}", LogFilePath, Ex.ToString());
			}
		}

		private static bool MergeProfRawFiles(string LLVMProfDataPath, string[] ProfRawFiles, string OutputProfData, int TimeoutMinutes, string ToolLogDir, string Module = null)
		{
			try
			{
				StringBuilder ArgsBuilder = new StringBuilder();
				ArgsBuilder.Append("merge -sparse ");

				foreach (string ProfRawFile in ProfRawFiles)
				{
					ArgsBuilder.AppendFormat("\"{0}\" ", ProfRawFile);
				}

				ArgsBuilder.AppendFormat("-o \"{0}\"", OutputProfData);

				string ModuleSuffix = Module != null ? $"-{Module}" : "";
				string OperationName = Module != null ? $"llvm-profdata merge (module '{Module}')" : "llvm-profdata merge";

				string LogFilePath = Path.Combine(ToolLogDir, $"llvm-profdata-merge{ModuleSuffix}-{Guid.NewGuid():N}.txt");
				TimeoutProcessRunner.RunResult Result = TimeoutProcessRunner.Run(
					LLVMProfDataPath, ArgsBuilder.ToString(), LogFilePath, TimeoutMinutes, OperationName, CommandUtils.Logger);
				CleanupSucceededLog(LogFilePath, Result.Succeeded);

				if (!Result.Succeeded)
				{
					Log.Warning("llvm-profdata merge failed (exit code {0}{1}). See log: {2}", Result.ExitCode, Result.TimedOut ? ", timed out" : "", LogFilePath);
					return false;
				}

				Log.Info("Successfully merged profdata to: {0}", OutputProfData);
				return true;
			}
			catch (Exception Ex)
			{
				Log.Warning("Exception during profraw merge: {0}", Ex.ToString());
				return false;
			}
		}

		private static string BuildObjectArgs(string[] TestExecutables)
		{
			StringBuilder ArgsBuilder = new StringBuilder();
			ArgsBuilder.AppendFormat("\"{0}\"", TestExecutables[0]);
			for (int i = 1; i < TestExecutables.Length; ++i)
			{
				ArgsBuilder.AppendFormat(" -object \"{0}\"", TestExecutables[i]);
			}
			return ArgsBuilder.ToString();
		}

		private static bool GenerateHTMLCoverageReport(string LLVMCovPath, string[] TestExecutables, string ProfData, string OutputDir, int TimeoutMinutes, string ToolLogDir, string Module = null)
		{
			try
			{
				if (!Directory.Exists(OutputDir))
				{
					Directory.CreateDirectory(OutputDir);
				}

				string Args = string.Format("show {0} -instr-profile=\"{1}\" -format=html -output-dir=\"{2}\" -show-line-counts-or-regions -show-instantiation-summary",
					BuildObjectArgs(TestExecutables), ProfData, OutputDir);

				string ModuleSuffix = Module != null ? $"-{Module}" : "";
				string OperationName = Module != null ? $"llvm-cov show (module '{Module}')" : "llvm-cov show";

				string LogFilePath = Path.Combine(ToolLogDir, $"llvm-cov-show{ModuleSuffix}-{Guid.NewGuid():N}.txt");
				TimeoutProcessRunner.RunResult Result = TimeoutProcessRunner.Run(
					LLVMCovPath, Args, LogFilePath, TimeoutMinutes, OperationName, CommandUtils.Logger);
				CleanupSucceededLog(LogFilePath, Result.Succeeded);

				if (!Result.Succeeded)
				{
					Log.Warning("llvm-cov show failed (exit code {0}{1}). See log: {2}", Result.ExitCode, Result.TimedOut ? ", timed out" : "", LogFilePath);
					return false;
				}

				Log.Info("Successfully generated HTML coverage report");
				return true;
			}
			catch (Exception Ex)
			{
				Log.Warning("Exception during HTML report generation: {0}", Ex.ToString());
				return false;
			}
		}

		private static bool GenerateLcovCoverageReport(string LLVMCovPath, string[] TestExecutables, string ProfData, string OutputPath, int TimeoutMinutes, string ToolLogDir, string Module = null)
		{
			try
			{
				string Args = string.Format("export {0} -instr-profile=\"{1}\" -format=lcov",
					BuildObjectArgs(TestExecutables), ProfData);

				string ModuleSuffix = Module != null ? $"-{Module}" : "";
				string OperationName = Module != null ? $"llvm-cov export (module '{Module}')" : "llvm-cov export";

				// llvm-cov export's stdout IS the lcov report - stream straight to OutputPath; stderr to its own log file.
				string ErrLogPath = Path.Combine(ToolLogDir, $"llvm-cov-export{ModuleSuffix}-{Guid.NewGuid():N}.txt");
				TimeoutProcessRunner.RunResult Result = TimeoutProcessRunner.RunStreamOutputToFile(
					LLVMCovPath, Args, OutputPath, ErrLogPath, TimeoutMinutes, OperationName, CommandUtils.Logger);
				CleanupSucceededLog(ErrLogPath, Result.Succeeded);

				if (!Result.Succeeded)
				{
					Log.Warning("llvm-cov export failed (exit code {0}{1}). See log: {2}", Result.ExitCode, Result.TimedOut ? ", timed out" : "", ErrLogPath);
					return false;
				}

				Log.Info("Successfully generated lcov coverage report");
				return true;
			}
			catch (Exception Ex)
			{
				Log.Warning("Exception during lcov report generation: {0}", Ex.ToString());
				return false;
			}
		}

		/// <summary>
		/// Generates a function-only lcov report (SF:/FN:/FNDA:/FNF:/FNH:, no DA:/BRDA:/LF:/LH:) from a profile
		/// captured without -fcoverage-mapping, correlating counters to source file/line via each PDB instead of llvm-cov.
		/// </summary>
		private static bool GenerateMethodOnlyLcovReport(string[] TestExecutables, string ProfData, string OutputPath, int TimeoutMinutes, string ToolLogDir, string Module = null, EpicGames.Core.VersionNumber ExpectedCompilerVersion = null)
		{
			try
			{
				string LLVMProfDataPath = FindLLVMTool("llvm-profdata", ExpectedCompilerVersion);
				string LLVMPdbUtilPath = FindLLVMTool("llvm-pdbutil", ExpectedCompilerVersion);
				string LLVMReadObjPath = FindLLVMTool("llvm-readobj", ExpectedCompilerVersion);
				string LLVMSymbolizerPath = FindLLVMTool("llvm-symbolizer", ExpectedCompilerVersion);
				if (string.IsNullOrEmpty(LLVMProfDataPath) || string.IsNullOrEmpty(LLVMPdbUtilPath) ||
					string.IsNullOrEmpty(LLVMReadObjPath) || string.IsNullOrEmpty(LLVMSymbolizerPath))
				{
					Log.Warning("Could not find one or more of llvm-profdata/llvm-pdbutil/llvm-readobj/llvm-symbolizer. Skipping method-only coverage report.");
					return false;
				}

				Dictionary<string, long> FunctionHits = ReadFunctionHitCounts(LLVMProfDataPath, ProfData, TimeoutMinutes, ToolLogDir, Module);
				if (FunctionHits.Count == 0)
				{
					Log.Warning("No per-function counters found in profile data.");
					return false;
				}

				Dictionary<string, List<(int Line, string Name, long Hits)>> FunctionsByFile =
					new Dictionary<string, List<(int, string, long)>>(StringComparer.OrdinalIgnoreCase);
				// Same function can be a public symbol in more than one -Binary (e.g. shared
				// statically-linked code) - dedup by (file, line, name) so it's only written once.
				HashSet<(string File, int Line, string Name)> SeenFunctions =
					new HashSet<(string, int, string)>();

				List<string> StagedPdbPaths = new List<string>();

				try
				{
					foreach (string ExecutablePath in TestExecutables)
					{
						// Directory name is this executable's module; distinct from the outer Module param since
						// -MethodOnly can process more than one TestExecutable per call.
						string ExecutableModule = Path.GetFileName(Path.GetDirectoryName(ExecutablePath));

						string PdbPath = Path.ChangeExtension(ExecutablePath, ".pdb");
						if (!File.Exists(PdbPath))
						{
							Log.Warning("No matching .pdb found for {0} (expected {1}); its functions will be missing from the report.", ExecutablePath, PdbPath);
							continue;
						}

						Dictionary<int, ulong> SegmentRvas = ReadSegmentRvas(LLVMReadObjPath, ExecutablePath, TimeoutMinutes, ToolLogDir, ExecutableModule);
						if (SegmentRvas.Count == 0)
						{
							Log.Warning("Could not read section headers for {0}; its functions will be missing from the report.", ExecutablePath);
							continue;
						}

						Dictionary<string, ulong> FunctionAddresses = ReadPublicFunctionAddresses(LLVMPdbUtilPath, PdbPath, SegmentRvas, TimeoutMinutes, ToolLogDir, ExecutableModule);

						List<string> NamesToResolve = new List<string>();
						List<ulong> RvasToResolve = new List<ulong>();
						foreach (KeyValuePair<string, long> Entry in FunctionHits)
						{
							if (FunctionAddresses.TryGetValue(Entry.Key, out ulong Rva))
							{
								NamesToResolve.Add(Entry.Key);
								RvasToResolve.Add(Rva);
							}
						}

						if (NamesToResolve.Count == 0)
						{
							continue;
						}

						string StagedPdbPath = StagePdbForSymbolizer(ExecutablePath, PdbPath, LLVMReadObjPath, TimeoutMinutes, ToolLogDir, ExecutableModule);
						if (StagedPdbPath != null)
						{
							StagedPdbPaths.Add(StagedPdbPath);
						}

						List<(string File, int Line)> Resolved = SymbolizeAddresses(LLVMSymbolizerPath, ExecutablePath, RvasToResolve, TimeoutMinutes, ToolLogDir, ExecutableModule);
						for (int Index = 0; Index < NamesToResolve.Count; ++Index)
						{
							if (Index >= Resolved.Count)
							{
								break;
							}

							(string File, int Line) Location = Resolved[Index];
							if (string.IsNullOrEmpty(Location.File) || Location.Line <= 0)
							{
								continue;
							}

							string Name = NamesToResolve[Index];
							if (!SeenFunctions.Add((Location.File, Location.Line, Name)))
							{
								// Already recorded from an earlier -Binary - same source location, skip.
								continue;
							}

							if (!FunctionsByFile.TryGetValue(Location.File, out List<(int, string, long)> Entries))
							{
								Entries = new List<(int, string, long)>();
								FunctionsByFile[Location.File] = Entries;
							}

							Entries.Add((Location.Line, Name, FunctionHits[Name]));
						}
					}
				}
				finally
				{
					foreach (string StagedPdbPath in StagedPdbPaths)
					{
						try
						{
							File.Delete(StagedPdbPath);
						}
						catch (Exception Ex)
						{
							Log.Verbose("Could not delete staged PDB {0}: {1}", StagedPdbPath, Ex.ToString());
						}
					}
				}

				if (FunctionsByFile.Count == 0)
				{
					Log.Warning("Could not correlate any profiled function to a source location.");
					return false;
				}

				WriteMethodOnlyLcov(OutputPath, FunctionsByFile);

				Log.Info("Successfully generated method-only lcov coverage report ({0} file(s), {1} function(s))",
					FunctionsByFile.Count, FunctionsByFile.Values.Sum(Entries => Entries.Count));
				return true;
			}
			catch (Exception Ex)
			{
				Log.Warning("Exception during method-only lcov report generation: {0}", Ex.ToString());
				return false;
			}
		}

		/// <summary>Parses "llvm-profdata show --all-functions --counts" into mangled name -> entry-block hit count.</summary>
		private static Dictionary<string, long> ReadFunctionHitCounts(string LLVMProfDataPath, string ProfData, int TimeoutMinutes, string ToolLogDir, string Module = null)
		{
			Dictionary<string, long> Result = new Dictionary<string, long>(StringComparer.Ordinal);

			string ModuleSuffix = Module != null ? $"-{Module}" : "";
			string OperationName = Module != null ? $"llvm-profdata show (module '{Module}')" : "llvm-profdata show";

			string Args = string.Format("show --all-functions --counts \"{0}\"", ProfData);
			string LogFilePath = Path.Combine(ToolLogDir, $"llvm-profdata-show{ModuleSuffix}-{Guid.NewGuid():N}.txt");
			TimeoutProcessRunner.CaptureResult ProcessResult = TimeoutProcessRunner.RunCaptureOutput(
				LLVMProfDataPath, Args, LogFilePath, TimeoutMinutes, OperationName, CommandUtils.Logger);
			CleanupSucceededLog(LogFilePath, ProcessResult.Succeeded);
			if (!ProcessResult.Succeeded)
			{
				Log.Warning("llvm-profdata show failed (exit code {0}{1}). See log: {2}", ProcessResult.ExitCode, ProcessResult.TimedOut ? ", timed out" : "", LogFilePath);
				return Result;
			}

			string PendingName = null;
			using (StringReader Reader = new StringReader(ProcessResult.Output))
			{
				string Line;
				while ((Line = Reader.ReadLine()) != null)
				{
					string Trimmed = Line.Trim();
					if (Trimmed.EndsWith(":", StringComparison.Ordinal) && Line.StartsWith("  ", StringComparison.Ordinal) && !Line.StartsWith("   ", StringComparison.Ordinal))
					{
						PendingName = Trimmed.Substring(0, Trimmed.Length - 1);
					}
					else if (PendingName != null && Trimmed.StartsWith("Function count:", StringComparison.Ordinal))
					{
						string CountText = Trimmed.Substring("Function count:".Length).Trim();
						if (long.TryParse(CountText, out long Hits))
						{
							if (!Result.TryGetValue(PendingName, out long Existing) || Hits > Existing)
							{
								Result[PendingName] = Hits;
							}
						}
						PendingName = null;
					}
				}
			}

			return Result;
		}

		/// <summary>
		/// Stages a copy of PdbPath alongside ExecutablePath under the basename llvm-symbolizer looks for
		/// (it ignores --debug-file-directory). Returns the staged path for cleanup, or null if not needed.
		/// </summary>
		private static string StagePdbForSymbolizer(string ExecutablePath, string PdbPath, string LLVMReadObjPath, int TimeoutMinutes, string ToolLogDir, string Module = null)
		{
			string EmbeddedPdbName = ReadEmbeddedPdbFileName(LLVMReadObjPath, ExecutablePath, TimeoutMinutes, ToolLogDir, Module);
			if (string.IsNullOrEmpty(EmbeddedPdbName))
			{
				return null;
			}

			string StagedPdbPath = Path.Combine(Path.GetDirectoryName(ExecutablePath), EmbeddedPdbName);
			if (string.Equals(Path.GetFullPath(StagedPdbPath), Path.GetFullPath(PdbPath), StringComparison.OrdinalIgnoreCase))
			{
				return null;
			}

			File.Copy(PdbPath, StagedPdbPath, overwrite: true);
			return StagedPdbPath;
		}

		/// <summary>Parses "llvm-readobj --coff-debug-directory" for the CodeView entry's own "PDBFileName:" basename.</summary>
		private static string ReadEmbeddedPdbFileName(string LLVMReadObjPath, string ExecutablePath, int TimeoutMinutes, string ToolLogDir, string Module = null)
		{
			string ModuleSuffix = Module != null ? $"-{Module}" : "";
			string OperationName = Module != null ? $"llvm-readobj --coff-debug-directory (module '{Module}')" : "llvm-readobj --coff-debug-directory";

			string Args = string.Format("--coff-debug-directory \"{0}\"", ExecutablePath);
			string LogFilePath = Path.Combine(ToolLogDir, $"llvm-readobj-debugdir{ModuleSuffix}-{Guid.NewGuid():N}.txt");
			TimeoutProcessRunner.CaptureResult ProcessResult = TimeoutProcessRunner.RunCaptureOutput(
				LLVMReadObjPath, Args, LogFilePath, TimeoutMinutes, OperationName, CommandUtils.Logger);
			CleanupSucceededLog(LogFilePath, ProcessResult.Succeeded);
			if (!ProcessResult.Succeeded)
			{
				Log.Warning("llvm-readobj --coff-debug-directory failed (exit code {0}{1}). See log: {2}", ProcessResult.ExitCode, ProcessResult.TimedOut ? ", timed out" : "", LogFilePath);
				return null;
			}

			using (StringReader Reader = new StringReader(ProcessResult.Output))
			{
				string Line;
				while ((Line = Reader.ReadLine()) != null)
				{
					string Trimmed = Line.Trim();
					if (Trimmed.StartsWith("PDBFileName:", StringComparison.Ordinal))
					{
						string EmbeddedPath = Trimmed.Substring("PDBFileName:".Length).Trim();
						return string.IsNullOrEmpty(EmbeddedPath) ? null : Path.GetFileName(EmbeddedPath);
					}
				}
			}

			return null;
		}

		/// <summary>Parses "llvm-readobj --section-headers" into 1-based PDB segment number -> section RVA.</summary>
		private static Dictionary<int, ulong> ReadSegmentRvas(string LLVMReadObjPath, string ExecutablePath, int TimeoutMinutes, string ToolLogDir, string Module = null)
		{
			Dictionary<int, ulong> Result = new Dictionary<int, ulong>();

			string ModuleSuffix = Module != null ? $"-{Module}" : "";
			string OperationName = Module != null ? $"llvm-readobj --section-headers (module '{Module}')" : "llvm-readobj --section-headers";

			string Args = string.Format("--section-headers \"{0}\"", ExecutablePath);
			string LogFilePath = Path.Combine(ToolLogDir, $"llvm-readobj-sections{ModuleSuffix}-{Guid.NewGuid():N}.txt");
			TimeoutProcessRunner.CaptureResult ProcessResult = TimeoutProcessRunner.RunCaptureOutput(
				LLVMReadObjPath, Args, LogFilePath, TimeoutMinutes, OperationName, CommandUtils.Logger);
			CleanupSucceededLog(LogFilePath, ProcessResult.Succeeded);
			if (!ProcessResult.Succeeded)
			{
				Log.Warning("llvm-readobj --section-headers failed (exit code {0}{1}). See log: {2}", ProcessResult.ExitCode, ProcessResult.TimedOut ? ", timed out" : "", LogFilePath);
				return Result;
			}

			int? PendingNumber = null;
			using (StringReader Reader = new StringReader(ProcessResult.Output))
			{
				string Line;
				while ((Line = Reader.ReadLine()) != null)
				{
					string Trimmed = Line.Trim();
					if (Trimmed.StartsWith("Number:", StringComparison.Ordinal))
					{
						if (int.TryParse(Trimmed.Substring("Number:".Length).Trim(), out int Number))
						{
							PendingNumber = Number;
						}
					}
					else if (PendingNumber != null && Trimmed.StartsWith("VirtualAddress:", StringComparison.Ordinal))
					{
						string ValueText = Trimmed.Substring("VirtualAddress:".Length).Trim();
						if (ValueText.StartsWith("0x", StringComparison.OrdinalIgnoreCase) &&
							ulong.TryParse(ValueText.Substring(2), System.Globalization.NumberStyles.HexNumber, System.Globalization.CultureInfo.InvariantCulture, out ulong Rva))
						{
							Result[PendingNumber.Value] = Rva;
						}
						PendingNumber = null;
					}
				}
			}

			return Result;
		}

		/// <summary>Parses "llvm-pdbutil dump --publics --public-extras" into mangled function name -> RVA.</summary>
		private static Dictionary<string, ulong> ReadPublicFunctionAddresses(string LLVMPdbUtilPath, string PdbPath, Dictionary<int, ulong> SegmentRvas, int TimeoutMinutes, string ToolLogDir, string Module = null)
		{
			Dictionary<string, ulong> Result = new Dictionary<string, ulong>(StringComparer.Ordinal);

			string ModuleSuffix = Module != null ? $"-{Module}" : "";
			string OperationName = Module != null ? $"llvm-pdbutil dump (module '{Module}')" : "llvm-pdbutil dump";

			string Args = string.Format("dump --publics --public-extras \"{0}\"", PdbPath);
			string LogFilePath = Path.Combine(ToolLogDir, $"llvm-pdbutil-dump{ModuleSuffix}-{Guid.NewGuid():N}.txt");

			// Parsed line-by-line as it streams; buffering a full PDB's dump into one string can OOM.
			string PendingName = null;
			void ParseLine(string Line)
			{
				int BacktickStart = Line.IndexOf('`');
				if (Line.Contains("S_PUB32", StringComparison.Ordinal) && BacktickStart >= 0)
				{
					int BacktickEnd = Line.LastIndexOf('`');
					if (BacktickEnd > BacktickStart)
					{
						PendingName = Line.Substring(BacktickStart + 1, BacktickEnd - BacktickStart - 1);
					}
					return;
				}

				string Trimmed = Line.Trim();
				if (PendingName != null && Trimmed.StartsWith("flags = function,", StringComparison.Ordinal))
				{
					int AddrIndex = Trimmed.IndexOf("addr = ", StringComparison.Ordinal);
					if (AddrIndex >= 0)
					{
						string AddrText = Trimmed.Substring(AddrIndex + "addr = ".Length).Trim();
						int ColonIndex = AddrText.IndexOf(':');
						if (ColonIndex > 0 &&
							int.TryParse(AddrText.Substring(0, ColonIndex), out int Segment) &&
							ulong.TryParse(AddrText.Substring(ColonIndex + 1), out ulong Offset) &&
							SegmentRvas.TryGetValue(Segment, out ulong SegmentRva))
						{
							if (!Result.ContainsKey(PendingName))
							{
								Result[PendingName] = SegmentRva + Offset;
							}
						}
					}
					PendingName = null;
				}
				else if (Trimmed.Length == 0 || !Trimmed.StartsWith("flags", StringComparison.Ordinal))
				{
					PendingName = null;
				}
			}

			TimeoutProcessRunner.CaptureResult ProcessResult = TimeoutProcessRunner.RunCaptureOutput(
				LLVMPdbUtilPath, Args, LogFilePath, TimeoutMinutes, OperationName, CommandUtils.Logger, OnStdOutLine: ParseLine);
			CleanupSucceededLog(LogFilePath, ProcessResult.Succeeded);
			if (!ProcessResult.Succeeded)
			{
				Log.Warning("llvm-pdbutil dump failed (exit code {0}{1}). See log: {2}", ProcessResult.ExitCode, ProcessResult.TimedOut ? ", timed out" : "", LogFilePath);
				return new Dictionary<string, ulong>(StringComparer.Ordinal);
			}

			return Result;
		}

		/// <summary>
		/// Batch-resolves RVAs to (file, line) via one "llvm-symbolizer --relative-address" call, feeding all
		/// addresses on stdin. --no-inlines avoids extra line pairs for inlined code that would desync the
		/// parser's fixed one-pair-per-address stride.
		/// </summary>
		private static List<(string File, int Line)> SymbolizeAddresses(string LLVMSymbolizerPath, string ExecutablePath, List<ulong> Rvas, int TimeoutMinutes, string ToolLogDir, string Module = null)
		{
			List<(string, int)> Results = new List<(string, int)>(Rvas.Count);

			StringBuilder StdinBuilder = new StringBuilder();
			foreach (ulong Rva in Rvas)
			{
				StdinBuilder.AppendFormat("0x{0:x}\n", Rva);
			}

			string ModuleSuffix = Module != null ? $"-{Module}" : "";
			string OperationName = Module != null ? $"llvm-symbolizer (module '{Module}')" : "llvm-symbolizer";

			string Args = string.Format("--obj=\"{0}\" -f --relative-address --no-inlines", ExecutablePath);
			string LogFilePath = Path.Combine(ToolLogDir, $"llvm-symbolizer{ModuleSuffix}-{Guid.NewGuid():N}.txt");
			TimeoutProcessRunner.CaptureResult ProcessResult = TimeoutProcessRunner.RunCaptureOutput(
				LLVMSymbolizerPath, Args, LogFilePath, TimeoutMinutes, OperationName, CommandUtils.Logger, StdinBuilder.ToString());
			CleanupSucceededLog(LogFilePath, ProcessResult.Succeeded);

			if (!ProcessResult.Succeeded)
			{
				Log.Warning("llvm-symbolizer failed (exit code {0}{1}). See log: {2}", ProcessResult.ExitCode, ProcessResult.TimedOut ? ", timed out" : "", LogFilePath);
				return Results;
			}

			string[] Lines = ProcessResult.Output.Replace("\r\n", "\n").Split('\n');
			int LineIndex = 0;
			while (Results.Count < Rvas.Count && LineIndex < Lines.Length)
			{
				if (LineIndex >= Lines.Length)
				{
					break;
				}
				++LineIndex;

				string LocationLine = LineIndex < Lines.Length ? Lines[LineIndex] : null;
				++LineIndex;

				if (LineIndex < Lines.Length && Lines[LineIndex].Length == 0)
				{
					++LineIndex;
				}

				if (string.IsNullOrEmpty(LocationLine) || LocationLine.StartsWith("??:", StringComparison.Ordinal))
				{
					Results.Add((null, 0));
					continue;
				}

				int LastColon = LocationLine.LastIndexOf(':');
				int SecondLastColon = LastColon > 0 ? LocationLine.LastIndexOf(':', LastColon - 1) : -1;
				if (SecondLastColon > 0 && int.TryParse(LocationLine.Substring(SecondLastColon + 1, LastColon - SecondLastColon - 1), out int Line))
				{
					Results.Add((LocationLine.Substring(0, SecondLastColon), Line));
				}
				else
				{
					Results.Add((null, 0));
				}
			}

			return Results;
		}

		/// <summary>Writes lcov function-only records (SF:/FN:/FNDA:/FNF:/FNH:, no DA:/BRDA:/LF:/LH:).</summary>
		private static void WriteMethodOnlyLcov(string OutputPath, Dictionary<string, List<(int Line, string Name, long Hits)>> FunctionsByFile)
		{
			using (StreamWriter Writer = new StreamWriter(OutputPath, append: false))
			{
				foreach (KeyValuePair<string, List<(int Line, string Name, long Hits)>> FileEntry in FunctionsByFile.OrderBy(Entry => Entry.Key, StringComparer.OrdinalIgnoreCase))
				{
					List<(int Line, string Name, long Hits)> Functions = FileEntry.Value.OrderBy(Entry => Entry.Line).ToList();

					Writer.WriteLine("SF:{0}", FileEntry.Key);
					foreach ((int Line, string Name, long Hits) in Functions)
					{
						Writer.WriteLine("FN:{0},{1}", Line, Name);
					}
					foreach ((int Line, string Name, long Hits) in Functions)
					{
						Writer.WriteLine("FNDA:{0},{1}", Hits, Name);
					}
					int FunctionsHit = Functions.Count(Entry => Entry.Hits > 0);
					Writer.WriteLine("FNF:{0}", Functions.Count);
					Writer.WriteLine("FNH:{0}", FunctionsHit);
					Writer.WriteLine("BRF:0");
					Writer.WriteLine("BRH:0");
					Writer.WriteLine("end_of_record");
				}
			}
		}

		/// <summary>Writes a "&lt;lcov&gt;.meta.json" sidecar with the synced P4 changelist.</summary>
		internal static void WriteLcovMetadata(string LcovReportPath)
		{
			try
			{
				if (!CommandUtils.P4Enabled)
				{
					Log.Verbose("P4 not enabled; skipping lcov metadata sidecar.");
					return;
				}

				string ClientSpec = CommandUtils.P4Env.Client;
				IProcessResult Result = CommandUtils.P4.P4(string.Format("changes -m1 @{0}", ClientSpec), AllowSpew: false);
				if (Result.ExitCode != 0 || string.IsNullOrWhiteSpace(Result.Output))
				{
					Log.Verbose("Could not determine current sync changelist; skipping lcov metadata sidecar.");
					return;
				}

				string[] Tokens = Result.Output.Trim().Split(' ');
				if (Tokens.Length < 2 || !int.TryParse(Tokens[1], out int SyncedChangelist))
				{
					Log.Verbose("Unexpected 'p4 changes' output; skipping lcov metadata sidecar: {0}", Result.Output);
					return;
				}

				string MetaPath = LcovReportPath + ".meta.json";
				string MetaJson = string.Format("{{\"changelist\":{0}}}", SyncedChangelist);
				File.WriteAllText(MetaPath, MetaJson);
				Log.Info("Recorded sync changelist {0} to: {1}", SyncedChangelist, MetaPath);
			}
			catch (Exception Ex)
			{
				Log.Verbose("Could not write lcov metadata sidecar: {0}", Ex.ToString());
			}
		}

		private static void LaunchCoverageReport(string HtmlReportDir)
		{
			try
			{
				string IndexHtml = Path.Combine(HtmlReportDir, "index.html");

				if (!File.Exists(IndexHtml))
				{
					Log.Warning("index.html not found in coverage report directory");
					return;
				}

				Log.Info("Launching coverage report: {0}", IndexHtml);
				System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo
				{
					FileName = IndexHtml,
					UseShellExecute = true
				});
			}
			catch (Exception Ex)
			{
				Log.Warning("Could not launch coverage report: {0}", Ex.ToString());
			}
		}
	}
}
